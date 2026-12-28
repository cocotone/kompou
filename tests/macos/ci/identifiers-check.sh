#!/bin/sh
# Installs identifiers.pkg of build-pkgs.sh with Apple's installer over a release that pkgbuild and productbuild made, whose
# packages macos.pkg.packageIdentifiers names (tests/macos/identifiers.ts), and removes it with its uninstaller: what is
# selected, the files and the receipts. The other tool's packages are installed to the folder of the product, those of Kompou
# to "/". Uses sudo; install-check.sh runs it.
#
#   tests/macos/ci/identifiers-check.sh <folder of build-pkgs.sh>
set -eu
pkgs=$1
tests=$(cd "$(dirname "$0")/../.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
folder="/Library/Application Support/Kompou Identifiers"
tool=com.example.Other_Tool
default=com.example.kompou.identifiers

fail() {
  echo "error: $*" >&2
  exit 1
}
remove() {
  sudo rm -rf "$folder"
  for id in $tool.Main.pkg $tool.Optional.pkg "Other Tool Presets" $default.main $default.sounds $default.optional $default.new $default.presets; do
    sudo pkgutil --forget "$id" > /dev/null 2>&1 || true
  done
}
# <"<file> <old | new>" or "<receipt> <version>">...: these files and receipts, and no others.
expect() {
  if [ $# = 0 ]; then : > "$work/expected.txt"; else printf '%s\n' "$@" | LC_ALL=C sort > "$work/expected.txt"; fi
  {
    pkgutil --pkgs | grep -E "^($tool|Other Tool|$default)" | while IFS= read -r id; do
      echo "$id $(pkgutil --pkg-info "$id" | sed -n 's/^version: //p')"
    done
    if [ -d "$folder" ]; then
      (cd "$folder" && find . -type f | sed 's|^\./||') | while IFS= read -r f; do
        if cmp -s "$folder/$f" "$tests/macos/upgrade/1.1/folder/changed.txt"; then echo "$f new"; else echo "$f $(cat "$folder/$f")"; fi
      done
    fi
  } | LC_ALL=C sort > "$work/found.txt"
  diff -u "$work/expected.txt" "$work/found.txt" || fail "not what was expected (- expected, + found)"
  echo "ok: ${*:-nothing is left}"
}
# <version> <name of a component package>...: the release of the other tool, with these parts.
other_tool() {
  version=$1
  shift
  rm -rf "$work/parts"
  mkdir "$work/parts"
  for part in "$@"; do
    rm -rf "$work/root"
    mkdir "$work/root"
    case $part in
      Main) id=$tool.Main.pkg; echo old > "$work/root/main.txt"; echo old > "$work/root/dropped.txt" ;;
      Optional) id=$tool.Optional.pkg; echo old > "$work/root/optional.txt" ;;
      Presets) id="Other Tool Presets"; echo old > "$work/root/presets.txt" ;;
    esac
    pkgbuild --quiet --root "$work/root" --identifier "$id" --version "$version" --install-location "$folder" "$work/parts/$part.pkg"
    sudo installer -pkg "$work/parts/$part.pkg" -target / > /dev/null
  done
}
install() { sudo installer -pkg "$pkgs/identifiers.pkg" -target / "$@"; }

echo "== identifiers.pkg over a release of another tool, without its Optional"
remove
other_tool 1.5 Main Presets
expect "main.txt old" "dropped.txt old" "presets.txt old" "$tool.Main.pkg 1.5" "Other Tool Presets 1.5"
install
expect "main.txt new" "sounds.txt new" "$tool.Main.pkg 2.0.0" "$default.sounds 2.0.0"

echo "== the same again, with Sounds cleared"
cat > "$work/choices.plist" << END
<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><array><dict>
<key>choiceIdentifier</key><string>$default.sounds</string><key>choiceAttribute</key><string>selected</string><key>attributeSetting</key><integer>0</integer>
</dict></array></plist>
END
install -applyChoiceChangesXML "$work/choices.plist"
expect "main.txt new" "$tool.Main.pkg 2.0.0"

echo "== the choices of features with the identifiers of another tool have the ids of Kompou"
sed "s/$default\.sounds/$default.main/" "$work/choices.plist" > "$work/main.plist"
install -applyChoiceChangesXML "$work/main.plist"
expect

echo "== identifiers.pkg over a newer release of the other tool: refused"
other_tool 3.0 Optional
if out=$(install 2>&1); then fail "the older package was installed: $out"; fi
echo "$out" | grep -qF "A newer version of Kompou Identifiers is already installed." || fail "$out"
expect "optional.txt old" "$tool.Optional.pkg 3.0"
remove

echo "== a first installation, and the uninstaller"
install
expect "main.txt new" "sounds.txt new" "optional.txt new" "new.txt new" "$tool.Main.pkg 2.0.0" "$tool.Optional.pkg 2.0.0" \
  "$default.sounds 2.0.0" "$default.new 2.0.0"
sudo installer -pkg "$pkgs/Uninstall identifiers.pkg" -target /
[ ! -e "$folder" ] || fail "$folder is left"
expect

echo "== the uninstaller for the release of the other tool"
other_tool 1.5 Main Optional Presets
sudo installer -pkg "$pkgs/Uninstall identifiers.pkg" -target /
[ ! -e "$folder" ] || fail "$folder is left"
expect
