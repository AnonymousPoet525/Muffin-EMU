#!/usr/bin/env bash
# Builds and runs the toys-to-life catalog / Disney Infinity format tests (macOS / Linux).
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
out="${TMPDIR:-/tmp}/muffin-toys-tests-build"
mkdir -p "$out"
n="$root/src/Cafe/OS/libs/nsyshid"
"${CXX:-c++}" -std=c++20 -O2 -Wall -Wextra -I"$root/src" \
	"$root/tests/toys/CatalogTests.cpp" \
	"$n/SkylanderCatalog.cpp" "$n/SkylanderFigure.cpp" "$n/InfinityCatalog.cpp" "$n/InfinityFigure.cpp" \
	"$root/src/util/crypto/md5.cpp" \
	-o "$out/CatalogTests"
"$out/CatalogTests" "$out/scratch"
