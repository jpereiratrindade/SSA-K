#include <sherpa-onnx/c-api/c-api.h>
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <cstdlib>
#include <unistd.h>

namespace fs = std::filesystem;
using nlohmann::json;
namespace {
int32_t progress(int32_t done, int32_t total, void* context) {
    const auto& cancel = *static_cast<fs::path*>(context);
    if (cancel.empty()) return 0;
    if (fs::exists(cancel)) _exit(130);
    const auto temporary = cancel.parent_path() / "diarization-progress.tmp";
    {
        std::ofstream file(temporary);
        file << json{{"phase", "diarizing"}, {"completed", done}, {"total", total},
                     {"percent", total ? done*100/total : 0}}.dump();
    }
    fs::permissions(temporary, fs::perms::owner_read | fs::perms::owner_write);
    fs::rename(temporary, cancel.parent_path() / "progress.json");
    return 0;
}
}
int main(int argc, char** argv) {
    try {
        if (argc != 5) throw std::runtime_error("Expected 16kHz WAV, model directory, expected count and cancel path");
        const auto model = fs::path(argv[2]);
        const auto segmentation = (model / "sherpa-onnx-pyannote-segmentation-3-0/model.onnx").string();
        const auto embedding = (model / "identity-campplus.onnx").string();
        const auto expected = std::stoi(argv[3]);
        if (expected < 0 || expected > 12) throw std::runtime_error("Invalid expected count");
        fs::path cancel(argv[4]);
        if (!cancel.empty() && fs::exists(cancel)) return 130;
        SherpaOnnxOfflineSpeakerDiarizationConfig config{};
        config.segmentation.pyannote.model = segmentation.c_str();
        config.segmentation.pyannote.window_shift_ratio = .1f;
        config.segmentation.num_threads = 4; config.segmentation.provider = "cpu";
        config.embedding.model = embedding.c_str(); config.embedding.num_threads = 4; config.embedding.provider = "cpu";
        config.clustering.num_clusters = expected ? expected : -1;
        config.clustering.threshold = .5f; config.clustering.compute_confidence = 1;
        config.min_duration_on = .2f; config.min_duration_off = .1f;
        const std::unique_ptr<const SherpaOnnxOfflineSpeakerDiarization, decltype(&SherpaOnnxDestroyOfflineSpeakerDiarization)>
            diarizer(SherpaOnnxCreateOfflineSpeakerDiarization(&config), SherpaOnnxDestroyOfflineSpeakerDiarization);
        if (!diarizer) throw std::runtime_error("Diarization models unavailable");
        const std::unique_ptr<const SherpaOnnxWave, decltype(&SherpaOnnxFreeWave)> wave(SherpaOnnxReadWave(argv[1]), SherpaOnnxFreeWave);
        if (!wave || wave->sample_rate != 16000 || wave->num_samples <= 0 || wave->num_samples > 16000*3600)
            throw std::runtime_error("Expected mono 16kHz WAV up to one hour");
        const std::unique_ptr<const SherpaOnnxOfflineSpeakerDiarizationResult, decltype(&SherpaOnnxOfflineSpeakerDiarizationDestroyResult)>
            result(SherpaOnnxOfflineSpeakerDiarizationProcessWithCallback(diarizer.get(), wave->samples, wave->num_samples, progress, &cancel),
                   SherpaOnnxOfflineSpeakerDiarizationDestroyResult);
        if (!result || (!cancel.empty() && fs::exists(cancel))) throw std::runtime_error("Diarization did not complete");
        const auto count = SherpaOnnxOfflineSpeakerDiarizationResultGetNumSegments(result.get());
        const std::unique_ptr<const SherpaOnnxOfflineSpeakerDiarizationSegment, decltype(&SherpaOnnxOfflineSpeakerDiarizationDestroySegment)>
            turns(SherpaOnnxOfflineSpeakerDiarizationResultSortByStartTime(result.get()), SherpaOnnxOfflineSpeakerDiarizationDestroySegment);
        json output = {{"method", "sherpa_onnx_pyannote_campplus"}, {"runtime_version", "2.0.3"},
                       {"embedding_model", "3dspeaker_campplus_en_voxceleb_16k"},
                       {"expected_speakers", expected}, {"count_source", expected ? "operator" : "estimated"}, {"turns", json::array()}};
        for (int32_t i = 0; i < count; ++i) {
            const auto& turn = turns.get()[i];
            output["turns"].push_back({{"start_seconds", turn.start}, {"end_seconds", turn.end}, {"speaker", turn.speaker},
                {"confidence", turn.confidence >= -1 && turn.confidence <= 1 ? json(turn.confidence) : json(nullptr)}});
        }
        std::cout << output.dump() << '\n';
        return 0;
    } catch (const std::exception&) {
        std::cerr << "Local speaker-turn inference unavailable\n";
        return 1;
    }
}
