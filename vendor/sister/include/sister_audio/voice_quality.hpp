#pragma once
#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace sister_audio {
struct VoiceAudioMetrics {
    double duration{}, peak_dbfs{}, rms_dbfs{}, clipping_percent{}, silence_percent{};
    int sample_rate{}, channels{};
};
struct VoiceTextMetrics {
    std::size_t words{}, substitutions{}, deletions{}, insertions{}, characters{}, character_errors{};
    double wer{}, cer{};
};
VoiceAudioMetrics measure_voice_audio(const std::filesystem::path& path);
VoiceTextMetrics measure_voice_text(const std::string& expected, const std::string& recognized);
std::vector<std::string> normalize_voice_words(const std::string& text);
double voice_cosine_similarity(const std::vector<double>& reference, const std::vector<double>& candidate);
} // namespace sister_audio
