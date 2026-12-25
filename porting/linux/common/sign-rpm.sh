#!/bin/sh
# Signs .rpm packages with a GPG key, in place, then checks each one against a public key (release-linux.yml: linux-sign;
# scripts/workflow/linux.mjs: sign):
#
#   printf '%s\n' "$passphrase" | sh porting/linux/common/sign-rpm.sh <key> <public key file> <file.rpm>...
#
# <key> is the fingerprint or ID of a secret key in the GnuPG home (GNUPGHOME). <public key file> is the armored public
# key that users get: a package that this key does not verify (another key signed it) is an error. The first line of the
# standard input is the passphrase; without one (a key that has none, or gpg-agent asks for it) give an empty input.
#
# The signature is in the package, so the file changes: make its checksum and its .asc after this.
# The passphrase goes to gpg through a file that only the user can read, in a temporary folder removed on exit: rpmsign
# runs gpg itself, and gives it the package on the standard input. Needs gpg, and rpmsign and rpmkeys (Debian / Ubuntu:
# rpm).
set -eu
if [ $# -lt 3 ]; then
    echo "usage: sign-rpm.sh <key> <public key file> <file.rpm>...   (the passphrase on the standard input)" >&2
    exit 2
fi
key=$1
public=$2
shift 2
for f in "$public" "$@"; do
    [ -f "$f" ] || { echo "sign-rpm: $f not found" >&2; exit 1; }
done

# rpm runs /usr/bin/gpg2 by default, which Debian and Ubuntu do not have.
gpg=$(command -v gpg) || { echo "sign-rpm: gpg not found" >&2; exit 1; }

passphrase=
[ -t 0 ] || IFS= read -r passphrase || true

umask 077
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM

extra=--batch
if [ -n "$passphrase" ]; then
    printf '%s\n' "$passphrase" > "$work/passphrase"
    extra="--batch --pinentry-mode loopback --passphrase-file $work/passphrase"
fi
rpmsign --define "__gpg $gpg" --define "_gpg_name $key" --define "_gpg_digest_algo sha256" \
    --define "_gpg_sign_cmd_extra_args $extra" --addsign "$@"
rm -f "$work/passphrase"

# An RPM database with this public key alone. The level "signature" makes a package without a signature fail; rpmkeys
# also says OK of the digests alone, so its line about the signature is looked for as well.
mkdir "$work/db"
rpmkeys --dbpath "$work/db" --import "$public"
for f in "$@"; do
    ok=1
    LC_ALL=C rpmkeys --dbpath "$work/db" --define "_pkgverify_level signature" --checksig --verbose "$f" > "$work/check" || ok=0
    cat "$work/check"
    grep -qiE 'signature, key .*: OK$' "$work/check" || ok=0
    if [ "$ok" = 0 ]; then
        echo "sign-rpm: the signature of $f does not verify with $public: is it the public key of $key?" >&2
        exit 1
    fi
done
