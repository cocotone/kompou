#!/bin/sh
# Builds every package in this folder into out/ next to this file:
#   hello.msi, full.msi, start-menu.msi, multi-folder.msi, desktop-app.msi,
#   ui-<name>.msi (one per ui-showcase/*.ts),
#   localized-msi-en-US.msi, localized-msi-ja-JP.msi, localized-msi-de-DE.msi,
#   audio-plugin.msi, the .pkg and .dmg of hello, desktop-app, audio-plugin and localized-pkg for macOS, and with a kompou
#   that has the experimental Linux targets (docs/linux.md) the .deb and .rpm of hello, desktop-app and audio-plugin
#
#   examples/build-all.sh [kompou build options]
#
# The options are passed to the "kompou build" of every .msi; the packages for macOS and Linux are built without them. ICE
# validation (--validate) needs Windows. Environment:
#   KOMPOU   the kompou to use (default: ../bin/kompou of the release, else the one on the PATH)
#   OUT      the folder for the packages (default: out/ next to this file; set it when this folder is read-only, as in
#            the disk image, the .deb and the .rpm)
#
# Made for the macOS and Linux packages; build-all.bat is the one of the Windows zip. In the repository:
#   KOMPOU=build/macos-rust/kompou OUT=.out/examples examples/build-all.sh
set -u
examples=$(cd "$(dirname "$0")" && pwd) || exit 1

fail() {
  echo "build-all: $*" >&2
  exit 1
}

if [ -z "${KOMPOU:-}" ]; then
  KOMPOU="$examples/../bin/kompou"
  [ -x "$KOMPOU" ] || KOMPOU=$(command -v kompou) || fail "kompou not found in $examples/../bin or on the PATH (set KOMPOU)"
fi
[ -x "$KOMPOU" ] || fail "$KOMPOU is not a program"
kompou=$(cd "$(dirname "$KOMPOU")" && pwd)/$(basename "$KOMPOU")

out=${OUT:-$examples/out}
mkdir -p "$out" 2> /dev/null && [ -w "$out" ] || fail "cannot write to $out: set OUT to another folder, such as OUT=~/kompou-examples"
out=$(cd "$out" && pwd)
cd "$examples" || exit 1

failed=0
# build <definition> <package name> [options]: the old package goes first, so that a failed build leaves none behind.
build() {
  entry=$1 package=$2
  shift 2
  echo
  echo "=== $package: $entry"
  rm -f "$out/$package" "$out/Uninstall $package"
  "$kompou" build "$entry" -o "$out/$package" "$@" || failed=$((failed + 1))
}

for name in hello full start-menu multi-folder desktop-app audio-plugin; do
  build "$name/installer.ts" "$name.msi" "$@"
done
rm -f "$out/localized-msi-en-US.msi" "$out/localized-msi-ja-JP.msi" "$out/localized-msi-de-DE.msi"
build localized-msi/installer.ts localized-msi.msi --culture=en-US,ja-JP,de-DE "$@"
for name in hello desktop-app audio-plugin localized-pkg; do
  build "$name/installer.ts" "$name.pkg" --target pkg
  build "$name/installer.ts" "$name.dmg" --target dmg
done
skipped=
if "$kompou" targets | grep '^deb ' | grep -q 'not in this build'; then
  skipped=" (no .deb and .rpm: this kompou is built without the experimental Linux targets)"
else
  for name in hello desktop-app audio-plugin; do
    build "$name/installer.ts" "$name.deb" --target deb
    build "$name/installer.ts" "$name.rpm" --target rpm
  done
fi
for definition in ui-showcase/*.ts; do
  name=$(basename "$definition" .ts)
  # Files starting with "_" are shared modules, not packages.
  case $name in _*) continue ;; esac
  build "$definition" "ui-$name.msi" "$@"
done

echo
[ "$failed" -eq 0 ] || fail "$failed package(s) failed"
echo "build-all: all packages are in $out$skipped"
