#!/bin/sh
# A Linux package, unpacked on the system it is used on rather than in the Alpine it was built in (porting.yml's
# linux-musl and release-linux.yml's linux jobs run it on the runner's Ubuntu, outside Docker): its kompou is stripped
# (package.mjs) and asks for no program interpreter and no shared library, prints its version, and builds
# examples/hello with the esbuild next to it, in a folder with no node_modules above it, then dumps the package. It also
# builds the .pkg and the .dmg of examples/audio-plugin, the folder next to examples/hello, and the package must have the
# licenses of what the macOS targets add, and name it in its SBOM.
#
#   sh porting/linux/common/check-static.sh <the package's bin/> <the package's examples/hello/>
set -eu
if [ $# -ne 2 ]; then
    echo "usage: check-static.sh <the package's bin/> <the package's examples/hello/>" >&2
    exit 2
fi
bin=$(cd "$1" && pwd)
hello=$(cd "$2" && pwd)
plugin=$(cd "$2/../audio-plugin" && pwd)
kompou="$bin/kompou"
if [ ! -x "$kompou" ] || [ ! -x "$bin/esbuild" ]; then
    echo "check-static: $bin must have kompou and esbuild" >&2
    exit 1
fi

. /etc/os-release
echo "system: $PRETTY_NAME, $(uname -srm)"
file "$kompou"
if ! file "$kompou" | grep -q ", stripped"; then
    echo "check-static: kompou is not stripped" >&2
    exit 1
fi
if readelf -l "$kompou" | grep -q "program interpreter"; then
    echo "check-static: kompou asks for a program interpreter:" >&2
    readelf -l "$kompou" | grep "program interpreter" >&2
    exit 1
fi
if readelf -d "$kompou" | grep -q "(NEEDED)"; then
    echo "check-static: kompou needs shared libraries:" >&2
    readelf -d "$kompou" | grep "(NEEDED)" >&2
    exit 1
fi

"$kompou" --version

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cp -R "$hello" "$work/hello"
cd "$work/hello"
"$kompou" build installer.ts -o hello.msi
"$kompou" dump hello.msi -o hello.json
python3 -I - hello.json <<'EOF'
import json, sys
tables = json.load(open(sys.argv[1], encoding="utf-8"))["tables"]
files = tables["File"]["rows"]
cabinet = tables["Media"]["rows"][0]["Cabinet"]
if len(files) != 1 or not cabinet.startswith("#"):
    sys.exit("check-static: unexpected tables (File rows %d, Media.Cabinet %r)" % (len(files), cabinet))
print("hello.msi: %d file, cabinet %s" % (len(files), cabinet))
EOF

python3 -I - "$bin/.." <<'EOF'
import json, os, sys
names = [p["name"] for p in json.load(open(os.path.join(sys.argv[1], "sbom.spdx.json"), encoding="utf-8"))["packages"]]
for license, name in (("miniz.txt", "miniz"), ("Unicode.txt", "Unicode Character Database")):
    if name not in names or not os.path.getsize(os.path.join(sys.argv[1], "licenses", license)):
        sys.exit("check-static: %s is not in the SBOM, or has no license text" % name)
print("SBOM: %d packages, with miniz and the Unicode data" % len(names))
EOF

# The macOS targets. What is in the packages is compared with the other builds by macos-pkg.yml.
cp -R "$plugin" "$work/audio-plugin"
cd "$work/audio-plugin"
"$kompou" build installer.ts --target pkg -o plugin.pkg
"$kompou" build installer.ts --target dmg -o plugin.dmg
python3 -I - <<'EOF'
import sys
for name in ("plugin.pkg", "Uninstall plugin.pkg"):
    if open(name, "rb").read(4) != b"xar!":
        sys.exit("check-static: %s is not a .pkg" % name)
image = open("plugin.dmg", "rb").read()
if image[-512:-508] != b"koly":
    sys.exit("check-static: plugin.dmg is not a disk image")
print("plugin.pkg, its uninstaller and plugin.dmg (%d bytes)" % len(image))
EOF
