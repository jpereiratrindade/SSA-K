#include <nemo_speech/diar.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <set>
#include <stdexcept>
#include <vector>
#include <unistd.h>
namespace fs=std::filesystem;
using nlohmann::json;
namespace {
std::uint32_t little(const unsigned char* p) {return p[0]|(std::uint32_t(p[1])<<8)|(std::uint32_t(p[2])<<16)|(std::uint32_t(p[3])<<24);}
std::vector<float> waveform(const fs::path& file) {
    std::ifstream input(file,std::ios::binary);unsigned char header[12]{};input.read(reinterpret_cast<char*>(header),12);
    if(!input||std::string(reinterpret_cast<char*>(header),4)!="RIFF"||std::string(reinterpret_cast<char*>(header+8),4)!="WAVE")throw std::runtime_error("Expected WAV");
    bool format=false;
    while(input) {
        unsigned char chunk[8]{};input.read(reinterpret_cast<char*>(chunk),8);if(!input)break;
        const auto size=little(chunk+4);const std::string type(reinterpret_cast<char*>(chunk),4);
        if(size>16000*3600*2)throw std::runtime_error("Invalid WAV size");
        if(type=="fmt ") {
            if(size<16||size>1024)throw std::runtime_error("Invalid WAV format");
            std::vector<unsigned char> fmt(size);input.read(reinterpret_cast<char*>(fmt.data()),size);
            format=fmt[0]==1&&fmt[1]==0&&fmt[2]==1&&fmt[3]==0&&little(fmt.data()+4)==16000&&fmt[14]==16&&fmt[15]==0;
        } else if(type=="data") {
            if(!format||size<2||size%2)throw std::runtime_error("Expected mono PCM16 16kHz WAV");
            std::vector<unsigned char> pcm(size);input.read(reinterpret_cast<char*>(pcm.data()),size);if(!input)throw std::runtime_error("Truncated WAV");
            std::vector<float> audio(size/2);for(std::size_t i=0;i<audio.size();++i)audio[i]=static_cast<std::int16_t>(pcm[2*i]|(unsigned(pcm[2*i+1])<<8))/32768.f;
            return audio;
        } else input.seekg(size,std::ios::cur);
        if(size%2)input.seekg(1,std::ios::cur);
    }
    throw std::runtime_error("Missing WAV data");
}
void check(nemo_speech_asr_status code) {if(code!=NEMO_SPEECH_ASR_OK)throw std::runtime_error("Neural diarization unavailable");}
void progress(const fs::path& cancel,std::size_t done,std::size_t total) {
    if(cancel.empty())return;
    if(fs::exists(cancel))throw std::runtime_error("Cancelled");
    const auto temporary=cancel.parent_path()/"neural-progress.tmp";
    {std::ofstream file(temporary);file<<json{{"phase","diarizing"},{"completed",done},{"total",total},{"percent",done*100/total}};}
    fs::permissions(temporary,fs::perms::owner_read|fs::perms::owner_write);fs::rename(temporary,cancel.parent_path()/"progress.json");
}
}
int main(int argc,char** argv) {
    try {
        if(argc!=5)throw std::runtime_error("Expected WAV, model, expected count, cancellation path");
        const auto expected=std::stoul(argv[3]);if(expected>8)throw std::runtime_error("Model supports up to eight speakers");
        const fs::path cancel(argv[4]);const auto audio=waveform(argv[1]);progress(cancel,0,audio.size());
        nemo_speech_diar_model_config config{};config.size=sizeof(config);config.model_path=argv[2];config.gpu=-1;config.preset="v3-offline";config.left_context_frames=-1;
        nemo_speech_diar_model* raw_model=nullptr;check(nemo_speech_diar_create(&config,&raw_model));
        const std::unique_ptr<nemo_speech_diar_model,decltype(&nemo_speech_diar_destroy)> model(raw_model,nemo_speech_diar_destroy);
        if(nemo_speech_diar_num_speakers(model.get())!=8)throw std::runtime_error("Expected eight-speaker model");
        nemo_speech_diar_stream* raw_stream=nullptr;check(nemo_speech_diar_stream_open(model.get(),&raw_stream));
        const std::unique_ptr<nemo_speech_diar_stream,decltype(&nemo_speech_diar_stream_close)> stream(raw_stream,nemo_speech_diar_stream_close);
        const double cadence=nemo_speech_diar_seconds_per_frame(model.get());
        if(!std::isfinite(cadence)||cadence<=0)throw std::runtime_error("Invalid neural frame cadence");
        std::vector<float> probabilities;
        const std::size_t step=16000*30;
        for(std::size_t offset=0;offset<audio.size();offset+=step) {
            progress(cancel,offset,audio.size());
            check(nemo_speech_diar_stream_push_f32(stream.get(),audio.data()+offset,std::min(step,audio.size()-offset),16000));
            const auto begin=nemo_speech_diar_frame_probs_start(stream.get()),end=nemo_speech_diar_frame_count(stream.get());
            if(begin<0||end<begin||end>360000)throw std::runtime_error("Invalid neural frames");
            std::vector<float> retained(static_cast<std::size_t>(end-begin)*8);
            if(!retained.empty())check(nemo_speech_diar_frame_probs(stream.get(),retained.data(),retained.size()));
            const auto previous=probabilities.size()/8;
            if(static_cast<std::size_t>(begin)>previous)throw std::runtime_error("Neural frame gap");
            for(std::size_t f=previous;f<static_cast<std::size_t>(end);++f)for(unsigned s=0;s<8;++s)probabilities.push_back(retained[(f-static_cast<std::size_t>(begin))*8+s]);
        }
        check(nemo_speech_diar_stream_finish(stream.get()));
        const auto begin=nemo_speech_diar_frame_probs_start(stream.get()),end=nemo_speech_diar_frame_count(stream.get());
        if(begin<0||end<begin||end>360000)throw std::runtime_error("Invalid final neural frames");
        std::vector<float> retained(static_cast<std::size_t>(end-begin)*8);
        if(!retained.empty())check(nemo_speech_diar_frame_probs(stream.get(),retained.data(),retained.size()));
        if(static_cast<std::size_t>(begin)>probabilities.size()/8)throw std::runtime_error("Final neural frame gap");
        for(std::size_t f=probabilities.size()/8;f<static_cast<std::size_t>(end);++f)for(unsigned s=0;s<8;++s)probabilities.push_back(retained[(f-static_cast<std::size_t>(begin))*8+s]);
        std::size_t count=0;check(nemo_speech_diar_segments(stream.get(),nullptr,nullptr,0,&count));
        if(count>20000)throw std::runtime_error("Too many neural turns");
        std::vector<nemo_speech_diar_segment> turns(count);check(nemo_speech_diar_segments(stream.get(),nullptr,turns.data(),turns.size(),&count));
        json output={{"method","nemotron3_native_v1"},{"runtime_version","nemo-speech-0.3.0"},{"confidence_measure","speaker_activity_posterior"},{"count_source","estimated"},{"expected_speakers",expected},{"speaker_capacity",8},{"turns",json::array()}};
        std::set<int> speakers;
        for(const auto& t:turns) {
            if(t.speaker<1||t.speaker>8||!std::isfinite(t.start_time)||!std::isfinite(t.end_time)||t.start_time<0||t.end_time<=t.start_time)throw std::runtime_error("Invalid neural turn");
            const auto first=static_cast<std::size_t>(t.start_time/cadence),last=std::min(probabilities.size()/8,static_cast<std::size_t>(t.end_time/cadence));
            double own=0,competing=0;
            for(std::size_t f=first;f<last;++f) {own+=probabilities[f*8+static_cast<unsigned>(t.speaker-1)];double other=0;for(unsigned s=0;s<8;++s)if(s!=static_cast<unsigned>(t.speaker-1))other=std::max(other,double(probabilities[f*8+s]));competing+=other;}
            const auto frames=last>first?last-first:1;own/=frames;competing/=frames;
            speakers.insert(t.speaker);
            output["turns"].push_back({{"start_seconds",t.start_time},{"end_seconds",std::min(t.end_time,audio.size()/16000.)},{"speaker",t.speaker},{"confidence",own},{"activity_margin",own-competing},{"review_recommended",own<.65||own-competing<.15}});
        }
        output["observed_speakers"]=speakers.size();output["count_matches_expected"]=expected?json(speakers.size()==expected):json(nullptr);
        progress(cancel,audio.size(),audio.size());std::cout<<output.dump()<<'\n';return 0;
    } catch(const std::exception&) {std::cerr<<"Native neural diarization unavailable\n";return 1;}
}
