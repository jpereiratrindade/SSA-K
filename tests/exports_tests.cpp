#include "ssak/core.hpp"
#include <iostream>
using namespace ssak;
void check(bool ok, const char *why) { if (!ok) throw std::runtime_error(why); }
int main() {
 try {
  json t={{"transcript_id","t"},{"integrity",{{"content_sha256","original"}}},
    {"asr",{{"text","Olá, pessoal! Palavra sem tempo."}}},
    {"segments",json::array({{{"segment_id","seg-1"},{"start_ms",0},{"end_ms",100}, {"text","Olá,"},{"speaker_id",nullptr}},
      {{"segment_id","seg-2"},{"start_ms",100},{"end_ms",200},{"text"," pessoal!"},{"speaker_id",nullptr}}})}};
  t["schema"]="ssak.transcript/1.0";t["created_at"]="2026-12-02";
  t["source"]={{"media_id","media-1"},{"sha256","source"},{"normalized_sha256","pcm"},{"filename","PRIVATE.wav"}};
  t["processing"]={{"kernel_version","0.1.0-dev"},{"engine","test"}};
  t["speaker_analysis"]={{"references",{{"embedding","PRIVATE"}}}};
  const auto immutable=t.dump();
  check(export_transcript(t,"txt")["content"]=="Olá, pessoal! Palavra sem tempo.","untimed words lost");
  t["segments"][0]["speaker_id"]="voice-1"; t["segments"][1]["speaker_id"]="voice-1";
  for(auto &s:t["segments"]) s["identity_suggestion"]={{"status","suggested"},{"label","Ana"}};
  t["segments"][0]["text"]=" Olá,";
  auto txt=export_transcript(t,"txt")["content"].get<std::string>();
  check(txt=="[Voz voice-1; Ana (sugestão não confirmada)] Olá, pessoal! Palavra sem tempo.","speaker turns or fidelity");
  check(export_transcript(t,"srt")["content"].get<std::string>().contains("não confirmada"),"suggestion missing from SRT");
  auto merged=t;
  merged["asr"]["text"]="Olá, muito pessoal! Palavra sem tempo.";
  merged["segments"]=json::array({merged["segments"][0]});
  merged["segments"][0]["text"]=" Olá, pessoal!";
  check(export_transcript(merged,"txt")["content"]=="[Voz voice-1; Ana (sugestão não confirmada)] Olá, muito pessoal! Palavra sem tempo.","untimed word inside merged turn lost voice labels");
  auto same=project_review_text(merged,merged["segments"]);
  check(same && *same==merged["asr"]["text"].get<std::string>(),"identity review lost untimed word inside turn");
  t["selected_review"]={{"version",2},{"integrity",{{"content_sha256","review"}}}};
  t["segments"][0]["text"]="Bom";t["segments"][1]["text"]=" dia.";
  for(auto &s:t["segments"]) s["identity_confirmation"]={{"status","confirmed"},{"label","Beatriz"}};
  auto unchanged=project_review_text(json::parse(immutable),json::parse(immutable)["segments"]);
  check(unchanged && *unchanged=="Olá, pessoal! Palavra sem tempo.","identity-only review changed recognized text");
  auto projected=project_review_text(json::parse(immutable), t["segments"]);
  check(projected && *projected=="Bom dia. Palavra sem tempo.","review lost untimed original words");
  t["selected_review"]["text_utf8"]=*projected;
  auto boundary=json::parse(immutable);
  boundary["asr"]["text"]="Olá, pessoalíssimo pessoal! Palavra sem tempo.";
  boundary["segments"][1]["text"]=" pessoal";
  auto replacement=t["segments"];replacement[1]["text"]="dia";
  auto bounded=project_review_text(boundary,replacement);
  check(bounded && *bounded=="Bom pessoalíssimo dia! Palavra sem tempo.","review matched inside a different word");
  auto e=export_transcript(t,"txt");
  check(e["selected_version"]==2 && e["digest"]["content_sha256"]=="review","resolved review provenance");
  check(e["content"]=="[Voz voice-1; Beatriz (confirmada)] Bom dia. Palavra sem tempo.","review exports original text or suggestion");
  check(export_transcript(t,"vtt")["content"].get<std::string>().contains("00:00:00.000 --> 00:00:00.100"),"VTT time anchors");
  t["selected_review"]["review_id"]="review-2";
  auto h=json::parse(export_transcript(t,"handoff")["content"].get<std::string>());
  check(h["selected_version"]==2 && h["original_digest"]["content_sha256"]=="original","handoff versions");
  check(!h["source"].contains("filename") && !h.contains("speaker_analysis") && !h["media_included"] && !h["biometric_references_included"],"handoff privacy");
  check(h["segments"][0]["start_ms"]==0 && h["segments"][0]["source_uri"].get<std::string>().contains("version=2#segment=seg-1"),"recoverable source anchor");
  auto bytes=h["text_utf8"].get<std::string>();
  for(auto &a:h["segments"]) {
    auto begin=a["utf8_byte_start"].get<size_t>(),end=a["utf8_byte_end"].get<size_t>();
    check(bytes.substr(begin,end-begin)==a["text"].get<std::string>(),"UTF8 byte anchor");
  }
  auto proof=h["provenance_sha256"].get<std::string>();h.erase("provenance_sha256");
  check(sha(canonical(h))==proof,"handoff canonical proof");
  auto original=json::parse(immutable); (void)export_transcript(original,"txt");
  check(original.dump()==immutable,"export mutated original");
  t.erase("selected_review");t["segments"][0]["text"]="Divergente";
  check(export_transcript(t,"txt")["content"]==t["asr"]["text"],"unaligned text lost");
  check(export_transcript(t,"srt")["content"].get<std::string>().contains(t["asr"]["text"].get<std::string>()),"unaligned subtitle text lost");
  check(!export_transcript(t,"txt")["warnings"].empty(),"unaligned attribution not signaled");
  std::cout<<"export fidelity, review, identity and timing pass\n";
 }catch(const std::exception &e){std::cerr<<e.what()<<'\n';return 1;}
}
