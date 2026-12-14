#!/bin/sh
# Installs the .pkg files of build-pkgs.sh with Apple's installer, on macOS (the macOS job of
# .github/workflows/macos-pkg.yml), and checks where the files went, their modes and owners, the choices
# and the scripts; then removes what it installed. Uses sudo for the packages of the whole computer.
#
#   tests/macos/ci/install-check.sh <folder of keys.pkg, plugin.pkg, per-user.pkg>
set -eu
pkgs=$1
tests=$(cd "$(dirname "$0")/../.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

fail() {
  echo "error: $*" >&2
  exit 1
}

# "<permissions> <owner>:<group>" of a path, as ls -l writes them.
expect_mode() {
  [ -e "$1" ] || fail "$1 was not installed"
  actual=$(stat -f '%Sp %Su:%Sg' "$1")
  [ "$actual" = "$2" ] || fail "$1: $actual, expected $2"
  echo "ok: $1 $actual"
}

expect_same() {
  cmp "$1" "$2" || fail "$1 is not $2"
}

expect_absent() {
  [ ! -e "$1" ] || fail "$1 was installed"
  echo "ok: no $1"
}

forget() {
  for id in "$@"; do
    sudo pkgutil --forget "$id" > /dev/null 2>&1 || true
  done
}

echo "== unsigned"
for p in keys plugin per-user; do
  # pkgutil fails on a package without a signature; the text says which it is.
  out=$(pkgutil --check-signature "$pkgs/$p.pkg" 2>&1 || true)
  echo "$out"
  echo "$out" | grep -q "no signature" || fail "$p.pkg: expected no signature"
done

echo "== keys.pkg: the whole computer, scripts before and after the files"
keys="/Library/Application Support/Keys macOS"
note=/private/tmp/kompou-keys-scripts.txt
sudo rm -rf "$keys" "$note"
forget com.example.kompou.keys.preinstall com.example.kompou.keys.main com.example.kompou.keys.postinstall
installer -pkginfo -pkg "$pkgs/keys.pkg"
installer -volinfo -pkg "$pkgs/keys.pkg"
sudo installer -pkg "$pkgs/keys.pkg" -target /
expect_mode "$keys" "drwxr-xr-x root:wheel"
expect_mode "$keys/hello.txt" "-rw-r--r-- root:wheel"
expect_same "$keys/hello.txt" "$tests/fixtures/hello.txt"
[ -e "$note" ] || fail "the scripts left no note in $note"
printf 'preinstall hello.txt absent\npostinstall hello.txt present\n' > "$work/note.txt"
diff -u "$work/note.txt" "$note" || fail "the scripts did not run before and after the files (- expected, + note)"
echo "ok: preinstall ran before the files, postinstall after them"
pkgutil --pkg-info com.example.kompou.keys.main
pkgutil --pkg-info com.example.kompou.keys.main | grep -q "^version: 1.2.3$" || fail "the receipt of keys.main is not version 1.2.3"
pkgutil --files com.example.kompou.keys.main | grep -qx "Library/Application Support/Keys macOS/hello.txt" ||
  fail "the receipt of keys.main does not list hello.txt"
sudo rm -rf "$keys" "$note"
forget com.example.kompou.keys.preinstall com.example.kompou.keys.main com.example.kompou.keys.postinstall

echo "== plugin.pkg: a choice per format, CLAP not selected"
plugins=/Library/Audio/Plug-Ins
remove_plugins() {
  sudo rm -rf "$plugins/VST3/Unit.vst3" "$plugins/Components/Unit.component" "$plugins/CLAP/Unit.clap"
  forget com.example.kompou.unitsynth.vst3 com.example.kompou.unitsynth.au com.example.kompou.unitsynth.clap
}
expect_bundle() { # <bundle> <the bundle in tests/macos/plugin>
  expect_mode "$1" "drwxr-xr-x root:wheel"
  expect_mode "$1/Contents/MacOS" "drwxr-xr-x root:wheel"
  expect_mode "$1/Contents/MacOS/Unit" "-rwxr-xr-x root:wheel"
  expect_mode "$1/Contents/Info.plist" "-rw-r--r-- root:wheel"
  expect_same "$1/Contents/MacOS/Unit" "$tests/macos/plugin/$2/Contents/MacOS/Unit"
  expect_same "$1/Contents/Info.plist" "$tests/macos/plugin/$2/Contents/Info.plist"
}
remove_plugins
installer -showChoicesXML -pkg "$pkgs/plugin.pkg" -target / > "$work/choices.plist"
plutil -p "$work/choices.plist"
sudo installer -pkg "$pkgs/plugin.pkg" -target /
expect_bundle "$plugins/VST3/Unit.vst3" Unit.vst3
expect_mode "$plugins/VST3/Unit.vst3/Contents/Resources/moduleinfo.json" "-rw-r--r-- root:wheel"
expect_bundle "$plugins/Components/Unit.component" Unit.component
expect_absent "$plugins/CLAP/Unit.clap"
remove_plugins

echo "== plugin.pkg: CLAP chosen, VST3 not"
cat > "$work/changes.plist" << 'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<array>
  <dict>
    <key>attributeSetting</key><integer>1</integer>
    <key>choiceAttribute</key><string>selected</string>
    <key>choiceIdentifier</key><string>com.example.kompou.unitsynth.clap</string>
  </dict>
  <dict>
    <key>attributeSetting</key><integer>0</integer>
    <key>choiceAttribute</key><string>selected</string>
    <key>choiceIdentifier</key><string>com.example.kompou.unitsynth.vst3</string>
  </dict>
</array>
</plist>
PLIST
sudo installer -pkg "$pkgs/plugin.pkg" -target / -applyChoiceChangesXML "$work/changes.plist"
expect_bundle "$plugins/CLAP/Unit.clap" Unit.clap
expect_bundle "$plugins/Components/Unit.component" Unit.component
expect_absent "$plugins/VST3/Unit.vst3"
remove_plugins

echo "== per-user.pkg: the home folder, without root"
home_folder="$HOME/Library/Application Support/Kompou Per User"
user=$(id -un)
rm -rf "$home_folder"
installer -pkg "$pkgs/per-user.pkg" -target CurrentUserHomeDirectory
# The user's files, whatever group the installer gives them.
[ -e "$home_folder/hello.txt" ] || fail "$home_folder/hello.txt was not installed"
actual=$(stat -f '%Sp %Su' "$home_folder/hello.txt")
[ "$actual" = "-rw-r--r-- $user" ] || fail "$home_folder/hello.txt: $actual, expected -rw-r--r-- $user"
echo "ok: $home_folder/hello.txt $(stat -f '%Sp %Su:%Sg' "$home_folder/hello.txt")"
expect_same "$home_folder/hello.txt" "$tests/fixtures/hello.txt"
expect_absent "/Library/Application Support/Kompou Per User"
pkgutil --volume "$HOME" --pkg-info com.example.kompou.peruser.main || true
rm -rf "$home_folder"
pkgutil --volume "$HOME" --forget com.example.kompou.peruser.main > /dev/null 2>&1 || true

echo "the packages in $pkgs install as expected"
