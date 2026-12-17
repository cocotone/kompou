#!/bin/sh
# The steps of the macos job of .github/workflows/macos-pkg.yml, on macOS (the VM of macos.sh, or a Mac that
# may be changed: the checks install into /Library and trust a certificate for a while, with sudo): the
# SHA-256 of the packages, Apple's lsbom and pkgutil (check-boms.sh), installer (install-check.sh), the uninstallers
# (uninstall-check.sh), the disk images (dmg-check.sh, with ds_store and mac_alias in a virtual environment) and the signatures
# (signature-check.sh). As in the workflow, a step that fails does not stop the next; the packages come
# from Linux only, so the comparison with the packages of Windows is left out.
#
#   tests/macos/local/macos-steps.sh <folder with pkgs, signed and listings of linux.sh>
set -u
artifacts=$(cd "$1" && pwd)
ci=$(cd "$(dirname "$0")/../ci" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
failed=""

step() {
  name=$1
  shift
  echo "::: $name"
  if "$@"; then
    echo "::: ok: $name"
  else
    echo "::: FAILED ($?): $name"
    failed="$failed
  $name"
  fi
}

sums() {
  (cd "$artifacts/pkgs" && shasum -a 256 -c SHA256SUMS)
}

boms() {
  for p in keys plugin per-user features-1.1 previous-1.1 framework-1.0; do
    sh "$ci/check-boms.sh" /usr/bin/lsbom "$artifacts/pkgs/$p.pkg" "$artifacts/listings/$p" || return 1
  done
}

dmgs() {
  python3 -m venv "$work/ds-store" &&
    "$work/ds-store/bin/pip" install --quiet ds_store==1.3.1 mac_alias==2.2.2 &&
    sh "$ci/dmg-check.sh" "$artifacts/pkgs" "$work/ds-store/bin/python"
}

step "macOS version" sw_vers
step "The packages arrived whole" sums
step "Apple's lsbom and pkgutil" boms
step "Install the packages" sh "$ci/install-check.sh" "$artifacts/pkgs"
step "Uninstall the packages" sh "$ci/uninstall-check.sh" "$artifacts/pkgs"
step "The disk images" dmgs
step "The signatures" sh "$ci/signature-check.sh" "$artifacts/signed"

if [ -n "$failed" ]; then
  echo "failed:$failed"
  exit 1
fi
echo "ok: the macos steps"
