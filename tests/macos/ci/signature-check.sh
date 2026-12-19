#!/bin/sh
# Checks the packages of sign-pkgs.sh with Apple's tools, on macOS (the macOS job of
# .github/workflows/macos-pkg.yml): pkgutil and spctl on the .pkg, stapler when it is notarized, and
# codesign on the bundles it installs (the hardened runtime, the certificate or the ad hoc signature, the entitlement of an app);
# the same on the uninstaller next to it, which then removes what the package installed;
# codesign, spctl and stapler on the .dmg, and pkgutil on the packages inside it. A self-signed .pkg installs with its certificate trusted by the computer, which stays
# trusted: run this on a machine that is thrown away after (the runner, the Tart VM of
# tests/macos/local). Uses sudo to install for the whole computer and to trust the certificate.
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

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# <.pkg>: the certificate of its signature (a self-signed one), trusted by the computer. installer
# -allowUntrusted lets the product archive through, but installd verifies each component package again
# before it installs, and refuses a certificate that macOS does not trust (CSSMERR_TP_NOT_TRUSTED).
# Gatekeeper (spctl) still rejects the package: it accepts only certificates of Apple's. The trust is not
# taken back: security remove-trusted-cert waits for a user to allow it, without end, even as root. It is
# a throwaway certificate whose key sign-pkgs.sh deleted, so nothing more can be signed with it.
trust_installer_certificate() {
  xar --dump-toc="$work/toc.xml" -f "$1" > /dev/null || fail "xar cannot read the table of contents of $1"
  python3 - "$work/toc.xml" "$work/installer.cer" "$work/installer.sha1" << 'PY' || fail "no certificate in the signature of $1"
import base64, hashlib, re, sys

toc = open(sys.argv[1], encoding="utf-8").read()
signature = re.search(r"<signature\b.*?</signature>", toc, re.S)
certificates = re.findall(r"<X509Certificate>(.*?)</X509Certificate>", signature.group(0) if signature else "", re.S)
if not certificates:
    sys.exit("error: the table of contents has no signature with a certificate")
der = base64.b64decode("".join(certificates[0].split()))
open(sys.argv[2], "wb").write(der)
open(sys.argv[3], "w").write(hashlib.sha1(der).hexdigest().upper())
PY
  # The trust settings of the computer, changed as root. (The rule com.apple.trust-settings.admin cannot be
  # set to allow it instead, even with sudo: errAuthorizationDenied.) For every policy: trusted for
  # the basic X.509 policy, the package installs; the package signing policy (-p pkgSign) pins Apple's
  # certificate authority, so that no other certificate passes it ("Certificate authority pinning mismatch").
  sudo security add-trusted-cert -d -r trustRoot -k /Library/Keychains/System.keychain "$work/installer.cer" \
    || fail "the certificate of $1 cannot be trusted"
  echo "trusted: $(cat "$work/installer.sha1")"
  # What macOS now makes of it, for the log when installer still refuses the package.
  for policy in basic pkgSign; do
    security verify-cert -c "$work/installer.cer" -p "$policy" -L 2>&1 | sed "s/^/verify-cert -p $policy: /" || true
  done
  pkgutil --check-signature "$1" 2>&1 | sed -n '1,3p' || true
}

remove_plugins() {
  sudo rm -rf "$plugins/VST3/Unit.vst3" "$plugins/Components/Unit.component" "$plugins/CLAP/Unit.clap"
  for id in com.example.kompou.unitsynth.vst3 com.example.kompou.unitsynth.au com.example.kompou.unitsynth.clap; do
    sudo pkgutil --forget "$id" > /dev/null 2>&1 || true
  done
}

# <.pkg>: signed, and accepted by Gatekeeper only when it is notarized (a downloaded package has to be).
check_signed_pkg() {
  name=$(basename "$1")
  out=$(pkgutil --check-signature "$1" 2>&1 || true)
  echo "$out"
  echo "$out" | grep -q 'Status: signed' || fail "$name is not signed"
  if out=$(spctl --assess --type install -vv "$1" 2>&1); then accepted=yes; else accepted=no; fi
  echo "$out"
  if [ "$kind" = notarized ]; then
    [ "$accepted" = yes ] || fail "spctl rejects the notarized $name"
    echo "$out" | grep -q 'Notarized Developer ID' || fail "spctl does not see the notarization of $name"
    xcrun stapler validate "$1"
  else
    [ "$accepted" = no ] || fail "spctl accepts $name, which is not notarized"
  fi
}

# <uninstaller> [<option of installer>]: removes the bundles that the package before it installed, and their receipts.
uninstall_plugins() {
  uninstaller=$1
  shift
  [ -e "$plugins/VST3/Unit.vst3" ] && [ -e "$plugins/Components/Unit.component" ] || fail "nothing to uninstall"
  sudo installer "$@" -pkg "$uninstaller" -target / || fail "$(basename "$uninstaller") fails"
  for f in "$plugins/VST3/Unit.vst3" "$plugins/Components/Unit.component"; do
    [ ! -e "$f" ] || fail "$(basename "$uninstaller") leaves $f"
  done
  left=$(pkgutil --pkgs | grep '^com\.example\.kompou\.unitsynth\.' || true)
  [ -z "$left" ] || fail "$(basename "$uninstaller") leaves receipts: $left"
  echo "ok: $(basename "$uninstaller") removed the plug-ins"
}

