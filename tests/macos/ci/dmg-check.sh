#!/bin/sh
# Checks the .dmg files of build-pkgs.sh with Apple's tools, on macOS (the macOS job of
# .github/workflows/macos-pkg.yml): hdiutil verifies and mounts them, the volume holds the .pkg and the uninstaller of
# --target pkg (and the picture of the window, hidden), the .DS_Store says what the definition says (read by
# the Python packages ds_store and mac_alias, MIT, installed in a virtual environment and run here only), and
# installer installs the .pkg from the mounted volume, and the uninstaller there removes it. Uses sudo for that.
#
#   tests/macos/ci/dmg-check.sh <folder of build-pkgs.sh> <python with ds_store and mac_alias>
set -eu
dir=$(cd "$1" && pwd)
python=$2
tests=$(cd "$(dirname "$0")/../.." && pwd)
work=$(mktemp -d)
mnt="$work/mnt"
trap 'hdiutil detach "$mnt" > /dev/null 2>&1 || true; rm -rf "$work"' EXIT

fail() {
  echo "error: $*" >&2
  exit 1
}

# <dmg>: verified (its checksums) and mounted read-only at $mnt, without showing it in the Finder.
mount_image() {
  hdiutil verify "$1" || fail "hdiutil verify $1"
  hdiutil imageinfo "$1" | grep -E '^(Format|Partition Information|Checksum Type|Class Name)|Apple_HFS' || true
  mkdir -p "$mnt"
  hdiutil attach -readonly -nobrowse -noverify -mountpoint "$mnt" "$1" || fail "hdiutil attach $1"
  diskutil info "$mnt" | grep -E 'Volume Name|File System Personality|Volume Read-Only' || true
}

unmount_image() {
  hdiutil detach "$mnt" || fail "hdiutil detach $mnt"
}

# <.DS_Store> <name of the .pkg; the uninstaller is "Uninstall " and this> <x> <y> <x of the uninstaller> <width> <height> <icon size> <picture or "">
check_ds_store() {
  "$python" - "$@" << 'PY'
import sys
from ds_store import DSStore
from mac_alias import Alias

path, name, x, y, uninstaller_x, width, height, icon_size, picture = sys.argv[1:]
with DSStore.open(path, "r") as d:
    records = {(r.filename, r.code): r.value for r in d}
print(sorted(records))
def expect(ok, what):
    if not ok:
        sys.exit("error: .DS_Store: " + what)
for icon, at in ((name, x), ("Uninstall " + name, uninstaller_x)):
    expect(records[(icon, b"Iloc")] == (int(at), int(y)), "the icon of %s is at %r" % (icon, records[(icon, b"Iloc")]))
bounds = records[(".", b"bwsp")]["WindowBounds"]
expect(bounds.endswith("{%s, %s}}" % (width, height)), "the window is %s" % bounds)
view = records[(".", b"icvp")]
expect(view["iconSize"] == float(icon_size), "the icon size is %r" % view["iconSize"])
expect(records[(".", b"icvl")] in (b"icnv", (b"type", b"icnv")), "the window does not show icons")
if picture:
    expect(view["backgroundType"] == 2, "no picture in the window")
    alias = Alias.from_bytes(view["backgroundImageAlias"])
    print(alias)
    expect(alias.target.filename == picture, "the alias names %r" % alias.target.filename)
else:
    expect(view["backgroundType"] == 0, "a picture in the window")
print("ok: .DS_Store")
PY
}

echo "== keys.dmg"
mount_image "$dir/keys.dmg"
ls -laO "$mnt" "$mnt/.background"
cmp "$mnt/Keys macOS.pkg" "$dir/keys.pkg" || fail "the .pkg on the volume is not keys.pkg"
cmp "$mnt/Uninstall Keys macOS.pkg" "$dir/Uninstall keys.pkg" || fail "the uninstaller on the volume is not Uninstall keys.pkg"
cmp "$mnt/.background/kompou-icon.png" "$tests/../docs/images/logo/png/kompou-icon.png" || fail "the picture is not kompou-icon.png"
stat -f '%Sf' "$mnt/.background" | grep -q hidden || fail ".background is not hidden"
stat -f '%Sf' "$mnt/.DS_Store" | grep -q hidden || fail ".DS_Store is not hidden"
check_ds_store "$mnt/.DS_Store" "Keys macOS.pkg" 160 200 480 640 400 96 kompou-icon.png
# The .pkg installs from the mounted volume, and the uninstaller there removes it.
keys="/Library/Application Support/Keys macOS"
sudo rm -rf "$keys"
for id in com.example.kompou.keys.preinstall com.example.kompou.keys.main com.example.kompou.keys.postinstall; do
  sudo pkgutil --forget "$id" > /dev/null 2>&1 || true
done
sudo installer -pkg "$mnt/Keys macOS.pkg" -target /
cmp "$keys/hello.txt" "$tests/fixtures/hello.txt" || fail "keys.dmg: hello.txt was not installed"
sudo installer -pkg "$mnt/Uninstall Keys macOS.pkg" -target / || fail "keys.dmg: the uninstaller fails"
[ ! -e "$keys" ] || fail "keys.dmg: the uninstaller leaves $keys"
if pkgutil --pkgs | grep '^com\.example\.kompou\.keys\.'; then fail "keys.dmg: the uninstaller leaves receipts"; fi
sudo rm -rf "$keys" /private/tmp/kompou-keys-scripts.txt
for id in com.example.kompou.keys.preinstall com.example.kompou.keys.main com.example.kompou.keys.postinstall; do
  sudo pkgutil --forget "$id" > /dev/null 2>&1 || true
done
unmount_image

echo "== plugin.dmg"
mount_image "$dir/plugin.dmg"
ls -laO "$mnt"
cmp "$mnt/Kompou Unit Synth.pkg" "$dir/plugin.pkg" || fail "the .pkg on the volume is not plugin.pkg"
cmp "$mnt/Uninstall Kompou Unit Synth.pkg" "$dir/Uninstall plugin.pkg" || fail "the uninstaller on the volume is not Uninstall plugin.pkg"
[ ! -e "$mnt/.background" ] || fail "plugin.dmg has a picture"
check_ds_store "$mnt/.DS_Store" "Kompou Unit Synth.pkg" 160 200 480 640 400 128 ""
unmount_image
echo "ok: the disk images"
