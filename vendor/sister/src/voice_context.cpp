#include "sister_audio/voice_speakers.hpp"
#include <algorithm>
#include <sstream>

namespace sister_audio {
void suggest_speaker_context(nlohmann::json& analysis) {
    using nlohmann::json;
    if(!analysis.is_object()||!analysis.contains("segments")||!analysis["segments"].is_array())return;
    auto& segments=analysis.at("segments");
    const auto turns=analysis.value("diarization",json::object()).value("turns",json::array());
    unsigned suggested=0;
    for(auto& s:segments)s.erase("context_suggestion");
    for(std::size_t i=0;i<segments.size();++i) {
        auto& s=segments[i];
        if(s.at("human_review").value("status",std::string{})!="pending"||!s.contains("diarization"))continue;
        const auto reason=s["diarization"].value("review_reason",std::string{});
        if(reason!="missing_time"&&reason!="outside_speech_turn")continue;
        std::size_t left=i,right=i;
        while(left>0&&i-left<10&&segments[left]["human_review"]["status"]=="pending")--left;
        while(right<segments.size()&&right-i<10&&segments[right]["human_review"]["status"]=="pending")++right;
        if(left==i||right==segments.size()||right-left>10)continue;
        const auto& a=segments[left];const auto& b=segments[right];
        const auto& ar=a.at("human_review");const auto& br=b.at("human_review");
        if(ar["status"]=="pending"||ar["status"]=="unidentified"||br["status"]=="unidentified"||ar.contains("parts")||br.contains("parts")||
           !ar["label"].is_string()||ar["label"]!=br["label"]||!a.contains("diarization")||!b.contains("diarization")||
           a.at("end_seconds").is_null()||b.at("start_seconds").is_null())continue;
        const double start=a["end_seconds"],end=b["start_seconds"];
        if(end<start||end-start>3)continue;
        unsigned words=0;bool mixed=false;
        for(std::size_t k=left+1;k<right;++k) {
            std::istringstream text(segments[k].at("text").get<std::string>());std::string word;while(text>>word)++words;
            const auto r=segments[k].value("diarization",json::object()).value("review_reason",std::string{});
            if(r!="missing_time"&&r!="outside_speech_turn")mixed=true;
            if(!segments[k]["start_seconds"].is_null()&&(segments[k]["start_seconds"].get<double>()<start-.05||segments[k]["end_seconds"].get<double>()>end+.05))mixed=true;
        }
        if(words>6||mixed)continue;
        const auto& ad=a["diarization"];const auto& bd=b["diarization"];
        if(ad.value("review_recommended",true)||bd.value("review_recommended",true)||!ad.contains("turn_id")||!bd.contains("turn_id")||ad.at("turn_id").is_null()||bd.at("turn_id").is_null())continue;
        const auto li=ad["turn_id"].get<std::size_t>(),ri=bd["turn_id"].get<std::size_t>();
        if(li>=turns.size()||ri>=turns.size()||ad["cluster_id"].is_null()||ad["cluster_id"]!=bd["cluster_id"]||turns[li]["speaker"]!=turns[ri]["speaker"])continue;
        bool competing=false;
        for(const auto& t:turns)if(t["speaker"]!=turns[li]["speaker"]&&std::min(end,t["end_seconds"].get<double>())-std::max(start,t["start_seconds"].get<double>())>.03){competing=true;break;}
        if(competing)continue;
        s["context_suggestion"]={{"label",ar["label"]},{"cluster_id",ad["cluster_id"]},{"reason","same_speaker_surrounding_context"},{"review_required",true},{"acoustic_identification",false}};
        ++suggested;
    }
    analysis["contextual_attribution"]={{"method","bounded_continuity_v1"},{"maximum_gap_seconds",3},{"maximum_words",6},{"suggested_segments",suggested},{"human_review_unchanged",true}};
}
}
