#!/bin/sh
# Builds the .pkg and .dmg files that the jobs of .github/workflows/macos-pkg.yml read, compare and install, with a
# fixed time (SOURCE_DATE_EPOCH), so that kompou writes the same bytes on every system, and lists their
# SHA-256 in SHA256SUMS.
#
#   tests/macos/ci/build-pkgs.sh <kompou> <out folder>
#
#   keys.pkg      tests/integration/keys-macos.ts: pages, scripts (which leave a note), one file
#   plugin.pkg    tests/macos/audio-plugin.ts: VST3, AU and CLAP bundles, a choice each, CLAP not selected
#   per-user.pkg  tests/macos/per-user.ts: the home folder only
#   upgrade-1.0.pkg, upgrade-1.1.pkg
#                 tests/macos/upgrade.ts: two releases of one product, each with a file the other does not have
#   keys.dmg      keys.pkg in a disk image, with a picture in the Finder window
#   plugin.dmg    plugin.pkg in a disk image, no picture
set -eu
kompou=$1
out=$2
tests=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$out"
export SOURCE_DATE_EPOCH=1700000000
"$kompou" build "$tests/integration/keys-macos.ts" --target pkg -o "$out/keys.pkg"
"$kompou" build "$tests/macos/audio-plugin.ts" --target pkg -o "$out/plugin.pkg"
"$kompou" build "$tests/macos/per-user.ts" --target pkg -o "$out/per-user.pkg"
for release in 1.0 1.1; do
  KOMPOU_TEST_RELEASE=$release "$kompou" build "$tests/macos/upgrade.ts" --target pkg -o "$out/upgrade-$release.pkg"
done
"$kompou" build "$tests/integration/keys-macos.ts" --target dmg -o "$out/keys.dmg"
"$kompou" build "$tests/macos/audio-plugin.ts" --target dmg -o "$out/plugin.dmg"
cd "$out"
sha256sum -b keys.pkg plugin.pkg per-user.pkg upgrade-1.0.pkg upgrade-1.1.pkg keys.dmg plugin.dmg > SHA256SUMS
cat SHA256SUMS
