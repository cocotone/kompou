#!/bin/sh
# Signs the code of a macOS package stage (porting/common/tools/package.mjs) from the inside out:
#
#   sh porting/macos/common/sign.sh <stage> <identity>
#
# <identity> is a "Developer ID Application: ..." certificate in the keychain (the release), or "-" for an ad hoc
# signature (a local check of the layout; Gatekeeper does not accept it on another Mac). With a certificate the code
# gets the hardened runtime and a secure timestamp, which notarization requires. kompou needs no JIT (QuickJS is an
# interpreter, and WKWebView's JIT runs in WebKit's own processes). The one entitlement is for the gnome packages
# (shared libraries in lib/ or Contents/Frameworks): replaceable-libraries.entitlements lets kompou and kompou-gui load
# a library the user replaced (LGPL), which library validation would refuse.
#
# Order: the libraries (gnome: lib/*.dylib and the app's Contents/Frameworks), the programs inside the app
# (Contents/MacOS/esbuild), the app, then bin/esbuild and bin/kompou. A signature covers the code below it, so nothing
# is changed after it is signed.
set -eu

stage=$1
identity=$2
[ -d "$stage" ] || { echo "sign.sh: $stage is not a directory" >&2; exit 1; }

if ls "$stage"/lib/*.dylib "$stage"/kompou-gui.app/Contents/Frameworks/*.dylib >/dev/null 2>&1; then
    entitlements="$(cd "$(dirname "$0")" && pwd)/replaceable-libraries.entitlements"
else
    entitlements=""
fi

# sign <file> [program]: "program" adds the entitlements (kompou, kompou-gui.app).
sign() {
    if [ "$identity" = "-" ]; then
        set -- "$1" "${2:-}" --force --sign -
    else
        set -- "$1" "${2:-}" --force --sign "$identity" --options runtime --timestamp
    fi
    file=$1
    program=$2
    shift 2
    if [ "$program" = program ] && [ -n "$entitlements" ]; then
        set -- "$@" --entitlements "$entitlements"
    fi
    codesign "$@" "$file" >/dev/null 2>&1 || codesign "$@" "$file"   # once quietly, again to show the error
}

for f in "$stage"/lib/*.dylib "$stage"/kompou-gui.app/Contents/Frameworks/*.dylib; do
    if [ -f "$f" ]; then sign "$f"; fi
done
app="$stage/kompou-gui.app"
if [ -d "$app" ]; then
    if [ -f "$app/Contents/MacOS/esbuild" ]; then sign "$app/Contents/MacOS/esbuild"; fi
    sign "$app" program
fi
if [ -f "$stage/bin/esbuild" ]; then sign "$stage/bin/esbuild"; fi
sign "$stage/bin/kompou" program

# Everything signed must verify (strict: no unsigned code and no changed resources in the app).
for f in "$stage"/lib/*.dylib "$stage/bin/esbuild" "$stage/bin/kompou"; do
    if [ -f "$f" ]; then codesign --verify --strict "$f"; fi
done
if [ -d "$app" ]; then codesign --verify --strict --deep "$app"; fi
echo "sign.sh: signed $stage ($identity)"
