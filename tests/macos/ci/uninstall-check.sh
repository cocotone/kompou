#!/bin/sh
# Installs packages of build-pkgs.sh with Apple's installer and removes them with the uninstallers that kompou wrote
# next to them (docs/macos.md#uninstalling), on macOS (the macOS job of .github/workflows/macos-pkg.yml): what goes,
# what stays, the receipts, and what happens when a step fails. Uses sudo for the packages of the whole computer.
#
#   tests/macos/ci/uninstall-check.sh <folder of build-pkgs.sh>
set -eu
pkgs=$1
support="/Library/Application Support"
plugins=/Library/Audio/Plug-Ins
fails_note=/private/tmp/kompou-uninstall-fails

fail() {
  echo "error: $*" >&2
  exit 1
}
expect_there() {
  for f in "$@"; do [ -e "$f" ] || fail "$f is gone"; done
  echo "ok: there: $*"
}
expect_gone() {
  for f in "$@"; do
    if [ -e "$f" ] || [ -L "$f" ]; then fail "$f is left over"; fi
  done
  echo "ok: gone: $*"
}
# <regular expression> [<pkgutil option>...]: no receipt of these packages, nor of their uninstaller and scripts.
expect_no_receipts() {
  ids=$1
  shift
  left=$(pkgutil "$@" --pkgs | grep -E "^com\.example\.kompou\.$ids\." || true)
  [ -z "$left" ] || fail "receipts are left over: $left"
  echo "ok: no receipts of com.example.kompou.$ids"
}
install() { sudo installer -pkg "$pkgs/$1.pkg" -target / > /dev/null || fail "$1.pkg does not install"; }
uninstall() {
  sudo installer -pkg "$pkgs/Uninstall $1.pkg" -target / || fail "Uninstall $1.pkg fails"
}
uninstall_fails() {
  if sudo installer -pkg "$pkgs/Uninstall $1.pkg" -target /; then fail "Uninstall $1.pkg does not fail"; fi
  echo "ok: Uninstall $1.pkg fails"
}

echo "== nothing installed"
sudo rm -f "$fails_note"
uninstall keys
expect_no_receipts keys

echo "== keys: the script of the product runs before the files are deleted"
install keys
uninstall keys
[ "$(cat /private/tmp/kompou-keys-uninstall.txt)" = "uninstall hello.txt present" ] || fail "the script did not run before the files were deleted"
sudo rm -f /private/tmp/kompou-keys-uninstall.txt
expect_gone "$support/Keys macOS" /private/tmp/kompou-keys-scripts.txt
expect_no_receipts keys

echo "== plugin: some of the features, and the folders of macOS"
install plugin
expect_there "$plugins/VST3/Unit.vst3" "$plugins/Components/Unit.component"
uninstall plugin
expect_gone "$plugins/VST3/Unit.vst3" "$plugins/Components/Unit.component"
expect_there "$plugins/VST3" "$plugins/Components"
expect_no_receipts unitsynth

echo "== plugin: folders that the user moved, with a symbolic link in their place"
moved=$(mktemp -d)
install plugin
sudo mv "$plugins/Components/Unit.component" "$moved/Unit.component"
sudo ln -s "$moved/Unit.component" "$plugins/Components/Unit.component"
sudo mv "$plugins/VST3" "$moved/VST3"
sudo ln -s "$moved/VST3" "$plugins/VST3"
uninstall plugin
expect_gone "$moved/VST3/Unit.vst3" "$moved/Unit.component/Contents/Info.plist"
[ -L "$plugins/VST3" ] || fail "the link $plugins/VST3 is gone"
echo "ok: the files behind the links are gone, and the link of the folder of macOS is there"
sudo rm "$plugins/VST3" "$plugins/Components/Unit.component"
sudo mv "$moved/VST3" "$plugins/VST3"
sudo rm -rf "$moved"
expect_no_receipts unitsynth

echo "== upgrade: the uninstaller of 1.1 for 1.0, and a file of the user's"
install upgrade-1.0
uninstall upgrade-1.1
expect_gone "$support/Kompou Upgrade" "$plugins/VST3/Upgrade.vst3"
install upgrade-1.0
install upgrade-1.1
echo "the user's" | sudo tee "$support/Kompou Upgrade/user.txt" > /dev/null
uninstall upgrade-1.1
expect_gone "$support/Kompou Upgrade/changed.txt" "$support/Kompou Upgrade/added.txt" "$plugins/VST3/Upgrade.vst3"
expect_there "$support/Kompou Upgrade/user.txt"
sudo rm -rf "$support/Kompou Upgrade"
expect_no_receipts upgrade

