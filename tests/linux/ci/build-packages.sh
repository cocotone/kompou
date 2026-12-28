#!/bin/sh
# Builds the .deb and .rpm files that the jobs of .github/workflows/linux-pkg.yml compare and install, with a fixed time
# (SOURCE_DATE_EPOCH), so that kompou writes the same bytes on every system, and lists their SHA-256 in SHA256SUMS. The kompou
# needs the experimental Linux targets (KOMPOU_LINUX_TARGETS, docs/linux.md).
#
#   tests/linux/ci/build-packages.sh <kompou> <out folder>
#
#   keys-<version>-<platform>.deb, .rpm
#                 tests/integration/keys-linux.ts: two releases, 1.2.3 and 1.3.0, for x64 and arm64
#   hello, desktop-app, audio-plugin
#                 the examples for Linux
set -eu
kompou=$1
out=$2
root=$(cd "$(dirname "$0")/../../.." && pwd)
mkdir -p "$out"
export SOURCE_DATE_EPOCH=1700000000
for format in deb rpm; do
  for platform in x64 arm64; do
    for version in 1.2.3 1.3.0; do
      KEYS_LINUX_VERSION=$version KEYS_LINUX_PLATFORM=$platform \
        "$kompou" build "$root/tests/integration/keys-linux.ts" --target $format -o "$out/keys-$version-$platform.$format"
    done
  done
  for example in hello desktop-app audio-plugin; do
    "$kompou" build "$root/examples/$example/installer.ts" --target $format -o "$out/$example.$format"
  done
done
cd "$out"
export LC_ALL=C  # the order of the names
sha256sum -b ./*.deb ./*.rpm > SHA256SUMS
cat SHA256SUMS
