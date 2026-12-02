#pragma once
#include <nlohmann/json.hpp>
#include <string>

namespace sister_audio {
// Windows follow observed word times; they are not asserted speaker turns.
nlohmann::json reference_windows(const nlohmann::json& report, const nlohmann::json& references);
nlohmann::json identify_references(const nlohmann::json& report, const nlohmann::json& references, const nlohmann::json& plan, const nlohmann::json& features);
nlohmann::json speaker_windows(const nlohmann::json& asr);
nlohmann::json align_speaker_turns(const nlohmann::json& asr, const nlohmann::json& turns);
nlohmann::json match_speakers(const nlohmann::json& windows, const nlohmann::json& features,
                              const nlohmann::json& profiles);
void suggest_speaker_context(nlohmann::json& analysis);
std::string speaker_srt(const nlohmann::json& report);
nlohmann::json diarize_speakers(const nlohmann::json& segments, const nlohmann::json& features, unsigned expected_speakers = 0);
}
