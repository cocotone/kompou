#!/bin/sh
# Builds tests/macos/audio-plugin.ts as signed .pkg and .dmg files with rcodesign, for the macOS job of
# .github/workflows/macos-pkg.yml to check with Apple's tools (signature-check.sh).
#
#   tests/macos/ci/sign-pkgs.sh <kompou> <rcodesign> <out folder>
#
#   signed/plugin.pkg  the bundles signed with a Developer ID Application certificate and the hardened
#                      runtime, the .pkg with a Developer ID Installer certificate: Apple's certificates when
#                      the secrets below are set (and notarized when the notary secrets are set too), else
#                      throwaway self-signed certificates that rcodesign makes (no timestamp)
#   signed/plugin.dmg  the same .pkg and its uninstaller (signed, not notarized on their own) in a disk image signed with the Developer
#                      ID Application certificate, and notarized with the packages inside when the notary secrets
#                      are set
#   signed/framework.pkg
#                      a bundle with a framework and symbolic links (tests/macos/framework.ts), signed and notarized as
#                      signed/plugin.pkg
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

if [ -n "${KOMPOU_MACOS_CERTIFICATE:-}" ] && [ -n "${KOMPOU_MACOS_INSTALLER_CERTIFICATE:-}" ]; then
  printf '%s' "$KOMPOU_MACOS_CERTIFICATE" | base64 -d > "$keys/application.p12"
  printf '%s' "$KOMPOU_MACOS_INSTALLER_CERTIFICATE" | base64 -d > "$keys/installer.p12"
  export KOMPOU_CI_APPLICATION_PASSWORD="${KOMPOU_MACOS_CERTIFICATE_PASSWORD:?}"
  export KOMPOU_CI_INSTALLER_PASSWORD="${KOMPOU_MACOS_INSTALLER_CERTIFICATE_PASSWORD:?}"
  timestamp=""
  if [ -n "${KOMPOU_NOTARY_KEY:-}" ] && [ -n "${KOMPOU_NOTARY_KEY_ID:-}" ] && [ -n "${KOMPOU_NOTARY_ISSUER:-}" ]; then
    printf '%s' "$KOMPOU_NOTARY_KEY" | base64 -d > "$keys/AuthKey.p8"
    notarization=",
  \"notarization\": { \"issuer\": \"$KOMPOU_NOTARY_ISSUER\", \"keyId\": \"$KOMPOU_NOTARY_KEY_ID\", \"keyFile\": \"AuthKey.p8\" }"
    kind=notarized
  else
    notarization=""
    kind=developer-id
  fi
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

cat > "$keys/signing.json" << EOF
{
  "signer": "rcodesign",
  "rcodesign": { "path": "$rcodesign" },
  "developerIdApplication": { "type": "pkcs12", "file": "application.p12", "passwordEnv": "KOMPOU_CI_APPLICATION_PASSWORD" },
  "developerIdInstaller": { "type": "pkcs12", "file": "installer.p12", "passwordEnv": "KOMPOU_CI_INSTALLER_PASSWORD" }$timestamp$notarization
}
EOF
cat > "$keys/adhoc.json" << EOF
{ "signer": "rcodesign", "rcodesign": { "path": "$rcodesign" } }
EOF

echo "== signed/plugin.pkg ($kind)"
"$kompou" build "$tests/macos/audio-plugin.ts" --target pkg -o "$out/signed/plugin.pkg" --signing "$keys/signing.json"
echo "== signed/plugin.dmg ($kind)"
"$kompou" build "$tests/macos/audio-plugin.ts" --target dmg -o "$out/signed/plugin.dmg" --signing "$keys/signing.json"
echo "== adhoc/plugin.pkg"
"$kompou" build "$tests/macos/audio-plugin.ts" --target pkg -o "$out/adhoc/plugin.pkg" --signing "$keys/adhoc.json"
sh "$tests/macos/ci/framework-bundle.sh" 1.0 "$keys"
for how in signed adhoc; do
  if [ "$how" = signed ]; then signing=signing.json; else signing=adhoc.json; fi
  echo "== $how/framework.pkg"
  KOMPOU_TEST_BUNDLE="$keys/Framework.vst3" "$kompou" build "$tests/macos/framework.ts" --target pkg -o "$out/$how/framework.pkg" \
    --signing "$keys/$signing"
done
echo "$kind" > "$out/kind"
"$rcodesign" print-signature-info "$out/signed/plugin.pkg"
"$rcodesign" print-signature-info "$out/signed/Uninstall plugin.pkg"
"$rcodesign" print-signature-info "$out/signed/plugin.dmg"
