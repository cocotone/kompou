#!/bin/sh
# Builds the .pkg files that the jobs of .github/workflows/macos-pkg.yml read, compare and install, with a
# fixed time (SOURCE_DATE_EPOCH), so that kompou writes the same bytes on every system, and lists their
# SHA-256 in SHA256SUMS.
#
#   tests/macos/ci/build-pkgs.sh <kompou> <out folder>
#
#   keys.pkg      tests/integration/keys-macos.ts: pages, scripts (which leave a note), one file
#   plugin.pkg    tests/macos/audio-plugin.ts: VST3, AU and CLAP bundles, a choice each, CLAP not selected
#   per-user.pkg  tests/macos/per-user.ts: the home folder only
set -eu
kompou=$1
out=$2
tests=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$out"
export SOURCE_DATE_EPOCH=1700000000
"$kompou" build "$tests/integration/keys-macos.ts" --target pkg -o "$out/keys.pkg"
"$kompou" build "$tests/macos/audio-plugin.ts" --target pkg -o "$out/plugin.pkg"
"$kompou" build "$tests/macos/per-user.ts" --target pkg -o "$out/per-user.pkg"
cd "$out"
sha256sum -b keys.pkg plugin.pkg per-user.pkg > SHA256SUMS
cat SHA256SUMS
