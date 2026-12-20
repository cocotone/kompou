#!/bin/sh
# Writes tests/macos/entitled/Entitled.app, on macOS with Xcode's command line tools: an app with an entitlement, signed ad hoc
# and without the hardened runtime, as signing.md tells users to prepare one. sign-pkgs.sh puts it into the bundle of
# framework.pkg, and signature-check.sh looks for the entitlement in what is installed. The app is in the repository because Linux
# and Windows sign it too. Its program, for arm64 and x86_64, does nothing and ends with 0.
#
#   sh tests/macos/tools/make-entitled-app.sh tests/macos/entitled
set -eu
app=$1/Entitled.app
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$app/Contents/MacOS"
echo 'int main(void) { return 0; }' > "$work/main.c"
cc -arch arm64 -arch x86_64 -mmacosx-version-min=11.0 -Os -o "$app/Contents/MacOS/Entitled" "$work/main.c"
strip "$app/Contents/MacOS/Entitled"
cat > "$app/Contents/Info.plist" << PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>CFBundleExecutable</key>
	<string>Entitled</string>
	<key>CFBundleIdentifier</key>
	<string>com.example.kompou.entitled</string>
	<key>CFBundlePackageType</key>
	<string>APPL</string>
	<key>CFBundleShortVersionString</key>
	<string>1.0.0</string>
</dict>
</plist>
PLIST
cat > "$work/app.entitlements" << PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>com.apple.security.device.audio-input</key>
	<true/>
</dict>
</plist>
PLIST
codesign --force --sign - --entitlements "$work/app.entitlements" "$app"
