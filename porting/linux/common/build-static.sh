#!/bin/sh
# The kompou of the Linux packages: the rust entry linked fully statically with musl,
# built with Alpine's gcc, tested and packaged (package.mjs) in
# Alpine. test.yml's linux-musl and release-linux.yml's linux jobs run it in Docker with the repository at /w;
# Docker is run directly rather than as the jobs' container, as the actions need the runner's Node.js, which Alpine on
# arm64 cannot run. The package is then checked outside Alpine by check-static.sh.
#
#   docker run --rm -v "$PWD:/w" -w /w alpine:3.22 \
#     sh porting/linux/common/build-static.sh <rust target> <uid:gid> [--incomplete] [--tests full|minimum|none]
#       [cmake options...]
#
# <rust target> is x86_64-unknown-linux-musl or aarch64-unknown-linux-musl; dist/, build/ and node_modules/ are given
# to <uid:gid> at the end (the runner's user). --incomplete is passed to package.mjs (a package without the CA hosts).
# --tests: every test (full, the default), the minimum tests (ctest -L minimum; tests/minimum-tests.txt) or none
# (the release with tests smoke: check-static.sh runs the package after). The cmake options go to the configure step
# (the CA hosts: -DKOMPOU_CAHOST_X64=<dll> and so on).
set -eu
if [ $# -lt 2 ]; then
    echo "usage: build-static.sh <rust target> <uid:gid> [--incomplete] [--tests full|minimum|none] [cmake options...]" >&2
    exit 2
fi
target=$1
owner=$2
shift 2
incomplete=
tests=full
while [ $# -gt 0 ]; do
    case "$1" in
        --incomplete) incomplete=--incomplete; shift ;;
        --tests) tests=${2:?--tests needs full, minimum or none}; shift 2 ;;
        *) break ;;
    esac
done
case "$tests" in
    full|minimum|none) ;;
    *) echo "build-static.sh: --tests $tests: expected full, minimum or none" >&2; exit 2 ;;
esac

# libarchive-tools: bsdtar, with which the tests read the macOS packages back.
apk add --no-cache bash build-base cmake git libarchive-tools linux-headers rustup file nodejs npm tar > /dev/null
git config --global --add safe.directory "$PWD"
rustup-init -y --default-toolchain none --profile minimal > /dev/null
. "$HOME/.cargo/env"
(cd porting/common/rust && rustup toolchain install "$(sed -n 's/^channel *= *"\(.*\)"/\1/p' rust-toolchain.toml)" --profile minimal)
rustc --version
npm ci

# kompou alone: kompou-gui links the distribution's GTK and WebKitGTK, which a static musl program cannot load.
cmake --preset linux-rust -S porting/linux/rust -DKOMPOU_PORTING_STRICT=ON -DKOMPOU_RUST_TARGET="$target" \
    -DCMAKE_EXE_LINKER_FLAGS=-static -DKOMPOU_BUILD_GUI=OFF "$@"
# -k (keep going): one run lists every file that does not compile, not only the first ones.
cmake --build build/linux-rust --parallel -- -k
case "$tests" in
    full) ctest --test-dir build/linux-rust --output-on-failure ;;
    minimum) ctest --test-dir build/linux-rust --output-on-failure -L minimum ;;
esac
file build/linux-rust/kompou
file build/linux-rust/kompou | grep -q "statically linked"

node porting/common/tools/package.mjs --build build/linux-rust --out dist $incomplete
ls -l build/linux-rust/kompou dist/kompou-*/bin/kompou
rm -rf dist/kompou-*/
chown -R "$owner" dist build node_modules
