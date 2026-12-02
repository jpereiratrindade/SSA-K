// Neural inference only. Vectors leave through a private pipe and are never written.
#include <sherpa-onnx/c-api/c-api.h>
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <cmath>
#include <unistd.h>
using nlohmann::json;
namespace fs=std::filesystem;
int main(int argc,char** argv) {
 try {
    if(argc!=5)throw std::runtime_error("Expected audio, embedding model, ranges and cancellation path");
    std::ifstream input(argv[3]);const auto request=json::parse(input);
    const auto& ranges=request.at("ranges");if(!ranges.is_array()||ranges.size()>5000)throw std::runtime_error("Invalid ranges");
    const fs::path cancel(argv[4]);
    SherpaOnnxSpeakerEmbeddingExtractorConfig config{};config.model=argv[2];config.num_threads=4;config.provider="cpu";
    const std::unique_ptr<const SherpaOnnxSpeakerEmbeddingExtractor,decltype(&SherpaOnnxDestroySpeakerEmbeddingExtractor)> extractor(SherpaOnnxCreateSpeakerEmbeddingExtractor(&config),SherpaOnnxDestroySpeakerEmbeddingExtractor);
    const std::unique_ptr<const SherpaOnnxWave,decltype(&SherpaOnnxFreeWave)> wave(SherpaOnnxReadWave(argv[1]),SherpaOnnxFreeWave);
    if(!extractor||!wave||wave->sample_rate!=16000||wave->num_samples<=0||wave->num_samples>16000*3600)throw std::runtime_error("Invalid inference input");
    const auto dim=SherpaOnnxSpeakerEmbeddingExtractorDim(extractor.get());if(dim<=0||dim>2048)throw std::runtime_error("Invalid embedding dimension");
    json output=json::array();
    for(const auto& r:ranges) {
        if(!cancel.empty()&&fs::exists(cancel))return 130;
        if(r.is_null()) {output.push_back(nullptr);continue;}
        const double start=r.at("start_seconds"),end=r.at("end_seconds");
        if(!std::isfinite(start)||!std::isfinite(end)||start<0||end*16000>wave->num_samples+1||end-start<2||end-start>30)throw std::runtime_error("Invalid sample interval");
        const auto offset=static_cast<int>(start*16000),size=std::min(static_cast<int>((end-start)*16000),wave->num_samples-offset);
        double energy=0;for(int i=0;i<size;++i)energy+=wave->samples[offset+i]*wave->samples[offset+i];
        if(size<=0||energy/size<1e-7) {output.push_back(nullptr);continue;}
        const std::unique_ptr<const SherpaOnnxOnlineStream,decltype(&SherpaOnnxDestroyOnlineStream)> stream(SherpaOnnxSpeakerEmbeddingExtractorCreateStream(extractor.get()),SherpaOnnxDestroyOnlineStream);
        if(!stream)throw std::runtime_error("Cannot create feature stream");
        SherpaOnnxOnlineStreamAcceptWaveform(stream.get(),16000,wave->samples+offset,size);SherpaOnnxOnlineStreamInputFinished(stream.get());
        if(!SherpaOnnxSpeakerEmbeddingExtractorIsReady(extractor.get(),stream.get())) {output.push_back(nullptr);continue;}
        const std::unique_ptr<const float,decltype(&SherpaOnnxSpeakerEmbeddingExtractorDestroyEmbedding)> vector(SherpaOnnxSpeakerEmbeddingExtractorComputeEmbedding(extractor.get(),stream.get()),SherpaOnnxSpeakerEmbeddingExtractorDestroyEmbedding);
        if(!vector) {output.push_back(nullptr);continue;}
        json values=json::array();for(int i=0;i<dim;++i) {if(!std::isfinite(vector.get()[i]))throw std::runtime_error("Invalid inference output");values.push_back(vector.get()[i]);}output.push_back(values);
        if(!cancel.empty()) {
            const auto temporary=cancel.parent_path()/"reference-progress.tmp";
            {std::ofstream p(temporary);p<<json{{"phase","identifying"},{"completed",output.size()},{"total",ranges.size()},{"percent",output.size()*100/ranges.size()}};}
            fs::permissions(temporary,fs::perms::owner_read|fs::perms::owner_write);fs::rename(temporary,cancel.parent_path()/"progress.json");
        }
    }
    std::cout<<output.dump()<<'\n';return 0;
 } catch(const std::exception&) {std::cerr<<"Local reference inference unavailable\n";return 1;}
}
