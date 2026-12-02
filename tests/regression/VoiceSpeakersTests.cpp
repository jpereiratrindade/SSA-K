#include "sister_audio/voice_speakers.hpp"
#include <iostream>
#include <stdexcept>
using nlohmann::json;
namespace {
void require(bool value, const char* message) { if (!value) { throw std::runtime_error(message); } }
json feature(const json& embedding) { return {{"available", true}, {"embedding", embedding}}; }
}
int main() {
    try {
        const auto windows = sister_audio::speaker_windows({{"audio_seconds", 12}, {"timestamp_granularity", "word"},
            {"chunks", {{{"text", "Olá"}, {"timestamp", {0, 1}}}, {{"text", " Maria"}, {"timestamp", {1, 2}}},
                         {{"text", "Oi"}, {"timestamp", {5, 7}}}, {{"text", " sem tempo"}, {"timestamp", {nullptr, nullptr}}}}}});
        require(windows.size() == 3, "Pause and missing times must separate windows");
        require(windows[0]["text"] == "Olá Maria" && windows[0]["end_seconds"] == 2, "Must retain word alignment");
        require(windows[2]["start_seconds"].is_null(), "Must not invent missing times");
        const json profiles = {{{"profile_id", "maria"}, {"label", "Maria"}}, {{"profile_id", "joao"}, {"label", "João"}}};
        const auto report = sister_audio::match_speakers(windows,
            {{"references", {feature({1, 0}), feature({0, 1})}},
             {"windows", {feature({1, 0}), feature({0, 1}), feature({1, 0})}}}, profiles);
        require(report["segments"][0]["speaker"]["profile_id"] == "maria", "Must suggest first known voice");
        require(report["segments"][1]["speaker"]["profile_id"] == "joao", "Must suggest changed voice");
        require(report["segments"][2]["speaker"]["status"] == "unidentified", "Missing time must remain unidentified");
        require(report["segments"][0]["human_review"]["status"] == "pending", "Automatic suggestion cannot imply confirmation");
        require(report.dump().find("embedding") == std::string::npos, "Reports must not expose biometric vectors");
        const auto captions = sister_audio::speaker_srt(report);
        require(captions.find("Possível: Maria") != std::string::npos, "Subtitles must mark unconfirmed names");
        require(captions.find("sem tempo") == std::string::npos, "Subtitles must omit unknown times");
        const auto unknown = sister_audio::match_speakers(windows,
            {{"references", {feature({1, 0}), feature({0, 1})}},
             {"windows", {feature({-1, 0}), feature({1, 1}), {{"available", false}}}}}, profiles);
        for (const auto& segment : unknown["segments"]) { require(segment["speaker"]["profile_id"].is_null(), "Unknown voice must not inherit a profile"); }
        const auto ambiguous = sister_audio::match_speakers(windows,
            {{"references", {feature({1, 0}), feature({1, .01})}},
             {"windows", {feature({1, 0}), feature({1, 0}), feature({1, 0})}}}, profiles);
        require(ambiguous["segments"][0]["speaker"]["status"] == "unidentified", "Near-tied voices require abstention");
        require(ambiguous["segments"][0]["comparison"]["reason"] == "ambiguous", "Explain ambiguity separately from low similarity");
        require(ambiguous["segments"][0]["comparison"]["candidates"].size() == 2, "Record scores only for selected references");
        require(ambiguous["reference_comparisons"].size() == 1, "Compare the selected references for diagnosis");
        require(ambiguous["compared_profiles"][0]["label"] == "Maria", "Preserve selected reference labels");
        auto same_person = profiles;
        same_person[0]["speaker_name"] = "José Pedro"; same_person[1]["speaker_name"] = "José Pedro";
        const auto grouped = sister_audio::match_speakers(windows,
            {{"references", {feature({1, 0}), feature({1, .01})}},
             {"windows", {feature({1, 0}), feature({1, 0}), feature({1, 0})}}}, same_person);
        require(grouped["segments"][0]["speaker"]["label"] == "José Pedro", "Duplicate references declared as one speaker must not compete");
        require(grouped["segments"][0]["speaker"]["margin"].is_null(), "Only one declared speaker has no competing margin");
        require(grouped["segments"][0]["speaker"]["speaker_id"] == "maria", "Speaker group uses a stable representative");
        same_person.push_back({{"profile_id", "leandro"}, {"label", "Leandro"}, {"speaker_name", "Leandro"}});
        const auto distinct = sister_audio::match_speakers(windows,
            {{"references", {feature({1, 0}), feature({1, .01}), feature({0, 1})}},
             {"windows", {feature({1, 0}), feature({0, 1}), feature({1, 0})}}}, same_person);
        require(distinct["segments"][1]["speaker"]["label"] == "Leandro", "Compare against other declared speakers");
        const auto short_windows = sister_audio::speaker_windows({{"audio_seconds", 1}, {"timestamp_granularity", "word"},
            {"chunks", {{{"text", "Oi"}, {"timestamp", {0, .5}}}}}});
        const auto short_report = sister_audio::match_speakers(short_windows,
            {{"references", {feature({1, 0}), feature({0, 1})}}, {"windows", {feature({1, 0})}}}, profiles);
        require(short_report["segments"][0]["speaker"]["status"] == "unidentified", "Short speech requires abstention");
        require(short_report["segments"][0]["comparison"]["reason"] == "too_short", "Explain skipped short speech");
        const auto broken_reference = sister_audio::match_speakers(windows,
            {{"references", {feature({1, 0}), {{"available", false}}}},
             {"windows", {feature({1, 0}), feature({1, 0}), feature({1, 0})}}}, profiles);
        require(!broken_reference["available"].get<bool>(), "Missing selected reference must disable suggestions");
        const auto invalid_vectors = sister_audio::match_speakers(windows,
            {{"references", {feature({1, 0}), feature({0, 1})}},
             {"windows", {feature({0, 0}), feature({1}), feature({0, 0})}}}, profiles);
        require(!invalid_vectors["available"].get<bool>(), "Invalid neural features must preserve transcription without suggestions");
        const auto anonymous = sister_audio::diarize_speakers(windows,
            {{"windows", {feature({1, 0}), feature({0, 1}), feature({1, 0})}}});
        require(anonymous["diarization"]["clusters"].size() == 2, "Distinct voice features should form anonymous groups");
        require(anonymous["segments"][0]["diarization"]["label"] == "Voz 1", "First voice is numbered without claiming an identity");
        require(anonymous["segments"][1]["diarization"]["label"] == "Voz 2", "Second distinct voice gets another group");
        require(anonymous["segments"][2]["diarization"]["cluster_id"].is_null(), "Missing times cannot acquire a guessed voice group");
        require(anonymous.dump().find("embedding") == std::string::npos, "Anonymous grouping must not export embeddings");
        json six_windows = json::array(), six_features = json::array();
        for (unsigned repeat = 0; repeat < 3; ++repeat) {
            for (unsigned i = 0; i < 6; ++i) {
                std::vector<double> embedding(6, .3); embedding[i] = 1.;
                six_windows.push_back({{"text", "fala"}, {"start_seconds", six_windows.size()*3}, {"end_seconds", six_windows.size()*3+2}});
                six_features.push_back(feature(embedding));
            }
        }
        const auto guided = sister_audio::diarize_speakers(six_windows, {{"windows", six_features}}, 6);
        require(guided["diarization"]["clusters"].size() == 6, "Guided clustering must recover six distinct repeated features");
        require(guided["diarization"]["count_source"] == "operator", "Expected count must never be presented as automatic detection");
        for (unsigned i = 0; i < 6; ++i) {
            require(guided["segments"][i]["diarization"]["cluster_id"] == guided["segments"][i+6]["diarization"]["cluster_id"], "Repeated evidence must keep its group");
        }
        const auto duplicate = sister_audio::diarize_speakers(windows, {{"windows", {feature({1, 0}), feature({1, 0}), feature({1, 0})}}}, 6);
        require(duplicate["diarization"]["clusters"].size() == 1, "Identical evidence must not fabricate six groups");
        const auto by_turns = sister_audio::align_speaker_turns({{"audio_seconds",12},{"timestamp_granularity","word"},
            {"chunks", {{{"text","Marcos?"},{"timestamp",{0,2}}},{{"text"," Carla."},{"timestamp",{2,4}}},
                        {{"text"," mistura"},{"timestamp",{4,6}}},{{"text"," fraca"},{"timestamp",{8,10}}},
                        {{"text"," sem tempo"},{"timestamp",{nullptr,nullptr}}}}}},
            {{"turns", {{{"start_seconds",0},{"end_seconds",2},{"speaker",10},{"confidence",.9}},
                        {{"start_seconds",2},{"end_seconds",5},{"speaker",20},{"confidence",.9}},
                        {{"start_seconds",4.5},{"end_seconds",6},{"speaker",10},{"confidence",.9}},
                        {{"start_seconds",8},{"end_seconds",11},{"speaker",20},{"confidence",-.1}}}}});
        require(by_turns["segments"].size()==5,"Speaker change must split contiguous text before reference comparison");
        require(by_turns["segments"][0]["diarization"]["cluster_id"]=="voice-1" && by_turns["segments"][1]["diarization"]["cluster_id"]=="voice-2","Turns must keep different speakers separate at a question boundary");
        require(by_turns["segments"][2]["diarization"]["cluster_id"].is_null(),"Overlapping/change-crossing words cannot contaminate a group");
        require(by_turns["segments"][3]["diarization"]["review_recommended"].get<bool>(),"Weak acoustic consistency must be an exception");
        require(by_turns["segments"][4]["start_seconds"].is_null(),"Missing alignment must not acquire invented timings");
        require(by_turns["diarization"]["clusters"][1]["consistent_segment_count"]==1,"Bulk naming eligibility excludes weak turns");
        require(by_turns.dump().find("embedding")==std::string::npos,"Turn reports cannot persist embeddings");
        const json refs={{{"label","Ana"},{"start_seconds",0},{"end_seconds",3},{"confirmed",true}},
                         {{"label","Ana"},{"start_seconds",4},{"end_seconds",7},{"confirmed",true}},
                         {{"label","Bruno"},{"start_seconds",10},{"end_seconds",13},{"confirmed",true}},
                         {{"label","Bruno"},{"start_seconds",14},{"end_seconds",17},{"confirmed",true}}};
        json identity_source={{"speaker_analysis",report}};
        const json plan={{"reference_count",4},{"ranges",json::array({nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr})},{"segment_indices",{4,5,6}}};
        const json vectors={{1,0},{1,0},{0,1},{0,1},{1,0},{0,1},{1,1}};
        const auto identified=sister_audio::identify_references(identity_source,refs,plan,vectors);
        require(identified["speaker_analysis"]["segments"][0]["reference_identity"]["label"]=="Ana","Confirmed references must identify independently of anonymous groups");
        require(identified["speaker_analysis"]["segments"][1]["reference_identity"]["label"]=="Bruno","Different confirmed reference must keep distinct identity");
        require(identified["speaker_analysis"]["segments"][2]["reference_identity"]["status"]=="unidentified","Ambiguous evidence must abstain");
        require(identified["speaker_analysis"]["segments"][0]["speaker"]==report["segments"][0]["speaker"],"Reference suggestions must not rewrite original evidence");
        require(identified["speaker_analysis"]["segments"][0]["human_review"]==report["segments"][0]["human_review"],"Reference suggestions must preserve human review");
        auto incomplete_roster=identity_source;incomplete_roster["speaker_analysis"]["diarization"]={{"expected_speakers",6}};
        const auto incomplete=sister_audio::identify_references(incomplete_roster,refs,plan,vectors);
        require(incomplete["speaker_analysis"]["reference_identification"]["suggested_segments"]==0,"Declared participants without references cannot be silently excluded from identification");
        auto confused_vectors=vectors;confused_vectors[2]={1,0};confused_vectors[3]={1,0};
        const auto confused=sister_audio::identify_references(identity_source,refs,plan,confused_vectors);
        require(confused["speaker_analysis"]["reference_identification"]["suggested_segments"]==0,"Confusable people cannot receive confident names");
        auto duplicate_refs=refs;duplicate_refs[1]=duplicate_refs[0];
        const auto duplicate_identity=sister_audio::identify_references(identity_source,duplicate_refs,plan,vectors);
        require(duplicate_identity["speaker_analysis"]["segments"][0]["reference_identity"]["status"]=="unidentified","Duplicate or overlapping sample cannot count as independent confirmation");
        json window_source={{"audio_seconds",12},{"speaker_analysis",by_turns}};
        const auto bounded=sister_audio::reference_windows(window_source,json::array());
        require(bounded["segment_indices"][2].is_null()&&bounded["segment_indices"][4].is_null(),"Overlapping speech and missing times cannot acquire voice samples");
        for(const auto& range:bounded["ranges"])require(range["end_seconds"].get<double>()-range["start_seconds"].get<double>()>=2,"Short turns cannot borrow a neighbouring voice");
        const auto neural=sister_audio::align_speaker_turns({{"audio_seconds",10},{"timestamp_granularity","word"},{"chunks",{{{"text","Uma voz"},{"timestamp",{0,3}}},{{"text"," dúvida"},{"timestamp",{4,7}}}}}},
            {{"method","nemotron3_native_v1"},{"confidence_measure","speaker_activity_posterior"},{"count_source","estimated"},{"expected_speakers",6},{"count_matches_expected",false},
             {"turns",{{{"start_seconds",0},{"end_seconds",3},{"speaker",1},{"confidence",.9},{"review_recommended",false}},
                        {{"start_seconds",4},{"end_seconds",7},{"speaker",2},{"confidence",.99},{"review_recommended",true}}}}});
        require(neural["diarization"]["clusters"].size()==2,"Expected count cannot invent speakers in neural output");
        require(neural["diarization"]["count_source"]=="estimated","Neural count is observed, not forced by operator");
        require(neural["segments"][1]["diarization"]["review_reason"]=="low_activity_confidence","Ambiguous neural channels must be reviewed even with high activation");
        require(neural["diarization"]["consistency_measure"]=="speaker_activity_posterior","Neural activation must not be mislabeled as silhouette or identity probability");
        json context_report={{"segments",{
            {{"text","Antes"},{"start_seconds",0},{"end_seconds",1},{"human_review",{{"status","corrected"},{"label","Carla"}}},{"diarization",{{"cluster_id","voice-1"},{"turn_id",0},{"review_recommended",false}}}},
            {{"text"," a"},{"start_seconds",nullptr},{"end_seconds",nullptr},{"human_review",{{"status","pending"},{"label",nullptr}}},{"diarization",{{"cluster_id",nullptr},{"review_reason","missing_time"}}}},
            {{"text","Depois"},{"start_seconds",2},{"end_seconds",3},{"human_review",{{"status","corrected"},{"label","Carla"}}},{"diarization",{{"cluster_id","voice-1"},{"turn_id",1},{"review_recommended",false}}}}
        }},{"diarization",{{"turns",{{{"start_seconds",0},{"end_seconds",1},{"speaker",10}},{{"start_seconds",2},{"end_seconds",3},{"speaker",10}}}}}}};
        sister_audio::suggest_speaker_context(context_report);
        require(context_report["segments"][1]["context_suggestion"]["label"]=="Carla","Short bounded same-speaker gap can have a tentative context suggestion");
        require(context_report["segments"][1]["start_seconds"].is_null()&&context_report["segments"][1]["human_review"]["status"]=="pending"&&context_report["segments"][1]["diarization"]["cluster_id"].is_null(),"Context must never invent time, rewrite acoustic attribution, or confirm a name");
        auto interrupted=context_report;interrupted["diarization"]["turns"].push_back({{"start_seconds",1.2},{"end_seconds",1.8},{"speaker",20}});
        sister_audio::suggest_speaker_context(interrupted);
        require(!interrupted["segments"][1].contains("context_suggestion"),"Competing speech must invalidate same-speaker context");
        auto changed=context_report;changed["segments"][2]["human_review"]["label"]="Marcos";sister_audio::suggest_speaker_context(changed);
        require(!changed["segments"][1].contains("context_suggestion"),"Different authors cannot be bridged");
        std::cout << "Speaker matching checks passed\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
