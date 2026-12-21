#!/bin/sh
# Packages that are large for a 32-bit process, built with two kompou, which must write the same bytes: the x86 kompou.exe
# against the x64 one (the windows job of .github/workflows/macos-pkg.yml). big.pkg has a file of more than 4 GiB, many.pkg
# has very many files. No .dmg: it holds the .pkg, not the files, so it would build big.pkg again. Nothing is installed.
# Needs Node.js, and 5 GB for the file where the disk does not keep it sparse.
#
#   tests/macos/ci/large-pkgs.sh <kompou> <other kompou> [<number of files>]     (default: 100000)
set -eu
one=$1
other=$2
count=${3:-100000}
tests=$(cd "$(dirname "$0")/../.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
if command -v cygpath > /dev/null 2>&1; then work=$(cygpath -m "$work"); fi
export SOURCE_DATE_EPOCH=1700000000

# Zeros, with text at the start, at 4 GiB and at the end, so that a size or an offset cut to 32 bits changes the package.
# NTFS keeps the zeros on the disk unless the file is sparse, and reading them from the runner's disk took minutes; the
# flag is set while the file is empty (fsutil, Windows only; without it the test is only slower).
mkdir -p "$work/big"
: > "$work/big/big.bin"
if command -v fsutil > /dev/null 2>&1; then
  fsutil sparse setflag "$(cygpath -w "$work/big/big.bin")" > /dev/null || echo "warning: big.bin is not sparse" >&2
fi
node -e '
const fs = require("fs"), path = require("path");
const [work, count] = [process.argv[1], Number(process.argv[2])];
const file = fs.openSync(path.join(work, "big", "big.bin"), "r+");
const size = 2 ** 32 + 12345678;
fs.ftruncateSync(file, size);
for (const at of [0, 2 ** 32, size - 16]) fs.writeSync(file, "at " + String(at).padEnd(13), at);
fs.closeSync(file);
for (let i = 0; i < count; i++) {
  const folder = path.join(work, "many", "d" + Math.floor(i / 1000));
  if (i % 1000 === 0) fs.mkdirSync(folder, { recursive: true });
  fs.writeFileSync(path.join(folder, "f" + i + ".txt"), "file " + i + "\n");
}' "$work" "$count"

failed=0
for package in big.pkg many.pkg; do
  for build in one other; do
    if [ "$build" = one ]; then kompou=$one; else kompou=$other; fi
    mkdir -p "$work/$build"
    KOMPOU_TEST_FILES="$work/${package%.*}" "$kompou" build "$tests/macos/large.ts" --target "${package#*.}" -o "$work/$build/$package"
  done
  if cmp "$work/one/$package" "$work/other/$package"; then
    echo "ok: $package ($(wc -c < "$work/one/$package" | tr -d ' ') bytes)"
  else
    echo "error: $package differs" >&2
    failed=1
  fi
  rm -rf "$work/one" "$work/other"
done
exit "$failed"
