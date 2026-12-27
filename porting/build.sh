#!/bin/sh
# Builds and tests kompou for macOS or Linux in one go, and makes a package if asked (porting/README.md):
#
#   sh porting/build.sh [preset] [options]
#
# preset: macos-rust (default on macOS), macos-universal, macos-gnome, linux-rust (default on Linux), linux-gnome, and
#         their -debug variants (not macos-universal). The build tree is build/<preset>.
#
# options:
#   --cahost-dir <dir>  embed the custom action hosts found there (kompou-cahost-x64.dll, -x86.dll, -arm64.dll; the
#                       artifact cahost of cahosts.yml, which `sh scripts/workflow-macos.sh --fetch-cahosts` downloads to
#                       .secrets/cahost). Without them, definitions with script custom actions or native actions cannot
#                       be built (KOMPOU1300).
#   --skip-tests        do not run ctest
#   --minimum-tests     run only the minimum tests (ctest -L minimum; tests/minimum-tests.txt)
#   --no-gui            build kompou alone, without kompou-gui
#   --package           then make the package in .out/porting/ (porting/common/tools/package.mjs)
#   --incomplete        package even without the three CA hosts and the tables of porting/common/data (the name gets
#                       -incomplete; for a look at the layout)
#   --sign <identity>   macOS: sign the package with this identity (default "-": ad hoc)
#   --deb               Linux: also make the .deb (implies --package; dpkg-dev is needed for dpkg-shlibdeps)
#   --rpm               Linux: also make the .rpm for Fedora (implies --package; needs kompou-gui, and rpmbuild: Debian /
#                       Ubuntu: rpm)
#   --strict            configure with KOMPOU_PORTING_STRICT (as CI: a changed replacement source, a missing bsdtar or
#                       table is an error)
#
# The environment variable KOMPOU_GNOME_DEPS_PREFIX, when set, is passed to the gnome presets (a prefix of their
# dependencies built before: CI keeps it in its cache).
#
# Compiles with a job per CPU; the environment variable CMAKE_BUILD_PARALLEL_LEVEL sets another number.
#
# Runs `npm ci` when node_modules has no esbuild (Node.js is needed for the tests of .ts definitions and the package).
# The gnome presets need meson, ninja and pkg-config: when they are not on PATH, they are installed with pip into
# build/gnome-tools (Python 3 is needed). kompou-gui on Linux (rust) needs the development files of GTK 3 and
# WebKitGTK 4.1 (Debian / Ubuntu: libgtk-3-dev libwebkit2gtk-4.1-dev): without them, kompou is built alone, with a
# warning.
set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"

fail() {
    echo "build.sh: $*" >&2
    exit 1
}

case "$(uname -s)" in
    Darwin) os=macos ;;
    Linux) os=linux ;;
    *) fail "macOS or Linux only (on Windows, see the root's README.md: Building from source)" ;;
esac

preset=""
cahost_dir=""
tests=1
ctest_label=""
gui=1
package=0
incomplete=0
identity="-"
deb=0
rpm=0
strict=0
while [ $# -gt 0 ]; do
    case "$1" in
        --cahost-dir) [ $# -ge 2 ] || fail "--cahost-dir needs a folder"; cahost_dir=$2; shift ;;
        --skip-tests) tests=0 ;;
        --minimum-tests) ctest_label=minimum ;;
        --no-gui) gui=0 ;;
        --package) package=1 ;;
        --incomplete) incomplete=1 ;;
        --sign) [ $# -ge 2 ] || fail "--sign needs an identity"; identity=$2; shift ;;
        --deb) deb=1 ;;
        --rpm) rpm=1 ;;
        --strict) strict=1 ;;
        -h|--help) sed -n '2,/^set -eu/p' "$0" | grep '^#' | sed 's/^# \{0,1\}//'; exit 0 ;;
        -*) fail "unknown option $1 (--help lists them)" ;;
        *) [ -z "$preset" ] || fail "one preset only"; preset=$1 ;;
    esac
    shift
done
[ -n "$preset" ] || preset=$os-rust

case "$preset" in
    macos-rust|macos-universal|macos-rust-debug) entry=macos/rust ;;
    macos-gnome|macos-gnome-debug) entry=macos/gnome ;;
    linux-rust|linux-rust-debug) entry=linux/rust ;;
    linux-gnome|linux-gnome-debug) entry=linux/gnome ;;
    *) fail "unknown preset $preset" ;;
