#!/bin/sh
# Reads the .dmg files of build-pkgs.sh with readers that are not kompou's, on Linux (the linux job of
# .github/workflows/macos-pkg.yml): 7-Zip tests the UDIF image (the checksums of the data and of the
# partition) and unpacks the HFS+ volume, fsck.hfsplus of hfsprogs checks the volume (catalog, extents,
# bitmap, volume header), and the .pkg and the uninstaller on the volume must be those of --target pkg. 7-Zip (LGPL-2.1) and
# hfsprogs (APSL-2.0) are installed from Ubuntu and run here only.
#
#   tests/macos/ci/check-dmgs.sh <folder of build-pkgs.sh>
set -eu
dir=$(cd "$1" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

fail() {
  echo "error: $*" >&2
  exit 1
}

# 7zz is the 7-Zip of the 7zip package; 7z may be an older p7zip.
sevenzip=$(command -v 7zz || command -v 7z) || fail "7-Zip is not installed"
"$sevenzip" i | head -n 3

# <dmg> <volume name> <package to compare> [picture]
check() {
  echo "== $(basename "$1")"
  "$sevenzip" t -tdmg "$1"
  mkdir -p "$work/$2/raw" "$work/$2/files"
  "$sevenzip" e -tdmg -o"$work/$2/raw" "$1" > /dev/null
  raw=$(find "$work/$2/raw" -type f | head -n 1)
  [ -n "$raw" ] || fail "$1: 7-Zip found no partition"
  fsck.hfsplus -fn "$raw" || fail "$1: fsck.hfsplus found errors"
  "$sevenzip" l "$raw"
  "$sevenzip" x -o"$work/$2/files" "$raw" > /dev/null
  cmp "$work/$2/files/$2/$2.pkg" "$3" || fail "$1: the .pkg on the volume is not $3"
  uninstaller="$(dirname "$3")/Uninstall $(basename "$3")"
  cmp "$work/$2/files/$2/Uninstall $2.pkg" "$uninstaller" || fail "$1: the uninstaller on the volume is not $uninstaller"
  [ -f "$work/$2/files/$2/.DS_Store" ] || fail "$1: no .DS_Store"
  if [ -n "$4" ]; then
    [ -f "$work/$2/files/$2/.background/$4" ] || fail "$1: no .background/$4"
  fi
  echo "ok: $(basename "$1")"
}

check "$dir/keys.dmg" "Keys macOS" "$dir/keys.pkg" kompou-icon.png
check "$dir/plugin.dmg" "Kompou Unit Synth" "$dir/plugin.pkg" ""
