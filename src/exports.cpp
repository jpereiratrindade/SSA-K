#include "ssak/core.hpp"
#include <format>
#include <cctype>
#include <sstream>
namespace ssak {
namespace {
std::string trim(const std::string &s) {
  const auto a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
  return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}
std::optional<std::pair<size_t, size_t>> find_span(const std::string &text,
                                                const std::string &segment, size_t cursor) {
  auto word = [](unsigned char c) { return c >= 128 || std::isalnum(c) || c == '_'; };
  std::istringstream tokens(segment);
  std::string token;
  size_t begin = std::string::npos, end = cursor;
  while (tokens >> token) {
    auto pos = text.find(token, end);
    while (pos != std::string::npos &&
           ((word(token.front()) && pos && word(text[pos - 1])) ||
            (word(token.back()) && pos + token.size() < text.size() && word(text[pos + token.size()]))))
      pos = text.find(token, pos + 1);
    if (pos == std::string::npos) return std::nullopt;
    if (begin == std::string::npos) begin = pos;
    end = pos + token.size();
  }
  if (begin == std::string::npos) return std::nullopt;
  return std::pair{begin, end};
}
std::string label(const json &s) {
  std::string out;
  if (s.contains("speaker_id") && s["speaker_id"].is_string())
    out = "Voz " + s["speaker_id"].get<std::string>();
  if (s.contains("identity_confirmation")) {
    const auto &c = s["identity_confirmation"];
    out += (out.empty() ? "" : "; ") + c.value("label", "") +
           " (" + (c.value("status", "") == "confirmed" ? std::string("confirmada") : std::string("corrigida")) + ")";
  } else if (s.contains("identity_suggestion") &&
             s["identity_suggestion"].value("status", "") == "suggested") {
    out += (out.empty() ? "" : "; ") + s["identity_suggestion"].value("label", "") +
           " (sugestão não confirmada)";
  }
  return out.empty() ? "" : "[" + out + "] ";
}
std::string stamp(int64_t ms, bool vtt) {
  return std::format("{:02}:{:02}:{:02}{}{:03}", ms / 3600000,
                     (ms / 60000) % 60, (ms / 1000) % 60, vtt ? '.' : ',', ms % 1000);
}
void append(std::string &out, const std::string &text) {
  if (!out.empty() && !text.empty() && out.back() != ' ' && out.back() != '\n' &&
      text.front() != ' ' && text.front() != '\n' &&
      std::string_view(".,!?;:").find(text.front()) == std::string_view::npos)
    out += ' ';
  out += text;
}
}
std::optional<std::string> project_review_text(const json &original, const json &reviewed) {
  const auto text = original.value("asr", json::object()).value("text", "");
  if (text.empty() || original.at("segments").size() != reviewed.size())
    return std::nullopt;
  std::string out;
  size_t cursor = 0;
  for (size_t i = 0; i < reviewed.size(); ++i) {
    const auto &old = original["segments"][i];
    if (old.at("segment_id") != reviewed[i].at("segment_id")) return std::nullopt;
    auto before = old.at("text").get<std::string>();
    auto after = reviewed[i].at("text").get<std::string>();
    const auto span = find_span(text, before, cursor);
    if (!span) return std::nullopt;
    const auto [begin, end] = *span;
    // An unchanged timed segment retains words omitted from its word timestamps.
    out += text.substr(cursor, begin - cursor);
    out += trim(before) == trim(after) ? text.substr(begin, end - begin) : trim(after);
    cursor = end;
  }
  return out + text.substr(cursor);
}
json export_transcript(const json &view, const std::string &format) {
  std::string out;
  const auto &segments = view.at("segments");
  const bool reviewed = view.contains("selected_review");
  // Match against immutable ASR text so words without timing are never discarded.
  const bool projected = reviewed && view["selected_review"].contains("text_utf8");
  const auto original = projected ? view["selected_review"]["text_utf8"].get<std::string>()
                                 : view.value("asr", json::object()).value("text", "");
  const bool full_text_available = !reviewed || projected;
  size_t cursor = 0;
  bool aligned = full_text_available && !original.empty(), expanded = false;
  std::vector<std::string> texts;
  for (const auto &s : segments) {
    const auto text = s.at("text").get<std::string>();
    if (aligned) {
      const auto span = find_span(original, text, cursor);
      if (!span) aligned = false;
      else {
        const auto [begin, end] = *span;
        expanded |= original.substr(begin, end - begin) != trim(text);
        texts.push_back(original.substr(cursor, end - cursor));
        cursor = end;
      }
    }
  }
  if (aligned && !texts.empty()) texts.back() += original.substr(cursor);
  if (!aligned) {
    texts.clear();
    for (const auto &s : segments) texts.push_back(s.at("text"));
  }
  json warnings = json::array();
  if (aligned && expanded)
    warnings.push_back("UNTIMED_WORDS_INCLUDED_WITH_ADJACENT_SEGMENT_TIMING_AND_VOICE");
  if (reviewed && !projected)
    warnings.push_back("REVIEW_TEXT_ALIGNMENT_UNAVAILABLE_SEGMENTS_ONLY_ORIGINAL_TEXT_IN_JSON");
  if (format == "handoff") {
    auto txt = export_transcript(view, "txt");
    json source = json::object();
    for (const auto *k : {"media_id", "sha256", "normalized_sha256", "duration_ms", "audio_track", "audio_offset_ms"})
      if (view.at("source").contains(k)) source[k] = view["source"][k];
    json anchors = json::array();
    size_t byte_cursor = 0;
    const auto body = txt.at("content").get<std::string>();
    for (const auto &s : segments) {
      json a = json::object();
      for (const auto *k : {"segment_id", "start_ms", "end_ms", "text", "speaker_id"})
        if (s.contains(k)) a[k] = s[k];
      a["speaker_display"] = label(s);
      a["identity"] = {{"status", "unidentified"}};
      if (s.contains("identity_confirmation")) {
        a["identity"] = json::object();
        for (const auto *k : {"status", "label", "author", "created_at"})
          if (s["identity_confirmation"].contains(k)) a["identity"][k] = s["identity_confirmation"][k];
      } else if (s.contains("identity_suggestion")) {
        for (const auto *k : {"status", "label"})
          if (s["identity_suggestion"].contains(k)) a["identity"][k] = s["identity_suggestion"][k];
      }
      auto text = s.at("text").get<std::string>();
      const auto pos = body.find(text, byte_cursor);
      a["utf8_byte_start"] = pos == std::string::npos ? json(nullptr) : json(pos);
      a["utf8_byte_end"] = pos == std::string::npos ? json(nullptr) : json(pos + text.size());
      if (pos != std::string::npos) byte_cursor = pos + text.size();
      a["source_uri"] = "ssak://transcripts/" + view.at("transcript_id").get<std::string>() +
        "?version=" + std::to_string(reviewed ? view["selected_review"]["version"].get<int>() : 0) +
        "#segment=" + s.at("segment_id").get<std::string>();
      anchors.push_back(a);
    }
    json processing = json::object();
    for (const auto *k : {"kernel_version", "engine", "model", "model_revision", "device", "runtime", "precision", "threads", "language"})
      if (view.at("processing").contains(k)) processing[k] = view["processing"][k];
    if (view.value("asr", json::object()).contains("model_fingerprints"))
      processing["model_fingerprints"] = view["asr"]["model_fingerprints"];
    json handoff = {{"schema", "ssak.rrsw-provenance/1"},
      {"transcript_schema", view.at("schema")}, {"transcript_id", view.at("transcript_id")},
      {"created_at", view.at("created_at")},
      {"parent_transcript_id", view.value("parent_transcript_id", json(nullptr))},
      {"selected_version", txt["selected_version"]},
      {"original_digest", view.at("integrity")}, {"selected_digest", txt["digest"]},
      {"source", source}, {"processing", processing}, {"segments", anchors},
      {"text_utf8", body}, {"text_sha256", txt["content_sha256"]},
      {"warnings", txt["warnings"]}, {"media_included", false}, {"biometric_references_included", false}};
    if (reviewed) {
      handoff["selected_review"] = view["selected_review"];
      handoff["selected_review"].erase("text_utf8");
    }
    handoff["provenance_sha256"] = sha(canonical(handoff));
    out = handoff.dump();
  } else if (format == "json") out = view.dump();
  else if (format == "txt") {
    bool labeled = false;
    for (const auto &s : segments) labeled |= !label(s).empty();
    if (full_text_available && !original.empty() && (!labeled || !aligned)) {
      out = original;
      if (labeled && !aligned) warnings.push_back("SPEAKER_TEXT_ALIGNMENT_UNAVAILABLE_USE_JSON");
    } else {
      std::string previous;
      for (size_t i = 0; i < segments.size(); ++i) {
        auto current = label(segments[i]);
        if (current != previous || i == 0) {
          if (!out.empty()) out += '\n';
          out += current;
        }
        // Aligned text already includes exact spaces/punctuation.
        if (aligned) out += texts[i]; else append(out, texts[i]);
        previous = current;
      }
    }
  } else if (format == "srt" || format == "vtt") {
    if (format == "vtt") out = "WEBVTT\n\n";
    if (full_text_available && !original.empty() && !aligned && !segments.empty()) {
      int64_t begin = segments[0].at("start_ms"), end = segments[0].at("end_ms");
      for (const auto &s : segments) {
        begin = std::min(begin, s.at("start_ms").get<int64_t>());
        end = std::max(end, s.at("end_ms").get<int64_t>());
      }
      out += "1\n" + stamp(begin, format == "vtt") + " --> " + stamp(end, format == "vtt") + "\n" + original + "\n\n";
      warnings.push_back("TEXT_ALIGNMENT_UNAVAILABLE_SINGLE_CUE_WITHOUT_SPEAKER_ATTRIBUTION");
    } else for (size_t i = 0; i < segments.size(); ++i) {
      auto &s = segments[i];
      out += std::to_string(i + 1) + "\n" + stamp(s.at("start_ms"), format == "vtt") +
             " --> " + stamp(s.at("end_ms"), format == "vtt") + "\n" + label(s) + texts[i] + "\n\n";
    }
    if (segments.empty() && !original.empty())
      warnings.push_back("NO_TEMPORAL_ANCHORS_USE_TXT_OR_JSON");
  } else fail("FORMAT", 400, "Expected json, txt, srt, vtt or handoff");
  return {{"transcript_id", view.at("transcript_id")}, {"format", format},
          {"selected_version", reviewed ? view["selected_review"]["version"] : json(0)},
          {"digest", reviewed ? view["selected_review"]["integrity"] : view.at("integrity")},
          {"content", out}, {"content_sha256", sha(out)}, {"warnings", warnings}};
}
}