esac
[ "${entry%%/*}" = "$os" ] || fail "$preset is a preset for ${entry%%/*}, and this is $os"
[ "$deb" = 0 ] || [ "$os" = linux ] || fail "--deb is for Linux"
[ "$deb" = 0 ] || package=1
[ "$rpm" = 0 ] || [ "$os" = linux ] || fail "--rpm is for Linux"
[ "$rpm" = 0 ] || package=1
backend=${entry#*/}
build="build/$preset"
if [ -n "$cahost_dir" ]; then
    [ -d "$cahost_dir" ] || fail "$cahost_dir is not a folder"
    cahost_dir=$(cd "$cahost_dir" && pwd)
fi

# esbuild (node_modules) for the tests of .ts definitions and for the package
if [ ! -f node_modules/esbuild/package.json ]; then
    if command -v npm > /dev/null 2>&1; then
        echo "build.sh: npm ci (esbuild)"
        npm ci
    else
        echo "build.sh: warning: no Node.js: the tests of .ts definitions and the package are skipped" >&2
        package=0
    fi
fi

# meson, ninja and pkg-config for the gnome backend's dependencies
if [ "$backend" = gnome ]; then
    if ! command -v meson > /dev/null 2>&1 || ! command -v ninja > /dev/null 2>&1 || ! command -v pkg-config > /dev/null 2>&1; then
        tools="$root/build/gnome-tools"
        if [ ! -x "$tools/bin/meson" ]; then
            echo "build.sh: installing meson, ninja and pkg-config into build/gnome-tools"
            python3 -m venv "$tools"
            "$tools/bin/pip" install --quiet meson ninja pkgconf
        fi
        PATH="$tools/bin:$PATH"
        export PATH
    fi
fi

# kompou-gui (Porting.cmake: macOS, and Linux with the rust backend)
set -- --preset "$preset" -S "porting/$entry"
if [ "$os/$backend" = linux/rust ] && [ "$gui" = 1 ] &&
    ! pkg-config --exists gtk+-3.0 webkit2gtk-4.1 > /dev/null 2>&1; then
    echo "build.sh: warning: no GTK 3 and WebKitGTK 4.1 development files (pkg-config gtk+-3.0 webkit2gtk-4.1):" \
        "kompou-gui is not built (Debian / Ubuntu: apt install libgtk-3-dev libwebkit2gtk-4.1-dev)" >&2
    gui=0
fi
[ "$gui" = 1 ] || set -- "$@" -DKOMPOU_BUILD_GUI=OFF
[ "$strict" = 0 ] || set -- "$@" -DKOMPOU_PORTING_STRICT=ON
if [ "$backend" = gnome ] && [ -n "${KOMPOU_GNOME_DEPS_PREFIX:-}" ]; then
    set -- "$@" "-DKOMPOU_GNOME_DEPS_PREFIX=$KOMPOU_GNOME_DEPS_PREFIX"
fi

# The CA hosts to embed
if [ -n "$cahost_dir" ]; then
    found=0
    for arch in x64 x86 arm64; do
        dll="$cahost_dir/kompou-cahost-$arch.dll"
        if [ -f "$dll" ]; then
            ARCH=$(echo "$arch" | tr '[:lower:]' '[:upper:]')
            set -- "$@" "-DKOMPOU_CAHOST_$ARCH=$dll"
            found=$((found + 1))
        fi
    done
    [ "$found" -gt 0 ] || fail "no kompou-cahost-<arch>.dll in $cahost_dir"
fi

echo "build.sh: configure $preset"
cmake "$@"
echo "build.sh: build $build"
# A job per CPU, or CMAKE_BUILD_PARALLEL_LEVEL. --parallel without a number starts make without a limit: it compiles every
# file at once, and a machine with less memory than that needs (a VM with 8 GB) stops responding.
jobs=${CMAKE_BUILD_PARALLEL_LEVEL:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || nproc 2>/dev/null || echo 4)}
cmake --build "$build" --parallel "$jobs"
if [ "$tests" = 1 ]; then
    if [ -n "$ctest_label" ]; then
        echo "build.sh: test $build (minimum)"
        ctest --test-dir "$build" --output-on-failure -L "$ctest_label"
    else
        echo "build.sh: test $build"
        ctest --test-dir "$build" --output-on-failure
    fi
fi

if [ "$package" = 1 ]; then
    set -- --build "$build" --out .out/porting
    [ "$incomplete" = 0 ] || set -- "$@" --incomplete
    [ "$os" != macos ] || set -- "$@" --sign "$identity"
    [ "$deb" = 0 ] || set -- "$@" --deb
    [ "$rpm" = 0 ] || set -- "$@" --rpm
    echo "build.sh: package"
    node porting/common/tools/package.mjs "$@"
fi

gui_target=""
if [ "$gui" = 1 ]; then
    case "$os/$backend" in
        macos/*) gui_target=" and $build/kompou-gui.app" ;;
        linux/rust) gui_target=" and $build/kompou-gui" ;;
    esac
fi
echo "build.sh: done: $build/kompou$gui_target"
