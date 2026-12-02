#include "sister_audio/voice_quality.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <limits>
#include <stdexcept>

namespace sister_audio {
namespace {
std::uint32_t little(const std::vector<unsigned char>& data, std::size_t offset, std::size_t size) {
    if (offset > data.size() || size > data.size() - offset) {
        throw std::runtime_error("Truncated WAV");
    }
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < size; ++i) {
        value |= static_cast<std::uint32_t>(data[offset + i]) << (8 * i);
    }
    return value;
}
bool tag(const std::vector<unsigned char>& data, std::size_t offset, const std::string& text) {
    return offset + text.size() <= data.size() && std::equal(text.begin(), text.end(), data.begin() + offset);
}
std::vector<std::u32string> words(const std::string& input) {
    std::vector<std::u32string> result;
    std::u32string word;
    for (std::size_t i = 0; i < input.size();) {
        const auto first = static_cast<unsigned char>(input[i++]);
        char32_t cp = first;
        int continuation = 0;
        if (first >= 0xF0) { cp &= 7; continuation = 3; }
        else if (first >= 0xE0) { cp &= 15; continuation = 2; }
        else if (first >= 0xC0) { cp &= 31; continuation = 1; }
        for (int j = 0; j < continuation; ++j) {
            if (i >= input.size() || (static_cast<unsigned char>(input[i]) & 0xC0) != 0x80) {
                throw std::runtime_error("Invalid UTF-8");
            }
            cp = (cp << 6) | (static_cast<unsigned char>(input[i++]) & 63);
        }
        if ((cp >= U'A' && cp <= U'Z') || (cp >= 0xC0 && cp <= 0xDE && cp != 0xD7)) {
            cp += 32;
        }
        // Canonically equivalent decomposed accents used in Portuguese.
        constexpr char32_t compositions[][3] = {
            {U'a', 0x300, U'à'}, {U'a', 0x301, U'á'}, {U'a', 0x302, U'â'}, {U'a', 0x303, U'ã'},
            {U'e', 0x301, U'é'}, {U'e', 0x302, U'ê'}, {U'i', 0x301, U'í'}, {U'o', 0x301, U'ó'},
            {U'o', 0x302, U'ô'}, {U'o', 0x303, U'õ'}, {U'u', 0x301, U'ú'}, {U'u', 0x308, U'ü'},
            {U'c', 0x327, U'ç'}
        };
        bool composed = false;
        if (!word.empty()) {
            for (const auto& item : compositions) {
                if (word.back() == item[0] && cp == item[1]) {
                    word.back() = item[2]; composed = true; break;
                }
            }
        }
        if (composed) { continue; }
        const bool letter = (cp >= U'a' && cp <= U'z') || (cp >= U'0' && cp <= U'9') ||
                            (cp >= 0xE0 && cp <= 0xFF && cp != 0xF7);
        if (letter) { word.push_back(cp); }
        else if (!word.empty()) { result.push_back(word); word.clear(); }
    }
    if (!word.empty()) { result.push_back(word); }
    return result;
}
struct Edits {
    std::size_t s{}, d{}, i{};
    std::size_t cost() const { return s + d + i; }
};
template <typename T> Edits distance(const std::vector<T>& expected, const std::vector<T>& recognized) {
    std::vector<Edits> previous(recognized.size() + 1), current(previous.size());
    for (std::size_t j = 0; j < previous.size(); ++j) { previous[j].i = j; }
    for (std::size_t i = 1; i <= expected.size(); ++i) {
        current[0] = {0, i, 0};
        for (std::size_t j = 1; j <= recognized.size(); ++j) {
            auto best = previous[j - 1];
            if (expected[i - 1] != recognized[j - 1]) { ++best.s; }
            auto deletion = previous[j]; ++deletion.d;
            auto insertion = current[j - 1]; ++insertion.i;
            if (deletion.cost() < best.cost()) { best = deletion; }
            if (insertion.cost() < best.cost()) { best = insertion; }
            current[j] = best;
        }
        previous.swap(current);
    }
    return previous.back();
}
} // namespace

