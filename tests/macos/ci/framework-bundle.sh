#!/bin/sh
# Writes the bundle of tests/macos/framework.ts, Framework.vst3 with a framework inside, for build-pkgs.sh and
# sign-pkgs.sh. It is made here because Git may check a symbolic link out as a text file on Windows.
#
#   tests/macos/ci/framework-bundle.sh <1.0 | 1.1> <out folder>
#
# Fx.framework has version A in 1.0 and B in 1.1. In Contents/Resources, Presets is a folder in 1.0 and a link to the
# folder Banks in 1.1; note.txt is a link in 1.0 and a file in 1.1.
set -eu
release=$1
bundle=$2/Framework.vst3/Contents
plugin=$(cd "$(dirname "$0")/.." && pwd)/plugin/Unit.vst3/Contents
# Git for Windows: symbolic links of Windows, or an error.
export MSYS=winsymlinks:nativestrict
case $release in
  1.0) version=A ;;
  1.1) version=B ;;
  *) echo "error: release $release" >&2; exit 1 ;;
esac

rm -rf "$2/Framework.vst3"
mkdir -p "$bundle/MacOS" "$bundle/Resources"
cp "$plugin/Info.plist" "$plugin/PkgInfo" "$bundle/"
cp "$plugin/MacOS/Unit" "$bundle/MacOS/Unit"

framework=$bundle/Frameworks/Fx.framework
mkdir -p "$framework/Versions/$version/Resources"
cp "$plugin/MacOS/Unit" "$framework/Versions/$version/Fx"
cat > "$framework/Versions/$version/Resources/Info.plist" << EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>CFBundleExecutable</key>
	<string>Fx</string>
	<key>CFBundleIdentifier</key>
	<string>com.example.kompou.fx</string>
	<key>CFBundlePackageType</key>
	<string>FMWK</string>
	<key>CFBundleShortVersionString</key>
	<string>$release.0</string>
</dict>
</plist>
EOF
# What a link points to first: on Windows, a link to a folder is another kind than one to a file.
ln -s "$version" "$framework/Versions/Current"
ln -s Versions/Current/Fx "$framework/Fx"
ln -s Versions/Current/Resources "$framework/Resources"

if [ "$release" = 1.0 ]; then
  mkdir "$bundle/Resources/Presets"
  echo "preset of 1.0" > "$bundle/Resources/Presets/a.txt"
  ln -s Presets/a.txt "$bundle/Resources/note.txt"
else
  mkdir "$bundle/Resources/Banks"
  echo "preset of 1.1" > "$bundle/Resources/Banks/a.txt"
  ln -s Banks "$bundle/Resources/Presets"
  echo "note of 1.1" > "$bundle/Resources/note.txt"
fi
