#include "sister_audio/voice_speakers.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <stdexcept>
#include <vector>
using nlohmann::json;
namespace sister_audio {
namespace {
std::vector<double> unit(const json& value) {
    if(!value.is_array()||value.empty()||value.size()>2048)return {};
    std::vector<double> v;double norm=0;
    for(const auto& x:value){if(!x.is_number()||!std::isfinite(x.get<double>()))return {};v.push_back(x.get<double>());norm+=v.back()*v.back();}
    if(norm<1e-12)return {};
    for(auto& x:v)x/=std::sqrt(norm);
    return v;
}
double cosine(const std::vector<double>& a,const std::vector<double>& b) {
    if(a.empty()||a.size()!=b.size())return -1;
    double sum=0;for(std::size_t i=0;i<a.size();++i)sum+=a[i]*b[i];
    return std::clamp(sum,-1.,1.);
}
}
json reference_windows(const json& report,const json& references) {
    json ranges=json::array(),indices=json::array();
    for(const auto& r:references)ranges.push_back({{"start_seconds",r.at("start_seconds")},{"end_seconds",r.at("end_seconds")}});
    const auto& analysis=report.at("speaker_analysis");const auto& turns=analysis.at("diarization").at("turns");
    const auto duration=report.at("audio_seconds").get<double>();
    std::map<std::pair<int,int>,unsigned> cache;
    for(const auto& s:analysis.at("segments")) {
        const auto& d=s.at("diarization");
        if(s.at("start_seconds").is_null()||s.at("end_seconds").is_null()||d.at("turn_id").is_null()||(d.value("review_reason","")=="speaker_change_or_overlap"||d.value("review_reason","")=="outside_speech_turn")) {indices.push_back(nullptr);continue;}
        const auto id=d.at("turn_id").get<std::size_t>();if(id>=turns.size())throw std::runtime_error("Invalid turn reference");
        const auto& turn=turns[id];const double a=turn.at("start_seconds"),b=std::min(duration,turn.at("end_seconds").get<double>());
        if(b-a<2) {indices.push_back(nullptr);continue;}
        // Context is bounded by the detected turn. Never borrow a neighbouring voice.
        const double midpoint=(s.at("start_seconds").get<double>()+s.at("end_seconds").get<double>())/2;
        const double start=std::clamp(midpoint-2,a,std::max(a,b-4)),end=std::min(b,start+4);
        bool overlap=false;
        for(const auto& other:turns)if(other.at("speaker")!=turn.at("speaker")&&std::min(end,other.at("end_seconds").get<double>())-std::max(start,other.at("start_seconds").get<double>())>.03){overlap=true;break;}
        if(overlap){indices.push_back(nullptr);continue;}
        const auto key=std::make_pair(static_cast<int>(start*1000),static_cast<int>(end*1000));
        if(!cache.contains(key)){cache[key]=static_cast<unsigned>(ranges.size());ranges.push_back({{"start_seconds",start},{"end_seconds",end}});}
        indices.push_back(cache.at(key));
    }
    return {{"ranges",ranges},{"segment_indices",indices},{"reference_count",references.size()}};
}
json identify_references(const json& report,const json& references,const json& plan,const json& features) {
    if(features.size()!=plan.at("ranges").size()||references.size()!=plan.at("reference_count"))throw std::runtime_error("Incompatible reference features");
    constexpr double minimum=.65,margin=.12,cohesion=.50;
    std::map<std::string,std::vector<std::vector<double>>> people;
    for(std::size_t i=0;i<references.size();++i){const auto& r=references[i];if(!r.value("confirmed",false))throw std::runtime_error("Unconfirmed reference");auto v=unit(features[i]);if(!v.empty())people[r.at("label").get<std::string>()].push_back(v);else people[r.at("label").get<std::string>()];}
    if(people.empty()||people.size()>12)throw std::runtime_error("Invalid reference people");
    // Two independently selected, non-overlapping samples are required per person.
    std::map<std::string,bool> usable;json people_summary=json::array();
    for(const auto& [name,vectors]:people) {
        bool independent=false;double cross=1;
        for(std::size_t i=0;i<references.size();++i)for(std::size_t j=i+1;j<references.size();++j)if(references[i]["label"]==name&&references[j]["label"]==name &&
            (references[i]["end_seconds"].get<double>()<=references[j]["start_seconds"].get<double>()||references[j]["end_seconds"].get<double>()<=references[i]["start_seconds"].get<double>()))independent=true;
        for(std::size_t i=0;i<vectors.size();++i)for(std::size_t j=i+1;j<vectors.size();++j)cross=std::min(cross,cosine(vectors[i],vectors[j]));
        usable[name]=independent&&vectors.size()>=2&&cross>=cohesion;
        people_summary.push_back({{"label",name},{"sample_count",vectors.size()},{"usable",usable[name]},{"reason",usable[name]?"ready":vectors.size()<2||!independent?"need_two_samples":"inconsistent_samples"},{"minimum_reference_similarity",vectors.size()>1?json(cross):json(nullptr)}});
    }
    // Confusable reference sets must abstain instead of giving a misleading winner.
    for(const auto& [a,av]:people)for(const auto& [b,bv]:people)if(a<b) {
        double cross=-1;for(const auto& x:av)for(const auto& y:bv)cross=std::max(cross,cosine(x,y));
        if(cross>=minimum){usable[a]=false;usable[b]=false;for(auto& p:people_summary)if(p["label"]==a||p["label"]==b){p["usable"]=false;p["reason"]="confusable_people";}}
    }
    const auto expected=report.at("speaker_analysis").value("diarization",json::object()).value("expected_speakers",0u);
    const bool roster_complete=people.size()>=std::max(2u,expected);
    json result=report;auto& segments=result["speaker_analysis"]["segments"];unsigned assigned=0;
    for(std::size_t i=0;i<segments.size();++i) {
        json identity={{"status","unidentified"},{"label",nullptr},{"cosine_similarity",nullptr},{"margin",nullptr},{"reason","insufficient_audio"}};
        const auto index=plan["segment_indices"][i];
        if(!index.is_null()) {
            const auto query=unit(features.at(index.get<std::size_t>()));
            std::vector<std::pair<double,std::string>> scores;
            // Keep unusable people as competitors; their absence cannot boost another name.
            for(const auto& [name,vectors]:people){double score=-1;if(!query.empty()&&!vectors.empty()){score=0;for(const auto& v:vectors)score+=cosine(query,v);score/=static_cast<double>(vectors.size());}scores.emplace_back(score,name);}
            std::sort(scores.rbegin(),scores.rend());
            const auto best=scores.front();const auto difference=scores.size()>1?best.first-scores[1].first:0.;
            identity["cosine_similarity"]=best.first;identity["margin"]=difference;
            const bool accepted=roster_complete&&scores.size()>1&&usable[best.second]&&best.first>=minimum&&difference>=margin;
            identity["reason"]=!roster_complete?"missing_participant_references":scores.size()<2?"need_competing_people":!usable[best.second]?"invalid_references":best.first<minimum?"low_similarity":difference<margin?"ambiguous":"matched_reference";
            if(accepted){identity["status"]="suggested";identity["label"]=best.second;assigned++;}
        }
        segments[i]["reference_identity"]=identity;
    }
    result["speaker_analysis"]["reference_identification"]={{"method","campplus_confirmed_samples_v1"},{"people",people_summary},{"minimum_cosine",minimum},{"minimum_margin",margin},{"minimum_reference_similarity",cohesion},{"pt_br_calibration",false},{"suggested_segments",assigned},{"pending_segments",segments.size()-assigned}};
    result["speaker_analysis"]["confirmed_references"]=references;
    return result;
}
}
