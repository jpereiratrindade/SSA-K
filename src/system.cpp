#include "ssak/core.hpp"
#include <cmath>
#include <fcntl.h>
#include <fstream>
#include <iomanip>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <poll.h>
#include <spawn.h>
#include <sstream>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
namespace ssak {
std::string id() {
  unsigned char b[16];
  if (RAND_bytes(b, sizeof b) != 1)
    fail("RANDOM", 500, "Random source unavailable");
  std::ostringstream s;
  for (auto x : b)
    s << std::hex << std::setfill('0') << std::setw(2) << int(x);
  return s.str();
}
std::string now() {
  auto t = std::time(nullptr);
  std::tm tm{};
  gmtime_r(&t, &tm);
  char b[32];
  std::strftime(b, sizeof b, "%FT%TZ", &tm);
  return b;
}
static std::string digest(EVP_MD_CTX *c) {
  unsigned char b[32];
  unsigned n = 0;
  if (!EVP_DigestFinal_ex(c, b, &n))
    fail("HASH", 500, "Hash failed");
  std::ostringstream s;
  for (unsigned i = 0; i < n; i++)
    s << std::hex << std::setfill('0') << std::setw(2) << int(b[i]);
  return s.str();
}
std::string canonical(const json &v) {
  std::function<void(const json &)> validate = [&](const json &x) {
    if (x.is_number_float() && !std::isfinite(x.get<double>()))
      fail("CANONICALIZATION", 422, "Nonfinite JSON number");
    if (x.is_structured())
      for (auto &item : x)
        validate(item);
  };
  validate(v);
  return v.dump(-1, ' ', false, json::error_handler_t::strict);
}
std::string sha(std::string_view b) {
  auto *c = EVP_MD_CTX_new();
  EVP_DigestInit_ex(c, EVP_sha256(), nullptr);
  EVP_DigestUpdate(c, b.data(), b.size());
  auto s = digest(c);
  EVP_MD_CTX_free(c);
  return s;
}
std::string file_sha(const fs::path &p) {
  std::ifstream f(p, std::ios::binary);
  if (!f)
    fail("UNAVAILABLE", 404, "Object unavailable");
  auto *c = EVP_MD_CTX_new();
  EVP_DigestInit_ex(c, EVP_sha256(), nullptr);
  char b[65536];
  while (f.read(b, sizeof b) || f.gcount())
    EVP_DigestUpdate(c, b, f.gcount());
  auto s = digest(c);
  EVP_MD_CTX_free(c);
  return s;
}
std::string read(const fs::path &p) {
  std::ifstream f(p, std::ios::binary);
  if (!f)
    fail("UNAVAILABLE", 404, "Object unavailable");
  return {std::istreambuf_iterator<char>(f), {}};
}
void atomic_write(const fs::path &p, std::string_view b) {
  auto tmp = p.string() + "." + id() + ".tmp";
  int fd = open(tmp.c_str(),
                O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC | O_NOFOLLOW, 0600);
  if (fd < 0)
    fail("STORAGE", 500, "Cannot stage object");
  size_t n = 0;
  while (n < b.size()) {
    auto c = write(fd, b.data() + n, b.size() - n);
    if (c <= 0) {
      close(fd);
      unlink(tmp.c_str());
      fail("STORAGE", 500, "Cannot persist object");
    }
    n += c;
  }
  if (fsync(fd)) {
    close(fd);
    unlink(tmp.c_str());
    fail("STORAGE", 500, "Cannot sync object");
  }
  close(fd);
  fs::rename(tmp, p);
  int d = open(p.parent_path().c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (d >= 0) {
    fsync(d);
    close(d);
  }
}
std::expected<std::string, Error> process(const std::vector<std::string> &args,
                                          const std::function<bool()> &cancel,
                                          int timeout, std::string_view input) {
  int p[2];
  if (input.empty() ? pipe2(p, O_CLOEXEC)
                    : socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, p))
    return std::unexpected(Error("PROCESS", 500, "Pipe unavailable"));
  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_adddup2(&actions, p[1], STDOUT_FILENO);
  if (!input.empty())
    posix_spawn_file_actions_adddup2(&actions, p[1], STDIN_FILENO);
  posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null",
                                   O_WRONLY, 0);
  posix_spawn_file_actions_addclose(&actions, p[0]);
  posix_spawnattr_t attr;
  posix_spawnattr_init(&attr);
  posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP);
  posix_spawnattr_setpgroup(&attr, 0);
  std::vector<char *> argv;
  for (auto &a : args)
    argv.push_back(const_cast<char *>(a.c_str()));
  argv.push_back(nullptr);
  pid_t pid;
  int r = posix_spawnp(&pid, argv[0], &actions, &attr, argv.data(), environ);
  posix_spawnattr_destroy(&attr);
  posix_spawn_file_actions_destroy(&actions);
  close(p[1]);
  if (r) {
    close(p[0]);
    return std::unexpected(
        Error("WORKER_UNAVAILABLE", 503, "Executable unavailable"));
  }
  if (!input.empty()) {
    size_t at = 0;
    while (at < input.size()) {
      auto n = send(p[0], input.data() + at, input.size() - at, MSG_NOSIGNAL);
      if (n <= 0) {
        kill(-pid, SIGKILL);
        waitpid(pid, nullptr, 0);
        close(p[0]);
        return std::unexpected(
            Error("WORKER_PROTOCOL", 503, "Cannot send inference request"));
      }
      at += n;
    }
    shutdown(p[0], SHUT_WR);
  }
  fcntl(p[0], F_SETFL, O_NONBLOCK);
  std::string out;
  auto start = std::chrono::steady_clock::now();
  int status = 0;
  bool killed = false;
  std::string reason;
  while (true) {
    char b[8192];
    ssize_t n;
    while ((n = ::read(p[0], b, sizeof b)) > 0) {
      out.append(b, n);
      if (out.size() > 16 * 1024 * 1024) {
        reason = "OUTPUT_LIMIT";
        break;
      }
    }
    if ((cancel && cancel()) ||
        std::chrono::steady_clock::now() - start >
            std::chrono::seconds(timeout) ||
        !reason.empty()) {
      if (reason.empty())
        reason = (cancel && cancel()) ? "CANCELLED" : "DEADLINE";
      kill(-pid, SIGKILL);
      killed = true;
    }
    if (waitpid(pid, &status, WNOHANG) == pid) {
      while ((n = ::read(p[0], b, sizeof b)) > 0)
        out.append(b, n);
      break;
    }
    pollfd q{p[0], POLLIN, 0};
    poll(&q, 1, 50);
  }
  close(p[0]);
  if (killed)
    return std::unexpected(Error(reason, 422, "Processing interrupted"));
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
    return std::unexpected(
        Error("PROCESS_FAILED", 422, "Media or inference process failed"));
  return out;
}
} // namespace ssak