VoiceAudioMetrics measure_voice_audio(const std::filesystem::path& path) {
    if (std::filesystem::file_size(path) > 256 * 1024 * 1024) { throw std::runtime_error("WAV too large"); }
    std::ifstream stream(path, std::ios::binary);
    std::vector<unsigned char> data{std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
    if (!tag(data, 0, "RIFF") || !tag(data, 8, "WAVE")) { throw std::runtime_error("Expected PCM WAV"); }
    std::size_t start = 0, count = 0;
    int channels = 0, rate = 0;
    for (std::size_t offset = 12; offset + 8 <= data.size();) {
        const auto size = little(data, offset + 4, 4);
        const auto body = offset + 8;
        if (size > data.size() - body) { throw std::runtime_error("Invalid WAV chunk"); }
        if (tag(data, offset, "fmt ")) {
            if (size < 16 || little(data, body, 2) != 1 || little(data, body + 14, 2) != 16) {
                throw std::runtime_error("Expected PCM16 WAV");
            }
            channels = static_cast<int>(little(data, body + 2, 2));
            rate = static_cast<int>(little(data, body + 4, 4));
        } else if (tag(data, offset, "data")) { start = body; count = size; }
        offset = body + size + size % 2;
    }
    if (channels < 1 || channels > 8 || rate < 8000 || rate > 192000 || !count || count % (2 * channels)) {
        throw std::runtime_error("Invalid PCM audio");
    }
    const auto frames = count / (2 * channels);
    const std::size_t frame_size = static_cast<std::size_t>(rate / 100); // 10ms RMS silence, not zero crossings.
    double energy = 0, peak = 0, frame_energy = 0;
    std::size_t clipped = 0, silent = 0, frame_count = 0;
    for (std::size_t i = 0; i < frames; ++i) {
        double sum_energy = 0;
        for (int channel = 0; channel < channels; ++channel) {
            const auto raw = little(data, start + 2 * (i * channels + channel), 2);
            const double value = (raw >= 32768 ? static_cast<int>(raw) - 65536 : static_cast<int>(raw)) / 32768.0;
            peak = std::max(peak, std::abs(value));
            if (std::abs(value) >= 32760.0 / 32768) { ++clipped; }
            sum_energy += value * value;
        }
        energy += sum_energy;
        frame_energy += sum_energy / channels;
        ++frame_count;
        if (frame_count == frame_size || i + 1 == frames) {
            if (std::sqrt(frame_energy / frame_count) < 0.01) { silent += frame_count; }
            frame_energy = 0; frame_count = 0;
        }
    }
    const double rms = std::sqrt(energy / (frames * channels));
    return {static_cast<double>(frames) / rate, 20 * std::log10(std::max(peak, 1e-6)),
            20 * std::log10(std::max(rms, 1e-6)), 100.0 * clipped / (frames * channels),
            100.0 * silent / frames, rate, channels};
}

VoiceTextMetrics measure_voice_text(const std::string& expected, const std::string& recognized) {
    auto ref = words(expected), cand = words(recognized);
    if (ref.empty()) { throw std::runtime_error("Expected transcript is empty"); }
    std::vector<char32_t> ref_chars, cand_chars;
    for (const auto& word : ref) { ref_chars.insert(ref_chars.end(), word.begin(), word.end()); }
    for (const auto& word : cand) { cand_chars.insert(cand_chars.end(), word.begin(), word.end()); }
    if (ref_chars.size() > 20000 || cand_chars.size() > 20000) { throw std::runtime_error("Transcript too long"); }
    const auto w = distance(ref, cand), c = distance(ref_chars, cand_chars);
    return {ref.size(), w.s, w.d, w.i, ref_chars.size(), c.cost(),
            static_cast<double>(w.cost()) / ref.size(), static_cast<double>(c.cost()) / ref_chars.size()};
}

std::vector<std::string> normalize_voice_words(const std::string& text) {
    std::vector<std::string> result;
    for (const auto& word : words(text)) {
        std::string encoded;
        for (const auto cp : word) {
            if (cp < 0x80) { encoded += static_cast<char>(cp); }
            else if (cp < 0x800) {
                encoded += static_cast<char>(0xC0 | (cp >> 6));
                encoded += static_cast<char>(0x80 | (cp & 63));
            } else if (cp < 0x10000) {
                encoded += static_cast<char>(0xE0 | (cp >> 12));
                encoded += static_cast<char>(0x80 | ((cp >> 6) & 63));
                encoded += static_cast<char>(0x80 | (cp & 63));
            } else {
                encoded += static_cast<char>(0xF0 | (cp >> 18));
                encoded += static_cast<char>(0x80 | ((cp >> 12) & 63));
                encoded += static_cast<char>(0x80 | ((cp >> 6) & 63));
                encoded += static_cast<char>(0x80 | (cp & 63));
            }
        }
        result.push_back(encoded);
    }
    return result;
}

double voice_cosine_similarity(const std::vector<double>& reference, const std::vector<double>& candidate) {
    if (reference.empty() || reference.size() != candidate.size()) { throw std::runtime_error("Invalid embeddings"); }
    double dot = 0, a = 0, b = 0;
    for (std::size_t i = 0; i < reference.size(); ++i) {
        if (!std::isfinite(reference[i]) || !std::isfinite(candidate[i])) { throw std::runtime_error("Nonfinite embedding"); }
        dot += reference[i] * candidate[i]; a += reference[i] * reference[i]; b += candidate[i] * candidate[i];
    }
    if (a <= 0 || b <= 0) { throw std::runtime_error("Empty speaker signal"); }
    return std::clamp(dot / std::sqrt(a * b), -1.0, 1.0);
}
} // namespace sister_audio
