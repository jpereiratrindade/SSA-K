#include "ssak/core.hpp"
#include "sister_audio/voice_speakers.hpp"
#include <cmath>
#include <fcntl.h>
#include <format>
#include <fstream>
#include <regex>
#include <set>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
namespace ssak {
namespace {
struct Stmt {
  sqlite3_stmt *p = nullptr;
  Stmt(sqlite3 *d, const char *s) {
    if (sqlite3_prepare_v2(d, s, -1, &p, nullptr) != SQLITE_OK)
      fail("DATABASE", 500, "Database statement failed");
  }
  ~Stmt() { sqlite3_finalize(p); }
  void bind(int i, const std::string &s) {
    sqlite3_bind_text(p, i, s.c_str(), s.size(), SQLITE_TRANSIENT);
  }
};
std::string col(sqlite3_stmt *p, int i) {
  auto *x = sqlite3_column_text(p, i);
  return x ? reinterpret_cast<const char *>(x) : "";
}
std::string checked(std::expected<std::string, Error> r) {
  if (!r)
    throw r.error();
  return *r;
}
void keys(const json &a, std::initializer_list<std::string_view> allowed) {
  if (!a.is_object())
    fail("VALIDATION", 400, "Object required");
  for (auto it = a.begin(); it != a.end(); ++it)
    if (std::find(allowed.begin(), allowed.end(), it.key()) == allowed.end())
      fail("VALIDATION", 400, "Unknown field: " + it.key());
}
json seal(json j) {
  auto bytes = canonical(j);
  j["integrity"] = {{"algorithm", "sha256"},
                    {"profile", "ssak-json-v1"},
                    {"content_sha256", sha(bytes)}};
  return j;
}
} // namespace
void Core::sql(const std::string &s) {
  if (sqlite3_exec(db, s.c_str(), nullptr, nullptr, nullptr) != SQLITE_OK)
    fail("DATABASE", 500, "Database operation failed");
}
Core::Core(Config c) : cfg(std::move(c)) {
  try {
    if (!std::regex_match(cfg.device, std::regex("cpu|cuda(:[0-9]{1,2})?")) ||
        cfg.threads < 1 || cfg.threads > 256 ||
        (cfg.precision != "auto" && cfg.precision != "int8" && cfg.precision != "float32" &&
         cfg.precision != "float16" && cfg.precision != "bfloat16"))
      fail("CONFIG", 400, "Invalid device, precision or threads");
    if (cfg.max_media_bytes < 1 || cfg.max_media_bytes > 50 * 1024 * 1024 ||
        cfg.max_owner_bytes < 1 || cfg.max_jobs_hour < 1)
      fail("CONFIG", 400, "Invalid resource limits");
    umask(0077);
    fs::create_directories(cfg.data / "objects");
    fs::create_directories(cfg.data / "work");
    fs::permissions(cfg.data, fs::perms::owner_all);
    lockfd = open((cfg.data / "writer.lock").c_str(),
                  O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (lockfd < 0 || flock(lockfd, LOCK_EX | LOCK_NB))
      fail("WRITER_ACTIVE", 409, "Another daemon owns this archive");
    if (sqlite3_open((cfg.data / "ssak.sqlite").c_str(), &db) != SQLITE_OK)
      fail("DATABASE", 500, "Cannot open database");
    sqlite3_busy_timeout(db, 5000);
    sql("PRAGMA foreign_keys=ON; PRAGMA journal_mode=WAL; PRAGMA "
        "synchronous=FULL;");
    int version = 0;
    {
      Stmt v(db, "PRAGMA user_version");
      if (sqlite3_step(v.p) == SQLITE_ROW)
        version = sqlite3_column_int(v.p, 0);
    }
    if (version > 2)
      fail("SCHEMA_TOO_NEW", 500, "Database schema is newer than this kernel");
    if (version == 0)
      sql("BEGIN IMMEDIATE; CREATE TABLE records(kind TEXT NOT NULL,id TEXT "
          "NOT "
          "NULL,owner TEXT NOT NULL,payload TEXT NOT NULL,PRIMARY "
          "KEY(kind,id));CREATE INDEX lookup ON records(kind,owner,id);CREATE "
          "TABLE idempotency(owner TEXT NOT NULL,key TEXT NOT NULL,payload "
          "TEXT "
          "NOT NULL,job TEXT NOT NULL,PRIMARY KEY(owner,key));PRAGMA "
          "user_version=1;COMMIT;");
    if (version < 2) {
      sql("BEGIN IMMEDIATE; CREATE TABLE dependencies(child_kind TEXT NOT "
          "NULL,child_id TEXT NOT NULL,parent_kind TEXT NOT NULL,parent_id "
          "TEXT "
          "NOT NULL,PRIMARY "
          "KEY(child_kind,child_id,parent_kind,parent_id),FOREIGN "
          "KEY(child_kind,child_id) REFERENCES records(kind,id) ON DELETE "
          "CASCADE,FOREIGN KEY(parent_kind,parent_id) REFERENCES "
          "records(kind,id) ON DELETE RESTRICT);");
      try {
        for (auto kind : {"transcript", "reference", "review", "review_head"})
          for (auto &v : list(kind, "*", 0, 100000)) {
            Stmt who(db,
                     "SELECT owner,id FROM records WHERE kind=? AND payload=?");
            who.bind(1, kind);
            who.bind(2, v.dump());
            if (sqlite3_step(who.p) == SQLITE_ROW) {
              auto owner = col(who.p, 0), key = col(who.p, 1);
              put(kind, key, owner, v);
            }
          }
        sql("PRAGMA user_version=2;COMMIT;");
      } catch (...) {
        sql("ROLLBACK");
        throw;
      }
    }
    for (auto j : list("job", "*", 0, 100000)) {
      if (j["state"] == "running" || j["state"] == "cancelling") {
        j["state"] = "failed";
        j["error"] = {{"code", "INTERRUPTED"},
                      {"message", "Daemon interrupted before commit"}};
        put("job", j["job_id"], j["owner"], j);
      }
    }
    for (auto &p : fs::directory_iterator(cfg.data / "work"))
      fs::remove_all(p.path());
    std::set<std::string> referenced;
    for (auto &m : list("media", "*", 0, 100000))
      referenced.insert(m["media_id"]);
    for (auto &t : list("transcript", "*", 0, 100000)) {
      auto tid = t["transcript_id"].get<std::string>();
      referenced.insert(tid + ".json");
      referenced.insert(tid + ".wav");
    }
    for (auto &p : fs::directory_iterator(cfg.data / "objects"))
      if (!referenced.contains(p.path().filename().string())) {
        fs::create_directories(cfg.data / "quarantine");
        fs::rename(p.path(), cfg.data / "quarantine" / p.path().filename());
      }
    worker_ready = bool(process(
        {cfg.python, cfg.worker.string(), "--check-model", cfg.model.string(),
         "--device", cfg.device, "--precision", cfg.precision,
         "--threads", std::to_string(cfg.threads)},
        {}, 30));
    runner = std::jthread([this](std::stop_token st) { work(st); });
  } catch (...) {
    if (db)
      sqlite3_close(db);
    if (lockfd >= 0)
      close(lockfd);
    throw;
  }
}
Core::~Core() {
  stopping = true;
  runner.request_stop();
  runner.join();
  if (db)
    sqlite3_close(db);
  if (lockfd >= 0)
    close(lockfd);
}
json Core::get(const std::string &kind, const std::string &key,
               const std::string &owner) {
  Stmt s(db, "SELECT owner,payload FROM records WHERE kind=? AND id=?");
  s.bind(1, kind);
  s.bind(2, key);
  if (sqlite3_step(s.p) != SQLITE_ROW || (owner != "*" && col(s.p, 0) != owner))
    fail("NOT_FOUND", 404, "Resource not found");
  return json::parse(col(s.p, 1));
}
void Core::put(const std::string &kind, const std::string &key,
               const std::string &owner, const json &v) {
  Stmt s(db, "INSERT INTO records VALUES(?,?,?,?) ON CONFLICT(kind,id) DO "
             "UPDATE SET payload=excluded.payload");
  s.bind(1, kind);
  s.bind(2, key);
  s.bind(3, owner);
  s.bind(4, v.dump());
  if (sqlite3_step(s.p) != SQLITE_DONE)
    fail("DATABASE", 500, "Cannot commit record");
  auto edge = [&](std::string parent_kind, std::string parent_id) {
    Stmt e(db, "INSERT OR IGNORE INTO dependencies VALUES(?,?,?,?)");
    e.bind(1, kind);
    e.bind(2, key);
    e.bind(3, parent_kind);
    e.bind(4, parent_id);
    if (sqlite3_step(e.p) != SQLITE_DONE)
      fail("DEPENDENCY_CONFLICT", 409,
           "Missing or conflicting parent resource");
  };
  if (kind == "transcript") {
    edge("media", v.at("source").at("media_id"));
    if (v.contains("speaker_analysis") && v["speaker_analysis"].is_object() &&
        v["speaker_analysis"].contains("confirmed_references"))
      for (auto &r : v["speaker_analysis"]["confirmed_references"])
        if (r.contains("reference_id"))
          edge("reference", r["reference_id"]);
    if (v.contains("parent_transcript_id") &&
        !v["parent_transcript_id"].is_null())
      edge("transcript", v["parent_transcript_id"]);
  }
  if (kind == "reference")
    edge("media", v.at("media_id"));
  if (kind == "review" || kind == "review_head" || kind == "transcript_metadata")
    edge("transcript", v.at("transcript_id"));
}
json Core::list(const std::string &kind, const std::string &owner, int offset,
                int limit) {
  Stmt s(db, "SELECT payload FROM records WHERE kind=? AND (?='*' OR owner=?) "
             "ORDER BY rowid LIMIT ? OFFSET ?");
  s.bind(1, kind);
  s.bind(2, owner);
  s.bind(3, owner);
  sqlite3_bind_int(s.p, 4, limit);
  sqlite3_bind_int(s.p, 5, offset);
  json a = json::array();
  while (sqlite3_step(s.p) == SQLITE_ROW)
    a.push_back(json::parse(col(s.p, 0)));
  return a;
}
void Core::validate(const json &t) {
  std::function<void(const json &)> finite = [&](const json &v) {
    if (v.is_number_float() && !std::isfinite(v.get<double>()))
      fail("INVALID_TRANSCRIPT", 422, "Nonfinite number");
    if (v.is_structured())
      for (auto &x : v)
        finite(x);
  };
  finite(t);
  if (!t["segments"].is_array())
    fail("INVALID_TRANSCRIPT", 422, "Segments required");
  std::set<std::string> ids;
  auto duration = t["source"]["duration_ms"].get<int64_t>();
  for (auto &s : t["segments"]) {
    if (!s.at("start_ms").is_number_integer() ||
        !s.at("end_ms").is_number_integer() || !s.at("text").is_string() ||
        s.at("text").get<std::string>().size() > 65536)
      fail("INVALID_TRANSCRIPT", 422, "Segment text or timestamps invalid");
    auto a = s.at("start_ms").get<int64_t>(), b = s.at("end_ms").get<int64_t>();
    if (a < 0 || b <= a || b > duration ||
        s.at("text").get<std::string>().find_first_not_of(" \n\t") ==
            std::string::npos ||
        !ids.insert(s.at("segment_id")).second)
      fail("INVALID_TRANSCRIPT", 422, "Invalid segment");
  }
}
json Core::ingest(const std::string &o, std::string_view bytes,
                  std::string filename) {
  return upload(o, filename, [&](const Sink &sink) { sink(bytes); });
}
json Core::upload(const std::string &o, const std::string &filename,
                  const Reader &reader) {
  if (o.empty() || o == "*")
    fail("UNAUTHORIZED", 401, "Authenticated owner required");
  if (fs::space(cfg.data).available <
      uint64_t(3 * cfg.max_media_bytes + 64 * 1024 * 1024))
    fail("QUOTA", 429, "Insufficient free space");
  const auto mid = id();
  const auto p = cfg.data / "objects" / mid;
  int fd = open(p.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC | O_NOFOLLOW,
                0600);
  if (fd < 0)
    fail("STORAGE", 500, "Cannot stage media");
  size_t size = 0;
  try {
    reader([&](std::string_view chunk) {
      size += chunk.size();
      if (size > uint64_t(cfg.max_media_bytes))
        fail("MEDIA_TOO_LARGE", 413, "Maximum media size is 50 MiB");
      size_t at = 0;
      while (at < chunk.size()) {
        auto n = ::write(fd, chunk.data() + at, chunk.size() - at);
        if (n <= 0)
          fail("STORAGE", 500, "Cannot persist upload");
        at += n;
      }
    });
    if (size == 0)
      fail("EMPTY_MEDIA", 400, "Empty media");
    if (fsync(fd))
      fail("STORAGE", 500, "Cannot sync media");
    close(fd);
    fd = -1;
    int dir = open(p.parent_path().c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dir < 0)
      fail("STORAGE", 500, "Cannot sync object directory");
    int sync_error = fsync(dir);
    close(dir);
    if (sync_error)
      fail("STORAGE", 500, "Cannot sync object directory");
  } catch (...) {
    if (fd >= 0)
      close(fd);
    fs::remove(p);
    throw;
  }
  try {
    auto raw =
        process({"ffprobe", "-v", "error", "-protocol_whitelist", "file,pipe",
                 "-format_whitelist", "wav,mp3,ogg,flac,mov,matroska,webm,avi",
                 "-show_streams", "-show_format", "-of", "json", p.string()},
                {}, 30);
    if (!raw)
      fail("INVALID_MEDIA", 415, "Unrecognized media content");
    auto probe = json::parse(*raw);
    json streams = json::array();
    for (auto &s : probe["streams"])
      if (s.value("codec_type", "") == "audio")
        streams.push_back(s);
    if (streams.empty())
      fail("NO_AUDIO", 422, "Media contains no audio track");
    double duration = std::stod(probe["format"].value("duration", "0"));
    if (!std::isfinite(duration) || duration <= 0 || duration > 3600)
      fail("DURATION_LIMIT", 422, "Media duration must be within one hour");
    auto mime = probe["format"].value("format_name", "");
    if (mime.find("wav") == std::string::npos &&
        mime.find("mp3") == std::string::npos &&
        mime.find("ogg") == std::string::npos &&
        mime.find("flac") == std::string::npos &&
        mime.find("mov") == std::string::npos &&
        mime.find("matroska") == std::string::npos &&
        mime.find("avi") == std::string::npos)
      fail("UNSUPPORTED_MEDIA", 415, "Container is not allowed");
    if (filename.size() > 255)
      fail("VALIDATION", 400, "Display filename exceeds 255 bytes");
    json m = {{"media_id", mid},
              {"filename", fs::path(filename).filename().string()},
              {"sha256", file_sha(p)},
              {"size_bytes", size},
              {"duration_ms", llround(duration * 1000)},
              {"audio_streams", streams},
              {"created_at", now()}};
    std::lock_guard l(mu);
    Stmt quota(db,
               "SELECT coalesce(sum(CAST(json_extract(payload,'$.size_bytes') "
               "AS INTEGER)),0) FROM records WHERE kind='media' AND owner=?");
    quota.bind(1, o);
    sqlite3_step(quota.p);
    if (sqlite3_column_int64(quota.p, 0) + int64_t(size) > cfg.max_owner_bytes)
      fail("OWNER_QUOTA", 429, "Owner media storage quota exceeded");
    put("media", mid, o, m);
    return m;
  } catch (...) {
    fs::remove(p);
    throw;
  }
}
json Core::submit(const std::string &o, json a) {
  keys(a,
       {"media_id", "language", "diarization", "identification",
        "expected_speakers", "audio_track", "idempotency_key", "reference_ids",
        "parent_transcript_id", "retry_of", "diarization_engine"});
  auto m = get("media", a.at("media_id"), o);
  auto language = a.value("language", "auto");
  if (!std::regex_match(language,
                        std::regex("auto|[a-zA-Z]{2,3}(-[a-zA-Z0-9]{2,8})*")))
    fail("LANGUAGE", 400, "Invalid language tag");
  int expected = a.value("expected_speakers", 0),
      track = a.value("audio_track", 0);
  if (expected < 0 || expected > 12 || track < 0 ||
      track >= int(m["audio_streams"].size()))
    fail("VALIDATION", 400, "Invalid speaker count or audio track");
  bool diar = a.value("diarization", false),
       identify = a.value("identification", false);
  if (identify && !diar)
    fail("VALIDATION", 400, "Identification requires diarization");
  if (identify) {
    if (!a.contains("reference_ids") || a["reference_ids"].empty() ||
        a["reference_ids"].size() > 12)
      fail("REFERENCE_REQUIRED", 400, "Authorized references required");
    for (auto &r : a["reference_ids"])
      get("reference", r, o);
  }
  auto key = a.value("idempotency_key", "");
  if (key.size() > 128)
    fail("VALIDATION", 400, "Idempotency key too long");
  a.erase("idempotency_key");
  std::string payload = a.dump();
  if (!key.empty()) {
    Stmt s(db, "SELECT payload,job FROM idempotency WHERE owner=? AND key=?");
    s.bind(1, o);
    s.bind(2, key);
    if (sqlite3_step(s.p) == SQLITE_ROW) {
      if (col(s.p, 0) != payload)
        fail("IDEMPOTENCY_CONFLICT", 409, "Key used with a different payload");
      return get("job", col(s.p, 1), o);
    }
  }
  if (!fs::exists(cfg.model / "model.bin") &&
      !fs::exists(cfg.model / "config.json"))
    fail("MODEL_UNAVAILABLE", 503, "Configured local ASR model unavailable");
  auto diar_engine = a.value("diarization_engine", "sherpa");
  if (diar_engine != "sherpa" && diar_engine != "nemotron")
    fail("VALIDATION", 400, "Unknown diarization engine");
  if (diar && diar_engine == "nemotron" &&
      (expected > 8 || !fs::exists(cfg.helpers / "ssak_neural_diarization") ||
       !fs::exists(cfg.neural_model)))
    fail(
        "DIARIZATION_UNAVAILABLE", 503,
        "Nemotron CPU runtime/model unavailable or speaker hint exceeds eight");
  if (diar && diar_engine == "sherpa" &&
      (!fs::exists(cfg.helpers / "ssak_diarization") ||
       !fs::exists(cfg.diar_models / "identity-campplus.onnx")))
    fail("DIARIZATION_UNAVAILABLE", 503,
         "Sherpa CPU runtime/model unavailable");
  Stmt rate(db, "SELECT count(*) FROM records WHERE kind='job' AND owner=? AND "
                "json_extract(payload,'$.created_at')>=strftime('%Y-%m-%dT%H:%"
                "M:%SZ','now','-1 hour')");
  rate.bind(1, o);
  sqlite3_step(rate.p);
  if (sqlite3_column_int(rate.p, 0) >= cfg.max_jobs_hour)
    fail("PROCESSING_WINDOW", 429, "Hourly processing limit exceeded");
  auto pending = list("job", o, 0, 100000);
  int count = 0;
  for (auto &j : pending)
    if (j["state"] == "queued" || j["state"] == "running")
      count++;
  if (count >= 64)
    fail("QUEUE_LIMIT", 429, "Queue limit reached");
  auto jid = id();
  json j = {{"job_id", jid},
            {"owner", o},
            {"state", "queued"},
            {"progress",
             {{"phase", "queued"}, {"completed", nullptr}, {"total", nullptr}}},
            {"request", a},
            {"created_at", now()},
            {"transcript_id", nullptr}};
  sql("BEGIN IMMEDIATE");
  try {
    put("job", jid, o, j);
    if (!key.empty()) {
      Stmt s(db, "INSERT INTO idempotency VALUES(?,?,?,?)");
      s.bind(1, o);
      s.bind(2, key);
      s.bind(3, payload);
      s.bind(4, jid);
      if (sqlite3_step(s.p) != SQLITE_DONE)
        fail("DATABASE", 500, "Idempotency commit failed");
    }
    sql("COMMIT");
  } catch (...) {
    sql("ROLLBACK");
    throw;
  }
  return j;
}
bool Core::cancelled(const std::string &jid) {
  std::lock_guard l(mu);
  auto j = get("job", jid, "*");
  return stopping.load() || j["state"] == "cancelling" ||
         j["state"] == "cancelled";
}
void Core::phase(const std::string &jid, const std::string &p) {
  std::lock_guard l(mu);
  auto j = get("job", jid, "*");
  j["progress"] = {{"phase", p}, {"completed", nullptr}, {"total", nullptr}};
  put("job", jid, j["owner"], j);
}
void Core::work(std::stop_token st) {
  while (!st.stop_requested()) {
    json job;
    {
      std::lock_guard l(mu);
      for (auto &j : list("job", "*", 0, 100000))
        if (j["state"] == "queued") {
          j["state"] = "running";
          j["started_at"] = now();
          put("job", j["job_id"], j["owner"], j);
          job = j;
          break;
        }
    }
    if (job.is_null()) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      continue;
    }
    auto jid = job["job_id"].get<std::string>();
    try {
      execute(job, job["owner"]);
    } catch (const std::exception &e) {
      std::lock_guard l(mu);
      auto j = get("job", jid, "*");
      j["state"] = cancelled(jid) ? "cancelled" : "failed";
      auto *d = dynamic_cast<const Error *>(&e);
      j["error"] = {{"code", d ? d->code : "PROCESS_FAILED"},
                    {"message", d ? d->what() : "Processing failed"}};
      j["finished_at"] = now();
      put("job", jid, j["owner"], j);
    }
    std::error_code ec;
    fs::remove_all(cfg.data / "work" / jid, ec);
  }
}
void Core::execute(json job, const std::string &o) {
  auto jid = job["job_id"].get<std::string>();
  auto a = job["request"];
  json m;
  {
    std::lock_guard l(mu);
    m = get("media", a["media_id"], o);
  }
  auto dir = cfg.data / "work" / jid;
  fs::create_directory(dir);
  auto wav = dir / "audio.wav";
  auto cancel = [&] { return cancelled(jid); };
  auto started = std::chrono::steady_clock::now();
  auto remaining = [&]() {
    auto seconds =
        cfg.deadline - std::chrono::duration_cast<std::chrono::seconds>(
                           std::chrono::steady_clock::now() - started)
                           .count();
    if (seconds <= 0)
      fail("DEADLINE", 422, "Job deadline exceeded");
    return int(seconds);
  };
  auto run = [&](std::vector<std::string> argv) {
    return checked(process(argv, cancel, remaining()));
  };
  int track = a.value("audio_track", 0);
  auto stream = m["audio_streams"][track];
  double offset = std::stod(stream.value("start_time", "0"));
  if (offset < 0)
    offset = 0;
  phase(jid, "normalizing");
  run({"ffmpeg",
       "-nostdin",
       "-v",
       "error",
       "-y",
       "-protocol_whitelist",
       "file,pipe",
       "-format_whitelist",
       "wav,mp3,ogg,flac,mov,matroska,webm,avi",
       "-i",
       (cfg.data / "objects" / m["media_id"].get<std::string>()).string(),
       "-map",
       "0:a:" + std::to_string(track),
       "-vn",
       "-ac",
       "1",
       "-ar",
       "16000",
       "-c:a",
       "pcm_s16le",
       wav.string()});
  phase(jid, "transcribing");
  json asr;
  bool reused = false;
  if (a.contains("parent_transcript_id")) {
    std::lock_guard l(mu);
    auto parent = get("transcript", a["parent_transcript_id"], o);
    asr = parent["asr"];
    reused = true;
  } else {
    auto req = json{{"schema", "ssak.inference/1"},
                    {"audio_path", wav.string()},
                    {"model", cfg.model.string()},
                    {"language", a.value("language", "auto")},
                    {"device", cfg.device}, {"precision", cfg.precision},
                    {"threads", cfg.threads}};
    asr = json::parse(
        checked(process({cfg.python, cfg.worker.string(), "--stdio"}, cancel,
                        remaining(), req.dump())));
  }
  json analysis;
  json segments = json::array();
  if (a.value("diarization", false)) {
    phase(jid, "diarizing");
    bool neural = a.value("diarization_engine", "sherpa") == "nemotron";
    auto native = json::parse(
        run({(cfg.helpers /
              (neural ? "ssak_neural_diarization" : "ssak_diarization"))
                 .string(),
             wav.string(),
             neural ? cfg.neural_model.string() : cfg.diar_models.string(),
             std::to_string(a.value("expected_speakers", 0)), ""}));
    analysis = sister_audio::align_speaker_turns(asr, native);
    if (a.value("identification", false)) {
      phase(jid, "identifying");
      json refs = json::array(), features = json::array();
      for (auto &rid : a["reference_ids"]) {
        json ref, rm;
        {
          std::lock_guard l(mu);
          ref = get("reference", rid, o);
          rm = get("media", ref["media_id"], o);
        }
        auto rwav = dir / (rid.get<std::string>() + ".wav");
        run({"ffmpeg", "-nostdin", "-v", "error", "-y", "-protocol_whitelist",
             "file,pipe", "-format_whitelist",
             "wav,mp3,ogg,flac,mov,matroska,webm,avi", "-i",
             (cfg.data / "objects" / rm["media_id"].get<std::string>())
                 .string(),
             "-vn", "-ac", "1", "-ar", "16000", rwav.string()});
        auto range = json{
            {"ranges",
             json::array(
                 {{{"start_seconds", ref["start_ms"].get<double>() / 1000},
                   {"end_seconds", ref["end_ms"].get<double>() / 1000}}})}};
        atomic_write(dir / "ranges.json", range.dump());
        auto f = json::parse(run(
            {(cfg.helpers / "ssak_reference_features").string(), rwav.string(),
             (cfg.diar_models / "identity-campplus.onnx").string(),
             (dir / "ranges.json").string(), ""}));
        features.push_back(f[0]);
        refs.push_back({{"label", ref["label"]},
                        {"confirmed", true},
                        {"reference_id", ref["reference_id"]},
                        {"media_id", ref["media_id"]},
                        {"source_sha256", rm["sha256"]},
                        {"authorized_by", ref["authorized_by"]},
                        {"purpose", ref["purpose"]},
                        {"start_seconds", ref["start_ms"].get<double>() / 1000},
                        {"end_seconds", ref["end_ms"].get<double>() / 1000}});
      }
      auto report = json{{"audio_seconds", asr["audio_seconds"]},
                         {"speaker_analysis", analysis}};
      auto plan = sister_audio::reference_windows(report, refs);
      auto ranges = plan["ranges"];
      json local = json::array();
      for (size_t i = refs.size(); i < ranges.size(); i++)
        local.push_back(ranges[i]);
      atomic_write(dir / "ranges.json", json{{"ranges", local}}.dump());
      auto f = json::parse(
          run({(cfg.helpers / "ssak_reference_features").string(), wav.string(),
               (cfg.diar_models / "identity-campplus.onnx").string(),
               (dir / "ranges.json").string(), ""}));
      for (auto &x : f)
        features.push_back(x);
      report = sister_audio::identify_references(report, refs, plan, features);
      analysis = report["speaker_analysis"];
    }
    for (auto &s : analysis["segments"]) {
      if (s["start_seconds"].is_null() || s["end_seconds"].is_null())
        continue;
      json seg = {
          {"segment_id", std::format("seg-{:06}", segments.size() + 1)},
          {"start_ms",
           llround((s["start_seconds"].get<double>() + offset) * 1000)},
          {"end_ms", llround((s["end_seconds"].get<double>() + offset) * 1000)},
          {"text", s["text"]},
          {"speaker_id", s["diarization"]["cluster_id"]},
          {"diarization", s["diarization"]}};
      if (s.contains("reference_identity"))
        seg["identity_suggestion"] = s["reference_identity"];
      segments.push_back(seg);
    }
  } else {
    for (auto &s : asr["chunks"]) {
      auto ts = s["timestamp"];
      if (!ts[0].is_number() || !ts[1].is_number() ||
          ts[1].get<double>() <= ts[0].get<double>())
        continue;
      segments.push_back(
          {{"segment_id", std::format("seg-{:06}", segments.size() + 1)},
           {"start_ms", llround((ts[0].get<double>() + offset) * 1000)},
           {"end_ms", llround((ts[1].get<double>() + offset) * 1000)},
           {"text", s["text"]},
           {"speaker_id", nullptr}});
    }
  }
  auto tid = id();
  json source = m;
  source.erase("audio_streams");
  source["normalized_sha256"] = file_sha(wav);
  source["audio_track"] = track;
  source["audio_offset_ms"] = llround(offset * 1000);
  json t = {
      {"schema", "ssak.transcript/1.0"},
      {"transcript_id", tid},
      {"created_at", now()},
      {"source", source},
      {"processing",
       {{"kernel_version", "0.1.0-dev"},
        {"engine", asr["engine"]},
        {"model", asr["model"]},
        {"model_revision", asr["revision"]},
        {"device", asr.value("device", "cpu")},
        {"precision", asr.value("precision", "unknown")},
        {"threads", asr.value("threads", 4)},
        {"runtime", asr.value("runtime", "unknown")},
        {"language", asr["language"]},
        {"diarization", a.value("diarization", false)},
        {"asr_reused", reused}}},
      {"segments", segments},
      {"asr", asr},
      {"speaker_analysis", analysis},
      {"parent_transcript_id", a.value("parent_transcript_id", json(nullptr))},
      {"warnings", json::array()}};
  if (segments.empty())
    t["warnings"].push_back("NO_SPEECH_RECOGNIZED");
  std::set<std::string> text;
  for (auto &s : segments)
    if (!text.insert(s["text"]).second) {
      t["warnings"].push_back("REPEATED_TEXT_REVIEW_REQUIRED");
      break;
    }
  validate(t);
  t = seal(t);
  phase(jid, "committing");
  std::lock_guard l(mu);
  if (cancelled(jid))
    fail("CANCELLED", 422, "Cancelled before commit");
  atomic_write(cfg.data / "objects" / (tid + ".wav"), read(wav));
  atomic_write(cfg.data / "objects" / (tid + ".json"), t.dump());
  auto j = get("job", jid, o);
  j["state"] = "completed";
  j["transcript_id"] = tid;
  j["finished_at"] = now();
  j["progress"] = {{"phase", "completed"}, {"completed", 1}, {"total", 1}};
  sql("BEGIN IMMEDIATE");
  try {
    put("transcript", tid, o, t);
    put("job", jid, o, j);
    sql("COMMIT");
  } catch (...) {
    sql("ROLLBACK");
    throw;
  }
}
json Core::verify(const std::string &o, const json &t) {
  if (t["integrity"].value("profile", "") != "ssak-json-v1" ||
      t["integrity"].value("algorithm", "") != "sha256")
    return {{"transcript_id", t["transcript_id"]},
            {"status", "not_verifiable"},
            {"reason", "Unknown integrity profile or algorithm"}};
  json checks = json::object();
  auto payload = t;
  auto digest = t["integrity"]["content_sha256"];
  payload.erase("integrity");
  checks["transcript"] = sha(canonical(payload)) == digest.get<std::string>()
                             ? "intact"
                             : "divergent";
  for (auto type : {"source", "normalized", "artifact"}) {
    fs::path p;
    std::string expected;
    if (std::string(type) == "source") {
      auto m = get("media", t["source"]["media_id"], o);
      p = cfg.data / "objects" / m["media_id"].get<std::string>();
      expected = m["sha256"];
    } else if (std::string(type) == "normalized") {
      p = cfg.data / "objects" /
          (t["transcript_id"].get<std::string>() + ".wav");
      expected = t["source"]["normalized_sha256"];
    } else {
      p = cfg.data / "objects" /
          (t["transcript_id"].get<std::string>() + ".json");
      expected = sha(t.dump());
    }
    checks[type] = fs::exists(p)
                       ? (file_sha(p) == expected ? "intact" : "divergent")
                       : "unavailable";
  }
  std::map<int, std::string> review_digests;
  review_digests[0] = t["integrity"]["content_sha256"];
  auto reviews = list("review", o, 0, 100000).get<std::vector<json>>();
  std::ranges::sort(reviews, {},
                    [](const json &r) { return r.at("version").get<int>(); });
  checks["reviews"] = "intact";
  for (auto &r : reviews)
    if (r["transcript_id"] == t["transcript_id"]) {
      auto body = r;
      body.erase("integrity");
      int version = r["version"], base = r["base_version"];
      std::string expected = r["integrity"]["content_sha256"];
      if (sha(canonical(body)) != expected || base != version - 1 ||
          !review_digests.contains(base) ||
          r["base_digest"] != review_digests[base])
        checks["reviews"] = "divergent";
      review_digests[version] = expected;
    }
  std::string status = "intact";
  for (auto &v : checks)
    if (v == "divergent")
      status = "divergent";
    else if (v == "unavailable" && status == "intact")
      status = "unavailable";
  return {{"transcript_id", t["transcript_id"]},
          {"status", status},
          {"checks", checks}};
}
json Core::selected(const std::string &o, const json &t, int version) {
  if (version == 0)
    return t;
  if (version < 0) {
    try {
      version = get("review_head", t["transcript_id"], o)["version"];
    } catch (const Error &e) {
      if (e.status == 404)
        return t;
      throw;
    }
  }
  auto r = get(
      "review",
      t["transcript_id"].get<std::string>() + ":" + std::to_string(version), o);
  auto out = t;
  out["segments"] = r["segments"];
  out["selected_review"] = {{"review_id", r["review_id"]},
                            {"version", version},
                            {"base_version", r["base_version"]},
                            {"base_digest", r["base_digest"]},
                            {"author", r["author"]},
                            {"created_at", r["created_at"]},
                            {"integrity", r["integrity"]}};
  if (auto text = project_review_text(t, r["segments"]))
    out["selected_review"]["text_utf8"] = *text;
  return out;
}
json Core::call(const std::string &o, const std::string &op, const json &a,
                std::string_view bytes) {
  std::lock_guard l(mu);
  if (o.empty() || o == "*")
    fail("UNAUTHORIZED", 401, "Authenticated owner required");
  if (op == "health" || op == "capabilities" || op == "doctor") {
    auto ff = process({"ffmpeg", "-version"}, {}, 5);
    bool model = fs::exists(cfg.model / "model.bin") ||
                 fs::exists(cfg.model / "config.json");
    return {{"kernel_version", "0.1.0-dev"},
            {"liveness", true},
            {"readiness",
             model && bool(ff) && worker_ready && fs::exists(cfg.worker)},
            {"asr",
             {{"model_available", model},
              {"worker_available", worker_ready},
              {"lazy", true},
              {"device", cfg.device}, {"precision", cfg.precision},
              {"threads", cfg.threads}, {"model_residency", false},
              {"download_on_inference", false}}},
            {"diarization_available",
             fs::exists(cfg.helpers / "ssak_diarization") &&
                 fs::exists(cfg.diar_models / "identity-campplus.onnx")},
            {"ffmpeg", bool(ff)},
            {"database", sqlite3_libversion()},
            {"free_bytes", fs::space(cfg.data).available},
            {"interfaces", {"CLI", "REST", "MCP via official SDK bridge"}},
            {"max_media_bytes", cfg.max_media_bytes},
            {"max_owner_bytes", cfg.max_owner_bytes},
            {"max_jobs_hour", cfg.max_jobs_hour},
            {"max_duration_ms", 3600000},
            {"transcript_metadata", "ssak.transcript-metadata/1"},
            {"single_writer", true}};
  }
  if (op == "media.add")
    return ingest(o, bytes, a.value("filename", "upload"));
  if (op == "media.import") {
    keys(a, {"filename"});
    auto name = a.at("filename").get<std::string>();
    if (cfg.imports.empty() || name.empty() || name == "." || name == ".." ||
        name.find('/') != name.npos || name.find('\\') != name.npos)
      fail("IMPORT_DENIED", 403,
           "Use a plain filename in configured import directory");
    int d = open(cfg.imports.c_str(),
                 O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (d < 0)
      fail("IMPORT_DENIED", 403, "Import directory unavailable");
    int fd =
        openat(d, name.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    close(d);
    struct stat st{};
    if (fd < 0)
      fail("IMPORT_DENIED", 403, "File unavailable or symlink");
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) ||
        st.st_size > 50 * 1024 * 1024) {
      close(fd);
      fail("IMPORT_DENIED", 403, "Regular file up to 50 MiB required");
    }
    std::string data;
    char b[65536];
    ssize_t n;
    while ((n = ::read(fd, b, sizeof b)) > 0) {
      data.append(b, n);
      if (data.size() > 50 * 1024 * 1024) {
        close(fd);
        fail("MEDIA_TOO_LARGE", 413, "Maximum media size exceeded");
      }
    }
    close(fd);
    return ingest(o, data, name);
  }
  if (op == "jobs.submit")
    return submit(o, a);
  if (op == "jobs.status")
    return get("job", a.at("id"), o);
  if (op == "jobs.cancel") {
    auto j = get("job", a.at("id"), o);
    if (j["state"] == "queued")
      j["state"] = "cancelled";
    else if (j["state"] == "running")
      j["state"] = "cancelling";
    put("job", j["job_id"], o, j);
    return j;
  }
  if (op == "jobs.retry") {
    auto j = get("job", a.at("id"), o);
    if (j["state"] != "failed" && j["state"] != "cancelled")
      fail("CONFLICT", 409, "Retry requires failed or cancelled job");
    auto req = j["request"];
    req["retry_of"] = j["job_id"];
    return submit(o, req);
  }
  if (op == "jobs.list" || op == "transcripts.list" ||
      op == "references.list") {
    int off = a.value("offset", 0), limit = a.value("limit", 50);
    if (off < 0 || limit < 1 || limit > 100)
      fail("VALIDATION", 400, "Pagination out of bounds");
    std::string kind = op == "jobs.list"         ? "job"
                       : op == "references.list" ? "reference"
                                                 : "transcript";
    auto values = list(kind, o, off, limit + 1);
    bool more = values.size() > size_t(limit);
    if (more)
      values.erase(values.end() - 1);
    if (kind == "transcript")
      for (auto &v : values) {
        json metadata = nullptr;
        try { metadata = get("transcript_metadata", v["transcript_id"], o); }
        catch (const Error &e) { if (e.status != 404) throw; }
        v = {{"transcript_id", v["transcript_id"]},
             {"created_at", v["created_at"]}, {"metadata", metadata},
             {"source", {{"filename", v["source"]["filename"]},
                          {"duration_ms", v["source"]["duration_ms"]}}},
             {"integrity", v["integrity"]}};
      }
    if (kind == "job")
      for (auto &v : values) {
        v.erase("owner");
        v.erase("request");
      }
    return {{"items", values},
            {"next_offset", more ? json(off + limit) : json(nullptr)}};
  }
  if (op == "references.add") {
    keys(a, {"media_id", "start_ms", "end_ms", "label", "consent", "purpose"});
    auto m = get("media", a.at("media_id"), o);
    auto start = a.at("start_ms").get<int64_t>(),
         end = a.at("end_ms").get<int64_t>();
    if (!a.value("consent", false) || a.value("purpose", "").empty() ||
        a.value("label", "").empty())
      fail("CONSENT_REQUIRED", 400, "Consent, purpose and label required");
    if (start < 0 || end > m["duration_ms"].get<int64_t>() ||
        end - start < 2000 || end - start > 30000)
      fail("VALIDATION", 400,
           "Reference interval must be 2–30 seconds within media");
    auto r = a;
    r["reference_id"] = id();
    r["authorized_by"] = o;
    r["created_at"] = now();
    put("reference", r["reference_id"], o, r);
    return r;
  }
  if (op.ends_with(".delete")) {
    auto kind = op.substr(0, op.find('.'));
    if (kind == "transcripts")
      kind = "transcript";
    if (kind == "references")
      kind = "reference";
    auto v = get(kind, a.at("id"), o);
    Stmt dependent(
        db, "SELECT count(*) FROM dependencies WHERE parent_kind=? AND "
            "parent_id=? AND child_kind NOT IN ('review','review_head','transcript_metadata')");
    dependent.bind(1, kind);
    dependent.bind(2, a.at("id"));
    sqlite3_step(dependent.p);
    if (sqlite3_column_int(dependent.p, 0) > 0)
      fail("DEPENDENCY_CONFLICT", 409, "Resource has dependent records");
    if (kind == "reference")
      for (auto &j : list("job", o, 0, 100000))
        if ((j["state"] == "queued" || j["state"] == "running" ||
             j["state"] == "cancelling") &&
            j["request"].contains("reference_ids"))
          for (auto &rid : j["request"]["reference_ids"])
            if (rid == a.at("id"))
              fail("DEPENDENCY_CONFLICT", 409, "Reference has active jobs");

    if (kind == "media") {
      for (auto &t : list("transcript", o, 0, 100000))
        if (t["source"]["media_id"] == a["id"])
          fail("DEPENDENCY_CONFLICT", 409, "Media is referenced by transcript");
      for (auto &r : list("reference", o, 0, 100000))
        if (r["media_id"] == a["id"])
          fail("DEPENDENCY_CONFLICT", 409,
               "Media is referenced by voice reference");
      for (auto &j : list("job", o, 0, 100000))
        if (j["request"]["media_id"] == a["id"] &&
            (j["state"] == "queued" || j["state"] == "running" ||
             j["state"] == "cancelling"))
          fail("DEPENDENCY_CONFLICT", 409, "Media has active jobs");
    }
    if (kind == "transcript") {
      for (auto &t : list("transcript", o, 0, 100000))
        if (t.value("parent_transcript_id", json(nullptr)) == a["id"])
          fail("DEPENDENCY_CONFLICT", 409, "Transcript has derivatives");
    }
    if (kind == "transcript") {
      Stmt reviews(db,
                   "DELETE FROM records WHERE kind IN ('review','review_head','transcript_metadata') "
                   "AND json_extract(payload,'$.transcript_id')=?");
      reviews.bind(1, a.at("id"));
      if (sqlite3_step(reviews.p) != SQLITE_DONE)
        fail("DATABASE", 500, "Cannot remove reviews");
    }
    Stmt s(db, "DELETE FROM records WHERE (kind=? AND id=?) OR (kind IN "
               "('review','review_head') AND "
               "json_extract(payload,'$.transcript_id')=?)");
    s.bind(1, kind);
    s.bind(2, a.at("id"));
    s.bind(3, a.at("id"));
    if (sqlite3_step(s.p) != SQLITE_DONE)
      fail("DATABASE", 500, "Delete failed");
    if (kind == "media")
      fs::remove(cfg.data / "objects" / a.at("id").get<std::string>());
    if (kind == "transcript") {
      fs::remove(cfg.data / "objects" /
                 (a.at("id").get<std::string>() + ".json"));
      fs::remove(cfg.data / "objects" /
                 (a.at("id").get<std::string>() + ".wav"));
    }
    return {{"deleted", a.at("id")}};
  }
  if (op == "backup") {
    if (o != "local")
      fail("FORBIDDEN", 403, "Backup requires archive administrator");
    keys(a, {"name"});
    auto name = a.at("name").get<std::string>();
    if (!std::regex_match(name, std::regex("[a-zA-Z0-9_-]{1,64}")))
      fail("VALIDATION", 400, "Invalid backup name");
    auto dest = cfg.data / "backups" / name;
    if (fs::exists(dest))
      fail("CONFLICT", 409, "Backup exists");
    fs::create_directories(dest / "objects");
    sqlite3 *out = nullptr;
    if (sqlite3_open((dest / "ssak.sqlite").c_str(), &out) != SQLITE_OK)
      fail("BACKUP", 500, "Cannot open backup");
    auto *b = sqlite3_backup_init(out, "main", db, "main");
    if (!b) {
      sqlite3_close(out);
      fail("BACKUP", 500, "Cannot initialize backup");
    }
    int r = sqlite3_backup_step(b, -1);
    sqlite3_backup_finish(b);
    sqlite3_close(out);
    if (r != SQLITE_DONE)
      fail("BACKUP", 500, "Backup failed");
    for (auto &p : fs::directory_iterator(cfg.data / "objects"))
      if (p.is_regular_file())
        atomic_write(dest / "objects" / p.path().filename(), read(p.path()));
    atomic_write(
        dest / "complete.json",
        json{{"schema", "ssak.backup/1"}, {"created_at", now()}}.dump());
    return {{"backup", name}, {"complete", true}};
  }
  if (op.starts_with("transcripts.")) {
    auto t = get("transcript", a.at("id"), o);
    if (op == "transcripts.metadata" || op == "transcripts.metadata.save") {
      json current = {{"schema", "ssak.transcript-metadata/1"},
                      {"transcript_id", a.at("id")}, {"version", 0},
                      {"fields", {{"title", ""}, {"project", ""},
                                  {"participants", ""}, {"location", ""},
                                  {"tags", json::array()}, {"notes", ""}}}};
      try { current = get("transcript_metadata", a.at("id"), o); }
      catch (const Error &e) { if (e.status != 404) throw; }
      if (op == "transcripts.metadata") return current;
      keys(a, {"id", "base_version", "fields"});
      if (!a.contains("base_version") || !a["base_version"].is_number_integer() ||
          a["base_version"].get<int64_t>() < 0)
        fail("VALIDATION", 400, "Nonnegative base_version required");
      if (a["base_version"] != current["version"])
        fail("METADATA_CONFLICT", 409, "Metadata changed; reload before saving");
      if (!a.contains("fields")) fail("VALIDATION", 400, "Fields required");
      auto fields = a["fields"];
      keys(fields, {"title", "project", "participants", "location", "tags", "notes"});
      for (auto key : {"title", "project", "participants", "location", "notes"}) {
        const size_t cap = std::string_view(key) == "notes" ? 8000 : 512;
        if (!fields.contains(key) || !fields[key].is_string() ||
            fields[key].get_ref<const std::string &>().size() > cap ||
            fields[key].get_ref<const std::string &>().find('\0') != std::string::npos)
          fail("VALIDATION", 400, "Missing, oversized or invalid metadata text");
      }
      if (!fields.contains("tags") || !fields["tags"].is_array() || fields["tags"].size() > 20)
        fail("VALIDATION", 400, "At most 20 tags required");
      std::set<std::string> tags;
      for (const auto &tag : fields["tags"]) {
        if (!tag.is_string() || tag.get_ref<const std::string &>().empty() ||
            tag.get_ref<const std::string &>().size() > 128 ||
            tag.get_ref<const std::string &>().find('\0') != std::string::npos ||
            !tags.insert(tag.get<std::string>()).second)
          fail("VALIDATION", 400, "Tags must be unique nonempty strings up to 128 bytes");
      }
      json record = {{"schema", "ssak.transcript-metadata/1"},
                     {"transcript_id", a.at("id")},
                     {"version", current["version"].get<int64_t>() + 1},
                     {"fields", fields}, {"updated_at", now()}, {"updated_by", o}};
      put("transcript_metadata", a.at("id"), o, record);
      return record;
    }
    if (op == "transcripts.get")
      return selected(o, t, a.value("version", 0));
    if (op == "transcripts.verify")
      return verify(o, t);
    if (op == "transcripts.segments") {
      int off = a.value("offset", 0), limit = a.value("limit", 100);
      if (off < 0 || limit < 1 || limit > 100)
        fail("VALIDATION", 400, "Invalid pagination");
      auto sel = selected(o, t, a.value("version", 0));
      auto &s = sel["segments"];
      json out = json::array();
      for (size_t i = off; i < s.size() && i < size_t(off + limit); i++)
        out.push_back(s[i]);
      return {{"items", out},
              {"next_offset", size_t(off + limit) < s.size() ? json(off + limit)
                                                             : json(nullptr)}};
    }
    if (op == "transcripts.review") {
      keys(a, {"id", "base_version", "changes", "reason"});
      int current = 0;
      try {
        current = get("review_head", a.at("id"), o)["version"];
      } catch (const Error &e) {
        if (e.status != 404)
          throw;
      }
      if (a.at("base_version") != current)
        fail("REVIEW_CONFLICT", 409, "Review base version is stale");
      auto view = selected(o, t, current);
      auto segs = view["segments"];
      if (!a.at("changes").is_array() || a["changes"].empty() ||
          a["changes"].size() > 4000)
        fail("VALIDATION", 400, "Nonempty changes array required");
      for (auto c : a["changes"]) {
        keys(c, {"segment_id", "text", "start_ms", "end_ms",
                 "identity_confirmation"});
        if (c.contains("identity_confirmation")) {
          auto &confirmation = c["identity_confirmation"];
          keys(confirmation, {"label", "status", "reference_id"});
          auto status = confirmation.value("status", "");
          if ((status != "confirmed" && status != "corrected") ||
              confirmation.value("label", "").empty() ||
              confirmation.value("label", "").size() > 256)
            fail("VALIDATION", 400,
                 "Identity confirmation requires label and confirmed/corrected "
                 "status");
          if (confirmation.contains("reference_id") &&
              !confirmation["reference_id"].is_null())
            get("reference", confirmation["reference_id"], o);
          confirmation["author"] = o;
          confirmation["created_at"] = now();
        }
        bool found = false;
        for (auto &s : segs)
          if (s["segment_id"] == c.at("segment_id")) {
            for (auto it = c.begin(); it != c.end(); ++it)
              if (it.key() != "segment_id")
                s[it.key()] = it.value();
            found = true;
            break;
          }
        if (!found)
          fail("VALIDATION", 400, "Unknown segment ID");
      }
      view["segments"] = segs;
      validate(view);
      json r = seal(
          {{"review_id", id()},
           {"transcript_id", a.at("id")},
           {"version", current + 1},
           {"base_version", current},
           {"base_digest",
            current ? view["selected_review"]["integrity"]["content_sha256"]
                    : t["integrity"]["content_sha256"]},
           {"author", o},
           {"created_at", now()},
           {"changes", a["changes"]},
           {"reason", a.value("reason", "")},
           {"segments", segs}});
      sql("BEGIN IMMEDIATE");
      try {
        put("review",
            a.at("id").get<std::string>() + ":" + std::to_string(current + 1),
            o, r);
        put("review_head", a.at("id"), o, r);
        sql("COMMIT");
      } catch (...) {
        sql("ROLLBACK");
        throw;
      }
      return r;
    }
    if (op == "transcripts.reanalyze" || op == "transcripts.identify") {
      json req = a;
      req.erase("id");
      req["media_id"] = t["source"]["media_id"];
      req["language"] = t["processing"]["language"];
      req["audio_track"] = t["source"]["audio_track"];
      req["parent_transcript_id"] = t["transcript_id"];
      req["diarization"] = true;
      req["identification"] = op == "transcripts.identify";
      return submit(o, req);
    }
    if (op == "transcripts.export") {
      auto view = selected(o, t, a.value("version", 0));
      return export_transcript(view, a.value("format", "json"));
    }
  }
  fail("UNKNOWN_OPERATION", 404, "Unknown operation");
}
} // namespace ssak