echo "== framework: symbolic links, and what one points to now that is not the product's"
install framework-1.1
sudo mkdir "$support/Kompou Kept"
echo "the user's" | sudo tee "$support/Kompou Kept/user.txt" > /dev/null
sudo ln -sfn "$support/Kompou Kept" "$plugins/VST3/Framework.vst3/Contents/Resources/Presets"
uninstall framework-1.1
expect_gone "$plugins/VST3/Framework.vst3"
expect_there "$support/Kompou Kept/user.txt"
expect_no_receipts framework
sudo rm -rf "$support/Kompou Kept"

echo "== languages: a package in several languages"
install languages
expect_there "$support/Kompou Languages Example/languages.txt" "$support/Kompou Languages Example/samples/ja.txt"
uninstall languages
expect_gone "$support/Kompou Languages Example"
expect_no_receipts languages

echo "== uninstall-a: an app, a daemon, two agents, and a file that uninstall-b has too"
folder="$support/Kompou Uninstall"
daemon=system/com.example.kompou.uninstall.daemon-job
uid=$(stat -f %u /dev/console)
agents="gui/$uid/com.example.kompou.uninstall.agent-job user/$uid/com.example.kompou.uninstall.background-job"
install uninstall-a
install uninstall-b
sudo launchctl print "$daemon" > /dev/null || fail "the daemon does not run"
if [ "$uid" = 0 ]; then
  echo "nobody is logged in: the agents are not checked"
  agents=""
fi
for job in $agents; do sudo launchctl print "$job" > /dev/null || fail "$job does not run"; done
expect_there "$folder/a.txt" "$folder/プリセット é 'a'.txt" "$folder/cache.txt" "/Applications/Kompou Uninstall.app/Contents/MacOS/Unit"

# The script of the product fails: nothing is deleted.
touch "$fails_note"
uninstall_fails uninstall-a
rm -f "$fails_note"
expect_there "$folder/a.txt" "$folder/cache.txt" "/Applications/Kompou Uninstall.app/Contents/MacOS/Unit"
pkgutil --pkg-info com.example.kompou.uninstall-a.main > /dev/null || fail "the receipt is gone"

# A file that cannot be deleted (schg: rm -f of root clears uchg): the receipt stays, and the uninstaller runs again.
sudo chflags schg "$folder/a.txt"
uninstall_fails uninstall-a
expect_there "$folder/a.txt"
pkgutil --pkg-info com.example.kompou.uninstall-a.main > /dev/null || fail "the receipt is gone"
sudo chflags noschg "$folder/a.txt"
uninstall uninstall-a
expect_gone "$folder/a.txt" "$folder/プリセット é 'a'.txt" "$folder/cache.txt" "/Applications/Kompou Uninstall.app" \
  /Library/LaunchDaemons/com.example.kompou.uninstall.daemon.plist /Library/LaunchAgents/com.example.kompou.uninstall.agent.plist \
  /Library/LaunchAgents/com.example.kompou.uninstall.background.plist
for job in "$daemon" $agents; do
  if sudo launchctl print "$job" > /dev/null 2>&1; then fail "$job still runs"; fi
  echo "ok: stopped: $job"
done
expect_no_receipts uninstall-a
expect_there "$folder/shared.txt" "$folder/b.txt" /Library/LaunchDaemons /Library/LaunchAgents
uninstall uninstall-b
expect_gone "$folder"
expect_no_receipts uninstall-b

# The packages of other tools, as pkgbuild makes them: their receipts list the files relative to a location.
made=$(mktemp -d)
mkdir -p "$made/b/Presets" "$made/other/Presets"
echo old > "$made/b/old.txt"
echo other > "$made/other/shared.txt"
other=com.example.kompou.uninstall-other
pkgbuild --quiet --root "$made/b" --identifier com.example.kompou.uninstall-b.main --version 0.9 --install-location "$folder" "$made/b.pkg"
pkgbuild --quiet --root "$made/other" --identifier "$other" --version 1.0 --install-location "$folder" "$made/other.pkg"

echo "== uninstall-b: a release that pkgbuild made, with a location"
sudo installer -pkg "$made/b.pkg" -target / > /dev/null
expect_there "$folder/old.txt"
pkgutil --pkg-info com.example.kompou.uninstall-b.main | grep -q '^location: .*Kompou Uninstall' || fail "the receipt has no location"
uninstall uninstall-b
expect_gone "$folder"
expect_no_receipts uninstall-b

