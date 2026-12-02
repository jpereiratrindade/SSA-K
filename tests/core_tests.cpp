#include "ssak/core.hpp"
#include <iostream>
using namespace ssak;
static void check(bool b, const char *m) {
  if (!b)
    throw std::runtime_error(m);
}
int main() {
  try {
    check(
        sha("abc") ==
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
        "SHA vector");
    auto dir = fs::temp_directory_path() / id();
    Config c;
    c.data = dir;
    {
      Core k(c);
      auto h = k.call("alice", "health");
      check(!h["readiness"], "Missing model is not ready");
      for (auto name : {"../secret", "/etc/passwd", "a/b"}) {
        try {
          k.call("alice", "media.import", {{"filename", name}});
          throw std::runtime_error("Traversal accepted");
        } catch (const Error &e) {
          check(e.status == 403, "Traversal code");
        }
      }
      try {
        k.call("bob", "jobs.status", {{"id", "unknown"}});
        throw std::runtime_error("Unknown job accepted");
      } catch (const Error &e) {
        check(e.status == 404, "Not found");
      }
      try {
        k.call("alice", "media.add", {{"filename", "fake.mp3"}}, "not audio");
        throw std::runtime_error("Invalid media accepted");
      } catch (const Error &e) {
        check(e.code == "INVALID_MEDIA", "Invalid media code");
      }
      check(k.call("alice", "jobs.list")["items"].empty(), "Empty archive");
    }
    fs::remove_all(dir);
    check(!process({"false"}), "Subprocess failure");
    check(!process({"sleep", "5"}, [] { return true; }), "Cancellation");
    std::cout << "core invariants pass\n";
    return 0;
  } catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
