#pragma once
#include <atomic>
#include <expected>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <nlohmann/json.hpp>
#include <sqlite3.h>
#include <thread>
namespace ssak {
using json = nlohmann::json;
namespace fs = std::filesystem;
struct Error : std::runtime_error {
  std::string code;
  std::string request_id;
  int status;
  Error(std::string c, int s, std::string m, std::string rid = {})
      : runtime_error(m), code(c), request_id(std::move(rid)), status(s) {}
};
[[noreturn]] inline void fail(std::string c, int s, std::string m,
                              std::string rid = {}) {
  throw Error(std::move(c), s, std::move(m), std::move(rid));
}
[[nodiscard]] std::string id();
[[nodiscard]] std::string now();
[[nodiscard]] std::string sha(std::string_view);
[[nodiscard]] std::string canonical(const json &);
[[nodiscard]] std::string file_sha(const fs::path &);
[[nodiscard]] std::string read(const fs::path &);
void atomic_write(const fs::path &, std::string_view);
[[nodiscard]] std::expected<std::string, Error>
process(const std::vector<std::string> &,
        const std::function<bool()> &cancel = {}, int timeout = 1800,
        std::string_view input = {});
[[nodiscard]] std::optional<std::string> project_review_text(const json &, const json &);
[[nodiscard]] json export_transcript(const json &, const std::string &);
struct Config {
  fs::path data, imports, worker, model, diar_models, helpers, neural_model;
  std::string python = "python3";
  std::string device = "cpu", precision = "auto";
  int threads = 4;
  int port = 8788;
  int deadline = 1800;
  int64_t max_media_bytes = 50 * 1024 * 1024;
  int64_t max_owner_bytes = 1024LL * 1024 * 1024;
  int max_jobs_hour = 240;
};
class Core {
  Config cfg;
  bool worker_ready = false;
  std::atomic_bool stopping = false;
  sqlite3 *db = nullptr;
  std::recursive_mutex mu;
  std::jthread runner;
  int lockfd = -1;
  void sql(const std::string &);
  json get(const std::string &, const std::string &, const std::string &);
  void put(const std::string &, const std::string &, const std::string &,
           const json &);
  json list(const std::string &, const std::string &, int = 0, int = 100);
  void work(std::stop_token);
  void execute(json, const std::string &);
  bool cancelled(const std::string &);
  void phase(const std::string &, const std::string &);
  json submit(const std::string &, json);
  json ingest(const std::string &, std::string_view, std::string);
  json verify(const std::string &, const json &);
  json selected(const std::string &, const json &, int);
  void validate(const json &);

public:
  explicit Core(Config);
  ~Core();
  Core(const Core &) = delete;
  using Sink = std::function<void(std::string_view)>;
  using Reader = std::function<void(const Sink &)>;
  [[nodiscard]] json upload(const std::string &owner,
                            const std::string &filename, const Reader &reader);
  [[nodiscard]] json call(const std::string &owner, const std::string &op,
                          const json &args = json::object(),
                          std::string_view bytes = {});
  [[nodiscard]] const Config &config() const { return cfg; }
};
} // namespace ssak
