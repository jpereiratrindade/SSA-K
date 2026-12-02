#!/bin/sh
set -eu
# GCC's linker scripts live in gcc, but the shared sanitizer runtimes are split
# packages in Fedora. Test the installed pair, not just header availability.
dnf -y install gcc-c++ libasan libubsan cmake ninja-build sqlite-devel openssl-devel json-devel ffmpeg-free python3 python3-pip git
test "$(g++ -dumpfullversion | cut -d. -f1)" = 16
compiler_version=$(rpm -q --qf '%{VERSION}-%{RELEASE}' gcc)
test "$(rpm -q --qf '%{VERSION}-%{RELEASE}' libasan)" = "$compiler_version"
test "$(rpm -q --qf '%{VERSION}-%{RELEASE}' libubsan)" = "$compiler_version"
g++ --version
cmake --version
rpm -q gcc gcc-c++ libasan libubsan
pkg-config --modversion sqlite3 openssl
probe_dir=$(mktemp -d)
trap 'rm -rf "$probe_dir"' EXIT HUP INT TERM
printf '%s\n' '#include <expected>' 'int main() { return std::expected<int, int>(0).value(); }' > "$probe_dir/probe.cpp"
g++ -std=c++26 -fsanitize=address,undefined -fno-omit-frame-pointer "$probe_dir/probe.cpp" -o "$probe_dir/probe"
ldd "$probe_dir/probe"
"$probe_dir/probe"
