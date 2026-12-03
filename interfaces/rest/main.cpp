#include "httplib.h"
#include "ssak/core.hpp"
#include <csignal>
#include <iostream>
#include <openssl/crypto.h>
using namespace ssak;
static httplib::Server *server = nullptr;
static void stop(int) {
  if (server)
    server->stop();
}
int main(int argc, char **argv) {
  try {
    umask(0077);
    json c = json::object();
    if (argc == 3 && std::string(argv[1]) == "--config")
      c = json::parse(read(argv[2]));
    else if (argc != 1)
      fail("ARGUMENT", 400, "Usage: ssakd --config FILE.json");
    auto base = fs::canonical(fs::path(argv[0])).parent_path();
    auto home = std::getenv("HOME");
    fs::path default_data = fs::path(home ? home : ".") / ".local/share/ssak";
    Config cfg;
    cfg.data = fs::absolute(c.value("data_dir", default_data.string()));
    cfg.imports = c.value("import_dir", "");
    cfg.worker = c.value(
        "worker", (base / "../share/ssak/adapters/asr_worker.py").string());
    cfg.model = c.value("model", "");
    cfg.diar_models = c.value("diarization_models", "");
    cfg.neural_model = c.value("neural_diarization_model", "");
    cfg.helpers = c.value("helpers", base.string());
    cfg.python = c.value("python", "python3");
    cfg.device = c.value("device", "cpu");
    cfg.precision = c.value("precision", "auto");
    cfg.threads = c.value("threads", 4);
    cfg.port = c.value("port", 8788);
    cfg.max_media_bytes = c.value("max_media_bytes", cfg.max_media_bytes);
    cfg.max_owner_bytes = c.value("max_owner_bytes", cfg.max_owner_bytes);
    cfg.max_jobs_hour = c.value("max_jobs_hour", cfg.max_jobs_hour);
    cfg.deadline = c.value("deadline_seconds", 1800);
    Core core(cfg);
    auto tf = cfg.data / "token";
    if (!fs::exists(tf))
      atomic_write(tf, id() + id());
    json credentials = c.value("credentials", json::object());
    credentials[read(tf)] = "local";
    httplib::Server http;
    server = &http;
    http.set_payload_max_length(51 * 1024 * 1024);
    http.set_read_timeout(30);
    http.set_write_timeout(30);
    http.set_default_headers(
        {{"Cache-Control", "no-store"}, {"X-Content-Type-Options", "nosniff"}});
    http.new_task_queue = [] { return new httplib::ThreadPool(4); };
    auto owner = [&](const httplib::Request &r) {
      auto auth = r.get_header_value("Authorization");
      std::string found;
      for (auto it = credentials.begin(); it != credentials.end(); ++it) {
        auto expected = "Bearer " + it.key();
        if (auth.size() == expected.size() &&
            CRYPTO_memcmp(auth.data(), expected.data(), auth.size()) == 0)
          found = it.value();
      }
      if (found.empty())
        fail("UNAUTHORIZED", 401, "Valid bearer credential required");
      return found;
    };
    auto send = [&](const httplib::Request &r, httplib::Response &res,
                    std::string op, json args,
                    std::string_view bytes = std::string_view{}) {
      auto request_id = id();
      res.set_header("X-Request-ID", request_id);
      try {
        auto host = r.get_header_value("Host");
        if (host != "127.0.0.1:" + std::to_string(cfg.port) &&
            host != "localhost:" + std::to_string(cfg.port))
          fail("HOST_DENIED", 403, "Host is not allowed");
        if (r.has_header("Origin"))
          fail("ORIGIN_DENIED", 403, "Browser origins are disabled");
        auto who = owner(r);
        json out = core.call(who, op, args, bytes);
        res.status = op == "jobs.submit" || op == "transcripts.reanalyze" ||
                             op == "transcripts.identify"
                         ? 202
                         : 200;
        if (res.status == 202)
          res.set_header("Retry-After", "1");
        res.set_content(out.dump(), "application/json; charset=utf-8");
      } catch (const Error &e) {
        res.status = e.status;
        res.set_content(json{{"code", e.code},
                             {"message", e.what()},
                             {"retryable", e.status == 503 || e.status == 429},
                             {"request_id", request_id}}
                            .dump(),
                        "application/json");
      } catch (const std::exception &) {
        res.status = 400;
        res.set_content(json{{"code", "VALIDATION"},
                             {"message", "Invalid request fields"},
                             {"retryable", false},
                             {"request_id", request_id}}
                            .dump(),
                        "application/json");
      }
    };
    http.set_error_handler([](const httplib::Request &,
                              httplib::Response &res) {
      if (res.body.empty())
        res.set_content(
            json{{"code", res.status == 413 ? "MEDIA_TOO_LARGE" : "HTTP_ERROR"},
                 {"message", "Request rejected"},
                 {"retryable", false},
                 {"request_id", id()}}
                .dump(),
            "application/json");
    });
    auto parse = [](const httplib::Request &r) {
      return r.body.empty() ? json::object() : json::parse(r.body);
    };
    http.Get(R"(/v1/(health|capabilities|doctor))", [&](auto &r, auto &res) {
      send(r, res, r.matches[1], json::object());
    });
    http.Post("/v1/media", [&](const httplib::Request &r,
                               httplib::Response &res,
                               const httplib::ContentReader &content) {
      auto request_id = id();
      res.set_header("X-Request-ID", request_id);
      try {
        auto host = r.get_header_value("Host");
        if (host != "127.0.0.1:" + std::to_string(cfg.port) &&
            host != "localhost:" + std::to_string(cfg.port))
          fail("HOST_DENIED", 403, "Host denied");
        if (r.has_header("Origin"))
          fail("ORIGIN_DENIED", 403, "Browser origins disabled");
        auto who = owner(r);
        std::string filename = r.get_header_value("X-Filename");
        auto out = core.upload(who, filename, [&](const Core::Sink &sink) {
          bool valid;
          if (r.is_multipart_form_data()) {
            int parts = 0;
            bool file = false;
            valid = content(
                [&](const httplib::FormData &item) {
                  parts++;
                  file = item.name == "file";
                  if (parts != 1 || !file)
                    fail("VALIDATION", 400, "One file field required");
                  filename = fs::path(item.filename).filename().string();
                  return true;
                },
                [&](const char *data, size_t n) {
                  if (!file)
                    fail("VALIDATION", 400, "Expected file field");
                  sink({data, n});
                  return true;
                });
          } else
            valid = content([&](const char *data, size_t n) {
              sink({data, n});
              return true;
            });
          if (!valid)
            fail("UPLOAD_INTERRUPTED", 400, "Upload interrupted");
        });
        // Filename is display metadata only; object paths always use generated
        // IDs.
        res.set_content(out.dump(), "application/json; charset=utf-8");
      } catch (const Error &e) {
        res.status = e.status;
        res.set_content(json{{"code", e.code},
                             {"message", e.what()},
                             {"retryable", e.status == 429 || e.status == 503},
                             {"request_id", request_id}}
                            .dump(),
                        "application/json");
      } catch (const std::exception &) {
        res.status = 400;
        res.set_content(json{{"code", "VALIDATION"},
                             {"message", "Invalid upload"},
                             {"retryable", false},
                             {"request_id", request_id}}
                            .dump(),
                        "application/json");
      }
    });
    http.Post("/v1/media/import", [&](auto &r, auto &res) {
      try {
        send(r, res, "media.import", parse(r));
      } catch (...) {
        send(r, res, "media.import", nullptr);
      }
    });
    http.Get(R"(/v1/(jobs|transcripts|references))", [&](auto &r, auto &res) {
      json a = json::object();
      try {
        for (auto k : {"offset", "limit"})
          if (r.has_param(k))
            a[k] = std::stoi(r.get_param_value(k));
        send(r, res, std::string(r.matches[1]) + ".list", a);
      } catch (...) {
        send(r, res, "invalid", nullptr);
      }
    });
    http.Post("/v1/jobs", [&](auto &r, auto &res) {
      try {
        auto a = parse(r);
        if (r.has_header("Idempotency-Key"))
          a["idempotency_key"] = r.get_header_value("Idempotency-Key");
        send(r, res, "jobs.submit", a);
      } catch (...) {
        send(r, res, "jobs.submit", nullptr);
      }
    });
    http.Post("/v1/references", [&](auto &r, auto &res) {
      try {
        send(r, res, "references.add", parse(r));
      } catch (...) {
        send(r, res, "references.add", nullptr);
      }
    });
    http.Get(
        R"(/v1/(jobs|transcripts)/([a-zA-Z0-9-]+)(?:/(segments|verify|export|metadata))?)",
        [&](auto &r, auto &res) {
          json a = {{"id", std::string(r.matches[2])}};
          try {
            for (auto k : {"offset", "limit", "version"})
              if (r.has_param(k))
                a[k] = std::stoi(r.get_param_value(k));
            if (r.has_param("format"))
              a["format"] = r.get_param_value("format");
            std::string kind = r.matches[1], action = r.matches[3];
            if (action.empty())
              action = kind == "jobs" ? "status" : "get";
            send(r, res, kind + "." + action, a);
          } catch (...) {
            send(r, res, "invalid", nullptr);
          }
        });
    http.Post(
        R"(/v1/(jobs|transcripts)/([a-zA-Z0-9-]+)/(cancel|retry|reviews|reanalyze|identify|metadata))",
        [&](auto &r, auto &res) {
          try {
            auto a = parse(r);
            a["id"] = std::string(r.matches[2]);
            std::string action = r.matches[3];
            if (action == "metadata") action = "metadata.save";
            if (action == "reviews")
              action = "review";
            send(r, res, std::string(r.matches[1]) + "." + action, a);
          } catch (...) {
            send(r, res, "invalid", nullptr);
          }
        });
    http.Delete(R"(/v1/(media|transcripts|references)/([a-zA-Z0-9-]+))",
                [&](auto &r, auto &res) {
                  send(r, res, std::string(r.matches[1]) + ".delete",
                       {{"id", std::string(r.matches[2])}});
                });
    http.Post("/v1/backups", [&](auto &r, auto &res) {
      try {
        send(r, res, "backup", parse(r));
      } catch (...) {
        send(r, res, "invalid", nullptr);
      }
    });
    // Only the official SDK bridge handles MCP framing and negotiation.
    auto proxy = [&](const httplib::Request &r, httplib::Response &res) {
      try {
        owner(r);
        if (r.has_header("Origin"))
          fail("ORIGIN_DENIED", 403, "Browser origins disabled");
        if (r.get_header_value("Host") !=
                "127.0.0.1:" + std::to_string(cfg.port) &&
            r.get_header_value("Host") !=
                "localhost:" + std::to_string(cfg.port))
          fail("HOST_DENIED", 403, "Host denied");
        httplib::Client bridge("127.0.0.1", c.value("mcp_port", 8789));
        bridge.set_read_timeout(60);
        httplib::Request req;
        req.method = r.method;
        req.path = "/mcp";
        req.body = r.body;
        for (auto &[k, v] : r.headers)
          if (k != "Host" && k != "Content-Length")
            req.headers.emplace(k, v);
        auto result = bridge.send(req);
        if (!result)
          fail("MCP_UNAVAILABLE", 503, "Official SDK bridge unavailable");
        res.status = result->status;
        res.body = result->body;
        for (auto &[k, v] : result->headers)
          if (k != "Content-Length" && k != "Transfer-Encoding")
            res.set_header(k, v);
      } catch (const Error &e) {
        res.status = e.status;
        res.set_content(json{{"code", e.code}, {"message", e.what()}}.dump(),
                        "application/json");
      }
    };
    http.Post("/mcp", proxy);
    http.Get("/mcp", proxy);
    http.Delete("/mcp", proxy);
    std::signal(SIGTERM, stop);
    std::signal(SIGINT, stop);
    std::cerr << "ssakd listening on loopback port " << cfg.port << '\n';
    if (!http.listen("127.0.0.1", cfg.port))
      fail("BIND", 500, "Cannot bind loopback port");
    return 0;
  } catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
