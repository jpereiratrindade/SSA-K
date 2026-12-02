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
    for (const auto &v : json::parse(read(
             fs::path(SSAK_SOURCE_DIR) / "contracts/canonical-vectors.json"))) {
      auto bytes = canonical(v.at("input"));
      check(bytes == v.at("canonical_utf8").get<std::string>(),
            "Canonical bytes vector");
      check(sha(bytes) == v.at("sha256").get<std::string>(),
            "Canonical digest vector");
    }
    try {
      auto ignored = canonical(json(std::numeric_limits<double>::quiet_NaN()));
      (void)ignored;
      throw std::runtime_error("NaN accepted");
    } catch (const Error &e) {
      check(e.code == "CANONICALIZATION", "NaN code");
    }
    for (auto threads : {0, 257}) {
      Config invalid; invalid.threads = threads;
      try { Core rejected(invalid); throw std::runtime_error("Invalid hardware accepted"); }
      catch (const Error &e) { check(e.code == "CONFIG", "Hardware configuration error"); }
    }
    auto dir = fs::temp_directory_path() / id();
    Config c;
    c.data = dir;
    {
      Core k(c);
      auto h = k.call("alice", "health");
      check(!h["readiness"], "Missing model is not ready");
      for (auto name : {"../secret", "/etc/passwd", "a/b"}) {
        try {
          (void)k.call("alice", "media.import", {{"filename", name}});
          throw std::runtime_error("Traversal accepted");
        } catch (const Error &e) {
          check(e.status == 403, "Traversal code");
        }
      }
      try {
        (void)k.call("bob", "jobs.status", {{"id", "unknown"}});
        throw std::runtime_error("Unknown job accepted");
      } catch (const Error &e) {
        check(e.status == 404, "Not found");
      }
      try {
        (void)k.call("alice", "media.add", {{"filename", "fake.mp3"}},
                     "not audio");
        throw std::runtime_error("Invalid media accepted");
      } catch (const Error &e) {
        check(e.code == "INVALID_MEDIA", "Invalid media code");
      }
      check(k.call("alice", "jobs.list")["items"].empty(), "Empty archive");
    }
    fs::remove_all(dir);
    auto limited = fs::temp_directory_path() / id();
    Config lc;
    lc.data = limited;
    lc.max_media_bytes = 4;
    {
      Core k(lc);
      try {
        (void)k.call("a", "media.add", {{"filename", "x"}}, "12345");
        throw std::runtime_error("Upload cap bypass");
      } catch (const Error &e) {
        check(e.status == 413, "Upload quota error");
      }
    }
    fs::remove_all(limited);
    check(!process({"false"}), "Subprocess failure");
    check(!process({"sleep", "5"}, [] { return true; }), "Cancellation");
    std::cout << "core invariants pass\n";
    return 0;
  } catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
