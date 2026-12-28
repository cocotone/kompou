#!/bin/sh
# The packages of build-pkgs.sh from several builds of kompou must be the same bytes (the job same-bytes of
# .github/workflows/macos-pkg.yml and of linux-pkg.yml): each folder must hold what its SHA256SUMS says, and every SHA256SUMS must be the same.
#
#   tests/macos/ci/compare-pkgs.sh <folder of build-pkgs.sh> <folder of build-pkgs.sh>...
set -eu
[ $# -ge 2 ] || { echo "usage: compare-pkgs.sh <folder> <folder>..." >&2; exit 2; }
if command -v sha256sum > /dev/null 2>&1; then check="sha256sum --quiet -c"; else check="shasum -a 256 --quiet -c"; fi
first=$1
[ -s "$first/SHA256SUMS" ] || { echo "error: no packages in $first" >&2; exit 1; }
failed=0
for folder in "$@"; do
  if ! (cd "$folder" && $check SHA256SUMS); then
    echo "error: $folder does not hold what its SHA256SUMS says" >&2
    failed=1
  elif ! diff "$first/SHA256SUMS" "$folder/SHA256SUMS"; then
    echo "error: $folder has other packages than $first" >&2
    failed=1
  else
    echo "ok: $folder ($(wc -l < "$folder/SHA256SUMS" | tr -d ' ') files)"
  fi
done
exit "$failed"
