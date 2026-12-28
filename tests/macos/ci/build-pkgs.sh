#!/bin/sh
# Builds the .pkg and .dmg files that the jobs of .github/workflows/macos-pkg.yml read, compare and install, with a
# fixed time (SOURCE_DATE_EPOCH), so that kompou writes the same bytes on every system, and lists their
# SHA-256 in SHA256SUMS.
#
#   tests/macos/ci/build-pkgs.sh <kompou> <out folder>
#
#   keys.pkg      tests/integration/keys-macos.ts: pages, scripts (which leave a note), one file
#   plugin.pkg    tests/macos/audio-plugin.ts: VST3, AU and CLAP bundles, a choice each, CLAP not selected
#   plugin-1.1.pkg
#                 the next release of plugin.pkg
#   per-user.pkg  tests/macos/per-user.ts: the home folder only
#   upgrade-1.0.pkg, upgrade-1.1.pkg
#                 tests/macos/upgrade.ts: two releases of one product, each with a file the other does not have
#   upgrade-1.0-downgrades.pkg
#                 upgrade-1.0.pkg with majorUpgrade.allowDowngrades: it installs over 1.1
#   features-1.0.pkg, features-1.1.pkg
#                 tests/macos/features.ts: two releases, with a feature below another one and, in 1.1, new ones
#   previous-1.0.pkg, previous-1.1.pkg
#                 tests/macos/previous.ts: two releases, 1.1 with features of 1.0 removed, renamed and split
#   jobs-1.0.pkg, jobs-1.1.pkg
#                 tests/macos/jobs.ts: two releases, 1.1 with features of 1.0 removed and renamed that have jobs of launchd
#   either-1.0.pkg, either-1.1.pkg
#                 tests/macos/either.ts: two releases for the home folder or the computer, 1.1 without the agent of 1.0
#   framework-1.0.pkg, framework-1.1.pkg
#                 tests/macos/framework.ts: two releases of a bundle with a framework and symbolic links
#   identifiers.pkg
#                 tests/macos/identifiers.ts: a product whose earlier release another tool built
#   uninstall-a.pkg, uninstall-b.pkg
#                 tests/macos/uninstall.ts: two products with a file in common, one with an app, a daemon and two agents
#   languages.pkg examples/localized-pkg: English, Japanese and German, with pages and pictures for each
#   Uninstall <name>.pkg
#                 the uninstaller that kompou writes next to each .pkg
#   keys.dmg      keys.pkg and its uninstaller in a disk image, with a picture in the Finder window
#   plugin.dmg    plugin.pkg and its uninstaller in a disk image, no picture
set -eu
kompou=$1
out=$2
tests=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$out"
export SOURCE_DATE_EPOCH=1700000000
"$kompou" build "$tests/integration/keys-macos.ts" --target pkg -o "$out/keys.pkg"
"$kompou" build "$tests/macos/audio-plugin.ts" --target pkg -o "$out/plugin.pkg"
KOMPOU_TEST_RELEASE=1.1 "$kompou" build "$tests/macos/audio-plugin.ts" --target pkg -o "$out/plugin-1.1.pkg"
"$kompou" build "$tests/macos/per-user.ts" --target pkg -o "$out/per-user.pkg"
for release in 1.0 1.1; do
  KOMPOU_TEST_RELEASE=$release "$kompou" build "$tests/macos/upgrade.ts" --target pkg -o "$out/upgrade-$release.pkg"
  KOMPOU_TEST_RELEASE=$release "$kompou" build "$tests/macos/features.ts" --target pkg -o "$out/features-$release.pkg"
  KOMPOU_TEST_RELEASE=$release "$kompou" build "$tests/macos/previous.ts" --target pkg -o "$out/previous-$release.pkg"
  KOMPOU_TEST_RELEASE=$release "$kompou" build "$tests/macos/jobs.ts" --target pkg -o "$out/jobs-$release.pkg"
  KOMPOU_TEST_RELEASE=$release "$kompou" build "$tests/macos/either.ts" --target pkg -o "$out/either-$release.pkg"
done
KOMPOU_TEST_DOWNGRADES=1 "$kompou" build "$tests/macos/upgrade.ts" --target pkg -o "$out/upgrade-1.0-downgrades.pkg"
bundles=$(mktemp -d)
trap 'rm -rf "$bundles"' EXIT
if command -v cygpath > /dev/null 2>&1; then bundles=$(cygpath -m "$bundles"); fi
for release in 1.0 1.1; do
  sh "$tests/macos/ci/framework-bundle.sh" "$release" "$bundles/$release"
  KOMPOU_TEST_BUNDLE="$bundles/$release/Framework.vst3" KOMPOU_TEST_RELEASE=$release \
    "$kompou" build "$tests/macos/framework.ts" --target pkg -o "$out/framework-$release.pkg"
done
"$kompou" build "$tests/macos/identifiers.ts" --target pkg -o "$out/identifiers.pkg"
for product in a b; do
  KOMPOU_TEST_PRODUCT=$product "$kompou" build "$tests/macos/uninstall.ts" --target pkg -o "$out/uninstall-$product.pkg"
done
"$kompou" build "$tests/../examples/localized-pkg/installer.ts" --target pkg -o "$out/languages.pkg"
"$kompou" build "$tests/integration/keys-macos.ts" --target dmg -o "$out/keys.dmg"
"$kompou" build "$tests/macos/audio-plugin.ts" --target dmg -o "$out/plugin.dmg"
cd "$out"
export LC_ALL=C  # the order of the names
sha256sum -b ./*.pkg ./*.dmg > SHA256SUMS
cat SHA256SUMS
