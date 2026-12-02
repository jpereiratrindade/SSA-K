#include "httplib.h"
#include "ssak/core.hpp"
#include <iostream>
#include <sys/stat.h>
#include <unistd.h>
using namespace ssak;
static std::string env(const char *k, std::string fallback) {
  auto *v = std::getenv(k);
  return v ? v : fallback;
}
int main(int argc, char **argv) {
  try {
    auto prefix = fs::canonical(fs::path(argv[0])).parent_path();
    std::vector<std::string> pos;
    json opts = json::object();
    for (int i = 1; i < argc; i++) {
      std::string s = argv[i];
      if (s.starts_with("--")) {
        auto k = s.substr(2);
        if (k == "wait" || k == "diarize" || k == "consent" || k == "stdio" ||
            k == "http")
          opts[k] = true;
        else if (i + 1 < argc)
          opts[k] = std::string(argv[++i]);
        else
          fail("ARGUMENT", 400, "Missing option value");
      } else
        pos.push_back(s);
    }
    if (pos.empty() || pos[0] == "help") {
      std::cout << "ssak health|capabilities|doctor\nssak media add FILE | "
                   "media delete ID\nssak transcribe FILE [--language pt "
                   "--diarize --wait]\nssak batch transcribe DIR\nssak jobs "
                   "list|status|cancel|retry|submit [ID]\nssak transcripts "
                   "list|get|segments|verify|review|export|reanalyze|identify "
                   "[ID]\nssak references list|add|delete [ID]\nssak backup "
                   "NAME\nssak mcp --stdio|--http\n";
      return 0;
    }
    if (pos[0] == "mcp") {
      auto script = env("SSAK_MCP_BRIDGE",
                        (prefix / "../share/ssak/mcp/bridge.py").string());
      auto python = env("SSAK_PYTHON", "python3");
      execlp(python.c_str(), python.c_str(), script.c_str(),
             opts.value("http", false) ? "--http" : "--stdio",
             static_cast<char *>(nullptr));
      fail("MCP_UNAVAILABLE", 503, "Cannot execute SDK bridge");
    }
    auto data = env("SSAK_DATA", env("HOME", ".") + "/.local/share/ssak");
    auto token = env("SSAK_TOKEN", "");
    if (token.empty())
      token = read(fs::path(data) / "token");
    auto url = env("SSAK_URL", "http://127.0.0.1:8788");
    httplib::Client client(url);
    client.set_default_headers({{"Authorization", "Bearer " + token}});
    client.set_read_timeout(60);
    auto request = [&](std::string method, std::string path,
                       json body = json::object()) {
      httplib::Result r =
          method == "GET" ? client.Get(path)
          : method == "DELETE"
              ? client.Delete(path)
              : client.Post(path, body.dump(), "application/json");
      if (!r)
        fail("DAEMON_UNAVAILABLE", 503, "Cannot reach ssakd");
      auto j = json::parse(r->body);
      if (r->status >= 400)
        fail(j.value("code", "HTTP"), r->status,
             j.value("message", "Request failed"), j.value("request_id", ""));
      return j;
    };
    auto upload = [&](const std::string &path) {
      if (fs::is_symlink(fs::symlink_status(path)) ||
          !fs::is_regular_file(path))
        fail("FILE_DENIED", 403,
             "Regular file required; symlinks are disabled");
      if (fs::file_size(path) > 50 * 1024 * 1024)
        fail("MEDIA_TOO_LARGE", 413, "Maximum size 50 MiB");
      httplib::Headers h = {{"X-Filename", fs::path(path).filename().string()}};
      auto r =
          client.Post("/v1/media", h, read(path), "application/octet-stream");
      if (!r)
        fail("DAEMON_UNAVAILABLE", 503, "Cannot upload to ssakd");
      auto j = json::parse(r->body);
      if (r->status >= 400)
        fail(j.value("code", "HTTP"), r->status,
             j.value("message", "Upload failed"), j.value("request_id", ""));
      return j;
    };
    auto submission = [&](std::string media) {
      json a = {{"media_id", media},
                {"language", opts.value("language", "auto")},
                {"diarization", opts.value("diarize", false)}};
      if (opts.contains("diarization-engine"))
        a["diarization_engine"] = opts["diarization-engine"];
      if (opts.contains("audio-track"))
        a["audio_track"] = std::stoi(opts["audio-track"].get<std::string>());
      if (opts.contains("expected-speakers"))
        a["expected_speakers"] =
            std::stoi(opts["expected-speakers"].get<std::string>());
      if (opts.contains("idempotency-key"))
        a["idempotency_key"] = opts["idempotency-key"];
      return a;
    };
    auto wait = [&](json j) {
      auto start = std::chrono::steady_clock::now();
      int timeout = std::stoi(opts.value("timeout", "1800"));
      while (j["state"] == "queued" || j["state"] == "running" ||
             j["state"] == "cancelling") {
        if (std::chrono::steady_clock::now() - start >
            std::chrono::seconds(timeout))
          fail("WAIT_TIMEOUT", 408, "Wait expired; job continues");
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        j = request("GET", "/v1/jobs/" + j["job_id"].get<std::string>());
      }
      if (j["state"] != "completed")
        fail(j.value("error", json::object()).value("code", "JOB_CANCELLED"),
             422, "Job did not complete");
      return request("GET", "/v1/transcripts/" +
                                j["transcript_id"].get<std::string>());
    };
    auto display = [&](const json &out) {
      if (opts.value("output", "json") == "json") {
        std::cout << out.dump(2) << '\n';
        return;
      }
      if (opts.value("output", "json") != "human")
        fail("ARGUMENT", 400, "Output must be json or human");
      if (out.contains("transcript_id"))
        std::cout << "Transcript " << out["transcript_id"].get<std::string>()
                  << '\n';
      if (out.contains("job_id"))
        std::cout << "Job " << out["job_id"].get<std::string>() << " — "
                  << out.value("state", "") << '\n';
      if (out.contains("media_id"))
        std::cout << "Media " << out["media_id"].get<std::string>() << '\n';
      if (out.contains("readiness"))
        std::cout << (out["readiness"].get<bool>() ? "Ready" : "Not ready")
                  << '\n';
      if (out.contains("items"))
        std::cout << out["items"].size() << " items\n";
      std::cout << out.dump(2) << '\n';
    };
    json out;
    std::string cmd = pos[0];
    if (cmd == "health" || cmd == "capabilities" || cmd == "doctor")
      out = request("GET", "/v1/" + cmd);
    else if (cmd == "backup" && pos.size() == 2)
      out = request("POST", "/v1/backups", {{"name", pos[1]}});
    else if (cmd == "transcribe" && pos.size() == 2) {
      auto m = upload(pos[1]);
      out = request("POST", "/v1/jobs", submission(m["media_id"]));
      if (opts.value("wait", false))
        out = wait(out);
    } else if (cmd == "batch" && pos.size() == 3 && pos[1] == "transcribe") {
      std::vector<fs::path> files;
      for (auto &e : fs::directory_iterator(pos[2]))
        if (!e.is_symlink() && e.is_regular_file())
          files.push_back(e.path());
      std::ranges::sort(files);
      json results = json::array();
      bool failed = false;
      for (auto &p : files) {
        try {
          auto m = upload(p.string());
          auto j = request("POST", "/v1/jobs", submission(m["media_id"]));
          auto item = json{{"filename", p.filename().string()},
                           {"media_id", m["media_id"]},
                           {"job_id", j["job_id"]},
                           {"status", "submitted"}};
          if (opts.value("wait", false)) {
            auto t = wait(j);
            item["transcript_id"] = t["transcript_id"];
            item["digest"] = t["integrity"];
            item["status"] = "completed";
          }
          results.push_back(item);
        } catch (const Error &e) {
          failed = true;
          results.push_back({{"filename", p.filename().string()},
                             {"status", "failed"},
                             {"code", e.code}});
        }
      }
      out = {{"schema", "ssak.batch/1"},
             {"created_at", now()},
             {"items", results},
             {"partial_failure", failed}};
      if (opts.contains("manifest"))
        atomic_write(opts["manifest"].get<std::string>(), out.dump(2));
      display(out);
      return failed ? 2 : 0;
    } else if (cmd == "media" && pos.size() == 3 && pos[1] == "add")
      out = upload(pos[2]);
    else if ((cmd == "media" || cmd == "transcripts" || cmd == "references") &&
             pos.size() == 3 && pos[1] == "delete")
      out = request("DELETE", "/v1/" + cmd + "/" + pos[2]);
    else if ((cmd == "jobs" || cmd == "transcripts" || cmd == "references") &&
             pos.size() >= 2) {
      std::string action = pos[1], path = "/v1/" + cmd;
      json a = json::object();
      if (action == "list") {
        path += "?offset=" + opts.value("offset", "0") +
                "&limit=" + opts.value("limit", "50");
        out = request("GET", path);
      } else if (pos.size() == 3) {
        if (cmd == "jobs" && action == "submit")
          out = request("POST", path, submission(pos[2]));
        else if (cmd == "references" && action == "add") {
          a = {{"media_id", pos[2]},
               {"start_ms", std::stoll(opts.at("start-ms").get<std::string>())},
               {"end_ms", std::stoll(opts.at("end-ms").get<std::string>())},
               {"label", opts.at("label")},
               {"purpose", opts.at("purpose")},
               {"consent", opts.value("consent", false)}};
          out = request("POST", path, a);
        } else {
          path += "/" + pos[2];
          if (action == "status" || action == "get")
            out =
                request("GET", path + "?version=" + opts.value("version", "0"));
          else if (action == "segments" || action == "verify" ||
                   action == "export") {
            path += "/" + action + "?format=" + opts.value("format", "json") +
                    "&version=" + opts.value("version", "0") +
                    "&offset=" + opts.value("offset", "0") +
                    "&limit=" + opts.value("limit", "100");
            out = request("GET", path);
            if (action == "export") {
              std::cout << out["content"].get<std::string>();
              return 0;
            }
          } else if (action == "review") {
            a = json::parse(read(opts.at("file").get<std::string>()));
            out = request("POST", path + "/reviews", a);
          } else if (action == "cancel" || action == "retry" ||
                     action == "reanalyze" || action == "identify") {
            if (opts.contains("file"))
              a = json::parse(read(opts["file"].get<std::string>()));
            out = request("POST", path + "/" + action, a);
          } else
            fail("ARGUMENT", 400, "Unknown action");
        }
      } else
        fail("ARGUMENT", 400, "Resource ID required");
    } else
      fail("ARGUMENT", 400, "Invalid command; run ssak help");
    display(out);
    return 0;
  } catch (const Error &e) {
    std::cerr << json{{"code", e.code},
                      {"message", e.what()},
                      {"retryable", e.status == 503 || e.status == 429},
                      {"request_id",
                       e.request_id.empty() ? id() : e.request_id}}
                     .dump()
              << '\n';
    return 1;
  } catch (const std::exception &) {
    std::cerr << "Invalid arguments or configuration\n";
    return 1;
  }
}
