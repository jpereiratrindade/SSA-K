#include "sister_audio/voice_speakers.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>
#include <vector>

using nlohmann::json;
namespace sister_audio {
json align_speaker_turns(const json& asr, const json& native) {
    const auto duration = asr.at("audio_seconds").get<double>();
    if (asr.value("timestamp_granularity", "") != "word" || !std::isfinite(duration) || duration <= 0 || duration > 3600)
        throw std::runtime_error("Word-aligned ASR required");
    struct Turn { double start, end; int speaker; json confidence; bool model_review; };
    const bool neural=native.value("confidence_measure",std::string{})=="speaker_activity_posterior";
    std::vector<Turn> turns;
    std::map<int, unsigned> numbering;
    for (const auto& t : native.at("turns")) {
        const double a = t.at("start_seconds"), b = t.at("end_seconds");
        const int speaker = t.at("speaker");
        if (!std::isfinite(a) || !std::isfinite(b) || a < 0 || b <= a || b > duration+.1 || speaker < 0)
            throw std::runtime_error("Invalid speaker turns");
        const auto confidence = t.value("confidence", json(nullptr));
        if (!confidence.is_null() && (!confidence.is_number() || !std::isfinite(confidence.get<double>()) || confidence.get<double>() < -1 || confidence.get<double>() > 1))
            throw std::runtime_error("Invalid turn confidence");
        turns.push_back({a, std::min(b,duration), speaker, confidence, t.value("review_recommended",false)});
    }
    std::stable_sort(turns.begin(),turns.end(),[](const auto& a,const auto& b){return a.start<b.start;});
    for (const auto& t : turns) if (!numbering.contains(t.speaker)) numbering[t.speaker] = numbering.size()+1;
    if (numbering.size() > 12) throw std::runtime_error("Too many speaker groups; supply expected count");
    json segments = json::array();
    for (const auto& word : asr.at("chunks")) {
        const auto text = word.value("text", "");
        if (text.find_first_not_of(" \n\r\t") == std::string::npos) continue;
        const auto timestamp = word.value("timestamp",json::array());
        json start = nullptr, end = nullptr;
        int assigned = -1, turn_index = -1;
        json confidence = nullptr;
        std::string reason = "missing_time";
        if (timestamp.is_array() && timestamp.size() == 2 && timestamp[0].is_number() && timestamp[1].is_number()) {
            const double a = timestamp[0], b = timestamp[1];
            if (std::isfinite(a) && std::isfinite(b) && a >= 0 && b > a && b <= duration) {
                start = a; end = b;
                std::map<int,double> coverage;
                double best_turn = 0;
                for (std::size_t i=0;i<turns.size();++i) {
                    const auto& t = turns[i];
                    const double overlap = std::max(0.,std::min(b,t.end)-std::max(a,t.start));
                    coverage[t.speaker] += overlap;
                    if (overlap > best_turn) { best_turn=overlap;turn_index=static_cast<int>(i); }
                }
                if (turn_index >= 0) {
                    const auto& t = turns[turn_index];
                    double competitor = 0;
                    for (const auto& [speaker,overlap] : coverage) if (speaker != t.speaker) competitor=std::max(competitor,overlap);
                    if (competitor > .03 && competitor/(b-a) >= .1) reason="speaker_change_or_overlap";
                    else if (coverage[t.speaker]/(b-a) < .6) reason="outside_speech_turn";
                    else {
                        assigned=t.speaker;confidence=t.confidence;reason="consistent";
                        // Sherpa reports a silhouette coefficient, not a probability.
                        // Non-positive means no preference for this group over its competitor.
                        if(neural && (t.model_review || confidence.is_null() || confidence.get<double>()<.65))reason="low_activity_confidence";
                        else if (!neural && (confidence.is_null() || confidence.get<double>() <= 0)) reason="low_turn_consistency";
                        else if (t.end-t.start < 1.) reason="short_turn";
                    }
                } else reason="outside_speech_turn";
            }
        }
        const bool reliable = reason == "consistent";
        const auto id = assigned < 0 ? json(nullptr) : json("voice-"+std::to_string(numbering.at(assigned)));
        json diarization={{"cluster_id",id},{"label",assigned < 0 ? "Voz não separada" : "Voz "+std::to_string(numbering.at(assigned))},
            {"status",assigned < 0 ? "unavailable" : "estimated"},{"confidence",confidence},{"review_recommended",!reliable},
            {"review_reason",reason},{"turn_id",turn_index < 0 ? json(nullptr) : json(turn_index)}};
        if (!start.is_null() && !segments.empty() && !segments.back()["end_seconds"].is_null() &&
            segments.back()["diarization"] == diarization && start.get<double>() >= segments.back()["end_seconds"].get<double>()-.05 &&
            start.get<double>()-segments.back()["end_seconds"].get<double>() <= .6 &&
            end.get<double>()-segments.back()["start_seconds"].get<double>() <= 4) {
            segments.back()["text"] = segments.back()["text"].get<std::string>()+text;
            segments.back()["end_seconds"] = std::max(end.get<double>(),segments.back()["end_seconds"].get<double>());
        } else segments.push_back({{"text",text},{"start_seconds",start},{"end_seconds",end},{"diarization",diarization}});
        if (segments.size()>4000) throw std::runtime_error("Too many speech windows");
    }
    json clusters=json::array();
    for (unsigned n=1;n<=numbering.size();++n) {
        const auto id="voice-"+std::to_string(n);
        json samples=json::array();unsigned count=0, stable=0;
        json first=nullptr,last=nullptr;
        std::vector<std::pair<double,std::size_t>> candidates;
        for (std::size_t i=0;i<segments.size();++i) {
            const auto& s=segments[i];if(s["diarization"]["cluster_id"]!=id)continue;
            count++;if(first.is_null())first=s["start_seconds"];last=s["end_seconds"];
            if(!s["diarization"]["review_recommended"].get<bool>()) {
                stable++;
                if(s["end_seconds"].get<double>()-s["start_seconds"].get<double>()>=1.5)
                    candidates.emplace_back(s["diarization"]["confidence"].get<double>(),i);
            }
        }
        if (!count) continue;
        std::stable_sort(candidates.begin(),candidates.end(),[](const auto& a,const auto& b){return a.first>b.first;});
        for(const auto& candidate:candidates) {
            const auto at=segments[candidate.second]["start_seconds"].get<double>();
            bool distant=true;
            for(const auto& index:samples) if(std::abs(at-segments[index.get<std::size_t>()]["start_seconds"].get<double>())<15)distant=false;
            if(distant)samples.push_back(candidate.second);
            if(samples.size()==5)break;
        }
        clusters.push_back({{"cluster_id",id},{"label","Voz "+std::to_string(n)},{"segment_count",count},
            {"consistent_segment_count",stable},{"review_segment_count",count-stable},{"sample_segment_indices",samples},
            {"start_seconds",first},{"end_seconds",last}});
    }
    json policy={{"available",!clusters.empty()},{"method",native.value("method", "speaker_turn_alignment")},{"runtime_version",native.value("runtime_version", "")},
        {"clusters",clusters},{"turns",native.at("turns")},{"count_source",native.value("count_source","estimated")},
        {"expected_speakers",native.value("expected_speakers",0)},{"speaker_turn_boundaries",true},{"overlapping_speech_separated",false},
        {"minimum_turn_consistency",neural? .65:0},{"consistency_measure",neural?"speaker_activity_posterior":"silhouette_positive"},{"pt_br_calibration",false},{"maximum_clusters",12}};
    if(neural){policy["speaker_capacity"]=8;policy["count_matches_expected"]=native.value("count_matches_expected",json(nullptr));}
    return {{"segments",segments},{"diarization",policy}};
}
}