echo "== uninstall-b: a folder of a user, who put a symbolic link in place of one below it"
open="/Users/Shared/Kompou Open"
kept="$support/Kompou Kept"
mkdir "$made/open" "$made/open/Presets" "$made/open/Samples"
for f in old.txt Presets/p.txt Samples/s.txt; do echo old > "$made/open/$f"; done
pkgbuild --quiet --root "$made/open" --identifier com.example.kompou.uninstall-b.main --version 0.8 --install-location "$open" "$made/open.pkg"
sudo installer -pkg "$made/open.pkg" -target / > /dev/null
expect_there "$open/Presets/p.txt" "$open/Samples/s.txt"
sudo mkdir "$kept"
echo "not the product's" | sudo tee "$kept/p.txt" > /dev/null
# All of it: before macOS 26, a user cannot rename a folder of root, also in a folder of their own.
sudo chown -R "$(id -un)" "$open"
mv "$open/Presets" "$open/Moved"
ln -s "$kept" "$open/Presets"
uninstall uninstall-b
expect_gone "$open/old.txt" "$open/Samples"
expect_there "$kept/p.txt" "$open/Moved/p.txt"
expect_no_receipts uninstall-b
sudo rm -rf "$open" "$kept"

echo "== uninstall-b: an empty folder that another package has too"
sudo installer -pkg "$made/b.pkg" -target / > /dev/null
sudo installer -pkg "$made/other.pkg" -target / > /dev/null
uninstall uninstall-b
expect_gone "$folder/old.txt"
expect_there "$folder/Presets" "$folder/shared.txt"
expect_no_receipts uninstall-b

echo "== uninstall-b: the receipt of another package is damaged"
install uninstall-b
sudo installer -pkg "$made/other.pkg" -target / > /dev/null
# An empty .bom: pkgutil still lists the package, but none of its files. (Without the .bom, it does not list the package.)
bom=/private/var/db/receipts/$other.bom
sudo cp "$bom" "$made/other.bom"
sudo truncate -s 0 "$bom"
pkgutil --pkgs | grep -x "$other" > /dev/null || fail "pkgutil does not list the damaged receipt"
[ -z "$(pkgutil --files "$other" 2> /dev/null)" ] || fail "pkgutil reads the damaged receipt"
uninstall_fails uninstall-b
expect_there "$folder/b.txt" "$folder/shared.txt"
pkgutil --pkg-info com.example.kompou.uninstall-b.main > /dev/null || fail "the receipt is gone"
sudo cp "$made/other.bom" "$bom"
uninstall uninstall-b
expect_gone "$folder/b.txt"
expect_there "$folder/shared.txt"
expect_no_receipts uninstall-b
sudo pkgutil --forget "$other" > /dev/null
sudo rm -rf "$folder" "$made"

echo "== per-user: the home folder, without root"
home_folder="$HOME/Library/Application Support/Kompou Per User"
installer -pkg "$pkgs/per-user.pkg" -target CurrentUserHomeDirectory > /dev/null
expect_there "$home_folder/hello.txt"
installer -pkg "$pkgs/Uninstall per-user.pkg" -target CurrentUserHomeDirectory
expect_gone "$home_folder"
expect_there "$HOME/Library/Application Support"
expect_no_receipts peruser --volume "$HOME"

# For the computer or the home folder: the uninstaller says where the product is, and removes it from the destination only.
echo "== features: a package for the computer or the home folder"
features="$support/Kompou Features"
home_features="$HOME$features"
install_home() { installer -pkg "$pkgs/$1.pkg" -target CurrentUserHomeDirectory || fail "$1.pkg does not install into the home folder"; }
install_home features-1.1 > /dev/null
expect_there "$home_features/Host.txt"
if out=$(sudo installer -pkg "$pkgs/Uninstall features-1.1.pkg" -target / 2>&1); then fail "nothing was removed for the computer, without an error"; fi
echo "$out"
echo "$out" | grep -q 'is installed in your home folder only' || fail "the uninstaller does not say where the product is"
expect_there "$home_features/Host.txt"
install features-1.1
out=$(install_home "Uninstall features-1.1" 2>&1)
echo "$out"
echo "$out" | grep -q 'for all users of this computer and in your home folder' || fail "the uninstaller does not say that the product is in both"
expect_gone "$home_features"
expect_no_receipts features --volume "$HOME"
expect_there "$features/Host.txt"
out=$(sudo installer -pkg "$pkgs/Uninstall features-1.1.pkg" -target / 2>&1)
echo "$out"
if echo "$out" | grep -q 'Warning'; then fail "a warning about a product that is for the computer only"; fi
expect_gone "$features"
expect_no_receipts features
uninstall features-1.1

echo "the uninstallers in $pkgs work as expected"
