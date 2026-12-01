#!/usr/bin/env bash
# Builds and runs the Skylanders figure-format tests with clang or gcc (macOS / Linux).
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
out="${TMPDIR:-/tmp}/muffin-skylander-tests-build"
mkdir -p "$out"
"${CXX:-c++}" -std=c++20 -O2 -Wall -Wextra -I"$root/src" \
	"$root/tests/skylanders/SkylanderFigureTests.cpp" \
	"$root/src/Cafe/OS/libs/nsyshid/SkylanderFigure.cpp" \
	"$root/src/util/crypto/md5.cpp" \
	-o "$out/SkylanderFigureTests"
"$out/SkylanderFigureTests" "$root/src/Cafe/OS/libs/nsyshid/Skylander.cpp" "$out/scratch"
