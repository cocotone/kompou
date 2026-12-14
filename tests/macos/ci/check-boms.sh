#!/bin/sh
# Lists the Bom of each component package of a .pkg with lsbom and compares it with the listing of its
# Payload that kompou-pkg-reader wrote (tests/macos/pkg-reader): the Bom must name the files the Payload
# holds, with the same modes, owners, sizes and checksums. On Linux the lsbom of stuckliste and bsdtar
# (libarchive) read the package, on macOS Apple's lsbom and pkgutil.
#
#   tests/macos/ci/check-boms.sh <lsbom> <package.pkg> <listing folder of kompou-pkg-reader>
#
# Writes <listing folder>/<identifier>.bom.txt next to <identifier>.payload.txt. BSDTAR names bsdtar
# (default: bsdtar).
set -eu
lsbom=$1
pkg=$2
listings=$3
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
if command -v pkgutil > /dev/null 2>&1; then
  pkgutil --expand "$pkg" "$work/x"
  # The Payloads too, as the Installer reads them.
  pkgutil --expand-full "$pkg" "$work/full" > /dev/null
else
  mkdir "$work/x"
  "${BSDTAR:-bsdtar}" -xf "$pkg" -C "$work/x"
fi
count=0
for bom in "$work"/x/*.pkg/Bom; do
  [ -e "$bom" ] || continue
  dir=$(dirname "$bom")
  id=$(sed -n 's/.* identifier="\([^"]*\)".*/\1/p' "$dir/PackageInfo" | head -n 1)
  if [ -z "$id" ]; then
    echo "error: $dir/PackageInfo has no identifier" >&2
    exit 1
  fi
  if [ ! -e "$listings/$id.payload.txt" ]; then
    echo "error: $pkg: $id has a Bom, $listings has no listing of its Payload" >&2
    exit 1
  fi
  "$lsbom" "$bom" > "$work/lsbom.txt"
  LC_ALL=C sort "$work/lsbom.txt" > "$listings/$id.bom.txt"
  if ! LC_ALL=C sort "$listings/$id.payload.txt" | diff -u - "$listings/$id.bom.txt"; then
    echo "error: $pkg: the Bom of $id is not its Payload (- Payload, + Bom)" >&2
    exit 1
  fi
  count=$((count + 1))
done
if [ "$count" -eq 0 ]; then
  echo "error: $pkg has no Bom" >&2
  exit 1
fi
echo "$pkg: $count Boms list what their Payloads hold"
