#!/bin/sh
# Checks the packages of sign-pkgs.sh with Apple's tools, on macOS (the macOS job of
# .github/workflows/macos-pkg.yml): pkgutil and spctl on the .pkg, stapler when it is notarized, and
# codesign on the bundles it installs (the hardened runtime, the certificate or the ad hoc signature);
# codesign, spctl and stapler on the .dmg, and pkgutil on the .pkg inside it; then removes what it
# installed. Uses sudo to install for the whole computer.
#
#   tests/macos/ci/signature-check.sh <out folder of sign-pkgs.sh>
set -eu
dir=$1
kind=$(cat "$dir/kind")
plugins=/Library/Audio/Plug-Ins

fail() {
  echo "error: $*" >&2
  exit 1
}

remove_plugins() {
  sudo rm -rf "$plugins/VST3/Unit.vst3" "$plugins/Components/Unit.component" "$plugins/CLAP/Unit.clap"
  for id in com.example.kompou.unitsynth.vst3 com.example.kompou.unitsynth.au com.example.kompou.unitsynth.clap; do
    sudo pkgutil --forget "$id" > /dev/null 2>&1 || true
  done
}

# <bundle> <adhoc | certificate>
check_bundle() {
  details=$(codesign --display --verbose=4 "$1" 2>&1) || fail "codesign cannot read $1: $details"
  echo "$details"
  echo "$details" | grep -q 'flags=0x10000(runtime)' || fail "$1: not signed with the hardened runtime"
  if [ "$2" = adhoc ]; then
    echo "$details" | grep -q 'Signature=adhoc' || fail "$1: not signed ad hoc"
  else
    echo "$details" | grep -q 'Authority=' || fail "$1: no certificate"
    echo "$details" | grep -q 'Signature=adhoc' && fail "$1: signed ad hoc"
  fi
  if verify=$(codesign --verify --strict --verbose=2 "$1" 2>&1); then
    echo "$verify"
  elif [ "$kind" = self-signed ] && [ "$2" = certificate ] && echo "$verify" | grep -q 'CSSMERR_TP_NOT_TRUSTED'; then
    # The digests are right; only the certificate is not one that macOS trusts.
    echo "$verify (a self-signed certificate)"
  else
    fail "codesign --verify $1: $verify"
  fi
}

echo "== signed/plugin.pkg ($kind)"
pkg="$dir/signed/plugin.pkg"
out=$(pkgutil --check-signature "$pkg" 2>&1 || true)
echo "$out"
echo "$out" | grep -q 'Status: signed' || fail "plugin.pkg is not signed"
# Gatekeeper accepts a downloaded package only when it is notarized.
if out=$(spctl --assess --type install -vv "$pkg" 2>&1); then accepted=yes; else accepted=no; fi
echo "$out"
if [ "$kind" = notarized ]; then
  [ "$accepted" = yes ] || fail "spctl rejects the notarized package"
  echo "$out" | grep -q 'Notarized Developer ID' || fail "spctl does not see the notarization"
  xcrun stapler validate "$pkg"
else
  [ "$accepted" = no ] || fail "spctl accepts a package that is not notarized"
fi
remove_plugins
if [ "$kind" = self-signed ]; then
  sudo installer -allowUntrusted -pkg "$pkg" -target /
else
  sudo installer -pkg "$pkg" -target /
fi
check_bundle "$plugins/VST3/Unit.vst3" certificate
check_bundle "$plugins/Components/Unit.component" certificate
[ -e "$plugins/VST3/Unit.vst3/Contents/_CodeSignature/CodeResources" ] || fail "no CodeResources was installed"
remove_plugins

echo "== signed/plugin.dmg ($kind)"
dmg="$dir/signed/plugin.dmg"
hdiutil verify "$dmg"
details=$(codesign --display --verbose=4 "$dmg" 2>&1) || fail "codesign cannot read plugin.dmg: $details"
echo "$details"
echo "$details" | grep -q 'Authority=' || fail "plugin.dmg: no certificate"
if verify=$(codesign --verify --verbose=2 "$dmg" 2>&1); then
  echo "$verify"
elif [ "$kind" = self-signed ] && echo "$verify" | grep -q 'CSSMERR_TP_NOT_TRUSTED'; then
  echo "$verify (a self-signed certificate)"
else
  fail "codesign --verify plugin.dmg: $verify"
fi
# Gatekeeper opens a downloaded disk image only when it is notarized.
if out=$(spctl --assess --type open --context context:primary-signature -vv "$dmg" 2>&1); then accepted=yes; else accepted=no; fi
echo "$out"
if [ "$kind" = notarized ]; then
  [ "$accepted" = yes ] || fail "spctl rejects the notarized disk image"
  xcrun stapler validate "$dmg"
else
  [ "$accepted" = no ] || fail "spctl accepts a disk image that is not notarized"
fi
mnt=$(mktemp -d)
hdiutil attach -readonly -nobrowse -mountpoint "$mnt" "$dmg"
out=$(pkgutil --check-signature "$mnt/Kompou Unit Synth.pkg" 2>&1 || true)
echo "$out"
hdiutil detach "$mnt"
echo "$out" | grep -q 'Status: signed' || fail "the .pkg in plugin.dmg is not signed"

echo "== adhoc/plugin.pkg"
pkg="$dir/adhoc/plugin.pkg"
out=$(pkgutil --check-signature "$pkg" 2>&1 || true)
echo "$out"
echo "$out" | grep -q 'no signature' || fail "the ad hoc build has a signed .pkg"
sudo installer -pkg "$pkg" -target /
check_bundle "$plugins/VST3/Unit.vst3" adhoc
check_bundle "$plugins/Components/Unit.component" adhoc
remove_plugins
echo "ok: the signatures"
