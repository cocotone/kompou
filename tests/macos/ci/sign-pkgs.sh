#!/bin/sh
# Builds tests/macos/audio-plugin.ts as signed .pkg and .dmg files with rcodesign, or with Apple's tools, for the macOS
# jobs of .github/workflows/macos-pkg.yml to check with Apple's tools (signature-check.sh).
#
#   tests/macos/ci/sign-pkgs.sh <kompou> <rcodesign | apple> <out folder>
#
#   signed/plugin.pkg  the bundles signed with a Developer ID Application certificate and the hardened
#                      runtime, the .pkg with a Developer ID Installer certificate: Apple's certificates when
#                      the secrets below are set (and notarized when the notary secrets are set too), else
#                      throwaway self-signed certificates that rcodesign makes (no timestamp)
#   signed/plugin.dmg  the same .pkg and its uninstaller (signed, not notarized on their own) in a disk image signed with the Developer
#                      ID Application certificate, and notarized with the packages inside when the notary secrets
#                      are set
#   signed/framework.pkg
#                      a bundle with a framework and symbolic links (tests/macos/framework.ts) and an app with an entitlement
#                      (tests/macos/entitled), signed and notarized as signed/plugin.pkg
#   adhoc/plugin.pkg   the bundles signed ad hoc, the .pkg unsigned
#   adhoc/framework.pkg
#                      the same for the bundle with a framework
#   signed/Uninstall plugin.pkg, adhoc/Uninstall plugin.pkg
#                      the uninstallers that kompou writes next to them, signed (and notarized) as the .pkg is
#   kind               notarized | developer-id | self-signed: what signed/plugin.pkg is
#
# The secrets, all optional, come from the environment: KOMPOU_MACOS_CERTIFICATE and
# KOMPOU_MACOS_INSTALLER_CERTIFICATE (.p12 files in base64) with KOMPOU_MACOS_CERTIFICATE_PASSWORD and
# KOMPOU_MACOS_INSTALLER_CERTIFICATE_PASSWORD; KOMPOU_NOTARY_KEY (the .p8 file of an App Store Connect API
# key in base64), KOMPOU_NOTARY_KEY_ID and KOMPOU_NOTARY_ISSUER. They are written into a folder that only
# this user can read, removed at the end, and kompou masks the passwords in what it prints.
#
# apple, instead of the path of rcodesign: "signer": "apple" (codesign, productsign, notarytool, stapler), on macOS. It
# needs both certificates, which go into a keychain in that folder. notarytool takes its credentials from a profile,
# with the Apple ID of KOMPOU_NOTARY_APPLE_ID, KOMPOU_NOTARY_TEAM_ID and KOMPOU_NOTARY_PASSWORD, or else the API key.
# When the API key is set, signed/framework.pkg is notarized with the key itself, without the profile. The profile stays
# in the user's keychain, and the keychain of the certificates in the list of keychains: run this on a machine that is
# thrown away after.
set -eu
kompou=$1
rcodesign=$2
out=$3
tests=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$out/signed" "$out/adhoc"
out=$(cd "$out" && pwd)
umask 077
keys=$(mktemp -d)
trap 'rm -rf "$keys"' EXIT
export SOURCE_DATE_EPOCH=1700000000
# Git for Windows: the paths in signing.json as kompou.exe reads them, and passwords that are not taken for paths.
if command -v cygpath > /dev/null 2>&1; then
  keys=$(cygpath -m "$keys")
  rcodesign=$(cygpath -m "$rcodesign")
  export MSYS2_ENV_CONV_EXCL="KOMPOU_CI_APPLICATION_PASSWORD;KOMPOU_CI_INSTALLER_PASSWORD"
fi

# <variable>...: whether all of them are set.
all_set() {
  for v in "$@"; do eval "[ -n \"\${$v:-}\" ]" || return 1; done
}

