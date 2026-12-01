#!/usr/bin/env bash
# Builds and runs the iOS audio mix-path tests (macOS / Linux).
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
out="${TMPDIR:-/tmp}/muffin-audio-tests-build"
mkdir -p "$out"
"${CXX:-c++}" -std=c++20 -O2 -Wall -Wextra -I"$root/src" \
	"$root/tests/audio/AudioMixTests.cpp" \
	-o "$out/AudioMixTests"
"$out/AudioMixTests"