# <bundle> <adhoc | certificate>
check_bundle() {
  details=$(codesign --display --verbose=4 "$1" 2>&1) || fail "codesign cannot read $1: $details"
  echo "$details"
  # flags=0x10000(runtime), or flags=0x10002(adhoc,runtime) for an ad hoc signature.
  echo "$details" | grep -Eq 'flags=0x[0-9a-f]+\([^)]*runtime' || fail "$1: not signed with the hardened runtime"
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
check_signed_pkg "$pkg"
remove_plugins
if [ "$kind" = self-signed ]; then
  trust_installer_certificate "$pkg"
  sudo installer -allowUntrusted -pkg "$pkg" -target /
else
  sudo installer -pkg "$pkg" -target /
fi
check_bundle "$plugins/VST3/Unit.vst3" certificate
check_bundle "$plugins/Components/Unit.component" certificate
[ -e "$plugins/VST3/Unit.vst3/Contents/_CodeSignature/CodeResources" ] || fail "no CodeResources was installed"

echo "== signed/Uninstall plugin.pkg ($kind)"
pkg="$dir/signed/Uninstall plugin.pkg"
check_signed_pkg "$pkg"
# Self-signed: with the certificate of plugin.pkg, which the computer trusts now.
if [ "$kind" = self-signed ]; then uninstall_plugins "$pkg" -allowUntrusted; else uninstall_plugins "$pkg"; fi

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
uninstaller=$(pkgutil --check-signature "$mnt/Uninstall Kompou Unit Synth.pkg" 2>&1 || true)
echo "$uninstaller"
hdiutil detach "$mnt"
echo "$out" | grep -q 'Status: signed' || fail "the .pkg in plugin.dmg is not signed"
echo "$uninstaller" | grep -q 'Status: signed' || fail "the uninstaller in plugin.dmg is not signed"

echo "== adhoc/plugin.pkg"
pkg="$dir/adhoc/plugin.pkg"
out=$(pkgutil --check-signature "$pkg" 2>&1 || true)
echo "$out"
echo "$out" | grep -q 'no signature' || fail "the ad hoc build has a signed .pkg"
sudo installer -pkg "$pkg" -target /
check_bundle "$plugins/VST3/Unit.vst3" adhoc
check_bundle "$plugins/Components/Unit.component" adhoc

echo "== adhoc/Uninstall plugin.pkg"
pkg="$dir/adhoc/Uninstall plugin.pkg"
out=$(pkgutil --check-signature "$pkg" 2>&1 || true)
echo "$out"
echo "$out" | grep -q 'no signature' || fail "the ad hoc build has a signed uninstaller"
uninstall_plugins "$pkg"

# <app>: Entitled.app still has its entitlement, for both CPUs, and runs.
check_entitlement() {
  for arch in arm64 x86_64; do
    entitlements=$(codesign --display --arch "$arch" --entitlements - --xml "$1" 2>/dev/null) || fail "codesign cannot read $1 ($arch)"
    echo "$entitlements" | grep -q '<key>com.apple.security.device.audio-input</key>' || fail "$1 ($arch) lost its entitlement"
  done
  "$1/Contents/MacOS/Entitled" || fail "$1 does not run"
  echo "ok: $(basename "$1") has its entitlement"
}

# The links of a framework are part of its signature, and --deep checks the framework too.
bundle=$plugins/VST3/Framework.vst3
framework=$bundle/Contents/Frameworks/Fx.framework
remove_framework() {
  sudo rm -rf "$bundle"
  sudo pkgutil --forget com.example.kompou.framework.main > /dev/null 2>&1 || true
}
for how in signed adhoc; do
  echo "== $how/framework.pkg"
  pkg="$dir/$how/framework.pkg"
  remove_framework
  if [ "$how" = adhoc ]; then
    signature=adhoc
    sudo installer -pkg "$pkg" -target /
  else
    signature=certificate
    check_signed_pkg "$pkg"
    # Self-signed: with the certificate of plugin.pkg, which the computer trusts now.
    if [ "$kind" = self-signed ]; then sudo installer -allowUntrusted -pkg "$pkg" -target /; else sudo installer -pkg "$pkg" -target /; fi
  fi
  check_bundle "$bundle" "$signature"
  check_bundle "$framework" "$signature"
  check_bundle "$bundle/Contents/Helpers/Entitled.app" "$signature"
  check_entitlement "$bundle/Contents/Helpers/Entitled.app"
  [ -e "$framework/Versions/A/_CodeSignature/CodeResources" ] || fail "the framework is not signed"
  [ "$(readlink "$framework/Versions/Current")" = A ] || fail "the framework has no link Versions/Current"
  if verify=$(codesign --verify --deep --strict --verbose=2 "$bundle" 2>&1); then
    echo "$verify"
  elif [ "$kind" = self-signed ] && [ "$how" = signed ] && echo "$verify" | grep -q 'CSSMERR_TP_NOT_TRUSTED'; then
    echo "$verify (a self-signed certificate)"
  else
    fail "codesign --verify --deep $bundle: $verify"
  fi
  remove_framework
done
echo "ok: the signatures"