# The certificates in a keychain that codesign and productsign may use without asking.
make_keychain() {
  keychain=$keys/sign.keychain-db
  password=$(uuidgen)
  security create-keychain -p "$password" "$keychain"
  security set-keychain-settings -lut 7200 "$keychain"
  security unlock-keychain -p "$password" "$keychain"
  security import "$keys/application.p12" -k "$keychain" -P "$KOMPOU_CI_APPLICATION_PASSWORD" -T /usr/bin/codesign
  security import "$keys/installer.p12" -k "$keychain" -P "$KOMPOU_CI_INSTALLER_PASSWORD" -T /usr/bin/productsign
  security set-key-partition-list -S apple-tool:,apple: -s -k "$password" "$keychain" > /dev/null
  security list-keychains -d user | sed 's/^ *"//; s/"$//' | tr '\n' '\0' | xargs -0 security list-keychains -d user -s "$keychain"
  security find-identity "$keychain"
}

# <Application | Installer>: the name of the Developer ID identity in the keychain.
identity() {
  name=$(security find-identity "$keychain" | sed -n "s/.*\"\(Developer ID $1: .*\)\".*/\1/p" | head -1)
  [ -n "$name" ] || { echo "error: no \"Developer ID $1\" certificate with its key in the .p12 file" >&2; return 1; }
  printf '%s' "$name"
}

api_key=""
if all_set KOMPOU_NOTARY_KEY KOMPOU_NOTARY_KEY_ID KOMPOU_NOTARY_ISSUER; then
  printf '%s' "$KOMPOU_NOTARY_KEY" | base64 -d > "$keys/AuthKey.p8"
  api_key="{ \"issuer\": \"$KOMPOU_NOTARY_ISSUER\", \"keyId\": \"$KOMPOU_NOTARY_KEY_ID\", \"keyFile\": \"AuthKey.p8\" }"
fi
notarization=$api_key
timestamp=""
if all_set KOMPOU_MACOS_CERTIFICATE KOMPOU_MACOS_INSTALLER_CERTIFICATE; then
  printf '%s' "$KOMPOU_MACOS_CERTIFICATE" | base64 -d > "$keys/application.p12"
  printf '%s' "$KOMPOU_MACOS_INSTALLER_CERTIFICATE" | base64 -d > "$keys/installer.p12"
  export KOMPOU_CI_APPLICATION_PASSWORD="${KOMPOU_MACOS_CERTIFICATE_PASSWORD:?}"
  export KOMPOU_CI_INSTALLER_PASSWORD="${KOMPOU_MACOS_INSTALLER_CERTIFICATE_PASSWORD:?}"
  kind=developer-id
elif [ "$rcodesign" = apple ]; then
  echo "error: \"signer\": \"apple\" needs KOMPOU_MACOS_CERTIFICATE and KOMPOU_MACOS_INSTALLER_CERTIFICATE" >&2
  exit 1
else
  export KOMPOU_CI_APPLICATION_PASSWORD=kompou-test
  export KOMPOU_CI_INSTALLER_PASSWORD=kompou-test
  for profile in application installer; do
    "$rcodesign" generate-self-signed-certificate --profile "developer-id-$profile" --team-id KOMPOUTEST \
      --person-name "Kompou Test" --p12-file "$keys/$profile.p12" --p12-password kompou-test > /dev/null
  done
  # Apple's timestamp server is for Apple's certificates.
  timestamp=",
  \"timestamp\": \"none\""
  notarization=""
  kind=self-signed
fi

if [ "$rcodesign" = apple ]; then
  make_keychain
  application=$(identity Application)
  installer=$(identity Installer)
  signer='"signer": "apple"'
  certificates="\"developerIdApplication\": { \"type\": \"keychain\", \"identity\": \"$application\", \"keychain\": \"$keychain\" },
  \"developerIdInstaller\": { \"type\": \"keychain\", \"identity\": \"$installer\", \"keychain\": \"$keychain\" }"
  if all_set KOMPOU_NOTARY_APPLE_ID KOMPOU_NOTARY_TEAM_ID KOMPOU_NOTARY_PASSWORD; then
    xcrun notarytool store-credentials kompou-ci --apple-id "$KOMPOU_NOTARY_APPLE_ID" --team-id "$KOMPOU_NOTARY_TEAM_ID" \
      --password "$KOMPOU_NOTARY_PASSWORD"
    notarization='{ "keychainProfile": "kompou-ci" }'
  elif [ -n "$api_key" ]; then
    xcrun notarytool store-credentials kompou-ci --key "$keys/AuthKey.p8" --key-id "$KOMPOU_NOTARY_KEY_ID" \
      --issuer "$KOMPOU_NOTARY_ISSUER"
    notarization='{ "keychainProfile": "kompou-ci" }'
  fi
else
  signer="\"signer\": \"rcodesign\", \"rcodesign\": { \"path\": \"$rcodesign\" }"
  certificates='"developerIdApplication": { "type": "pkcs12", "file": "application.p12", "passwordEnv": "KOMPOU_CI_APPLICATION_PASSWORD" },
  "developerIdInstaller": { "type": "pkcs12", "file": "installer.p12", "passwordEnv": "KOMPOU_CI_INSTALLER_PASSWORD" }'
fi
[ -z "$notarization" ] || kind=notarized

# <notarization, or nothing>: a signing.json with the certificates.
signing_json() {
  notarize=""
  [ -z "$1" ] || notarize=",
  \"notarization\": $1"
  cat << EOF
{
  $signer,
  $certificates$timestamp$notarize
}
EOF
}
signing_json "$notarization" > "$keys/signing.json"
# The other way to notarize with Apple's tools: the API key instead of the profile.
if [ "$rcodesign" = apple ] && [ -n "$api_key" ]; then
  signing_json "$api_key" > "$keys/framework.json"
else
  signing_json "$notarization" > "$keys/framework.json"
fi
cat > "$keys/adhoc.json" << EOF
{ $signer }
EOF

echo "== signed/plugin.pkg ($kind)"
"$kompou" build "$tests/macos/audio-plugin.ts" --target pkg -o "$out/signed/plugin.pkg" --signing "$keys/signing.json"
echo "== signed/plugin.dmg ($kind)"
"$kompou" build "$tests/macos/audio-plugin.ts" --target dmg -o "$out/signed/plugin.dmg" --signing "$keys/signing.json"
echo "== adhoc/plugin.pkg"
"$kompou" build "$tests/macos/audio-plugin.ts" --target pkg -o "$out/adhoc/plugin.pkg" --signing "$keys/adhoc.json"
sh "$tests/macos/ci/framework-bundle.sh" 1.0 "$keys"
# An app that is signed ad hoc with an entitlement: it has to keep it.
mkdir "$keys/Framework.vst3/Contents/Helpers"
cp -R "$tests/macos/entitled/Entitled.app" "$keys/Framework.vst3/Contents/Helpers/"
for how in signed adhoc; do
  if [ "$how" = signed ]; then signing=framework.json; else signing=adhoc.json; fi
  echo "== $how/framework.pkg"
  KOMPOU_TEST_BUNDLE="$keys/Framework.vst3" "$kompou" build "$tests/macos/framework.ts" --target pkg -o "$out/$how/framework.pkg" \
    --signing "$keys/$signing"
done
echo "$kind" > "$out/kind"
if [ "$rcodesign" = apple ]; then
  pkgutil --check-signature "$out/signed/plugin.pkg" || true
  pkgutil --check-signature "$out/signed/Uninstall plugin.pkg" || true
  codesign --display --verbose=4 "$out/signed/plugin.dmg"
else
  "$rcodesign" print-signature-info "$out/signed/plugin.pkg"
  "$rcodesign" print-signature-info "$out/signed/Uninstall plugin.pkg"
  "$rcodesign" print-signature-info "$out/signed/plugin.dmg"
fi
