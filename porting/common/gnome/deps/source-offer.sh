#!/bin/sh
# The LGPL source offer of the gnome backend: one archive with the
# source archives of the libraries kompou loads (libmsi, libgcab, GLib, libgsf and their subprojects), the patches
# applied to msitools and build-deps.sh, which builds them again. It goes next to each gnome-backend release.
#
#   sh source-offer.sh <prefix> <out.tar.gz>
#
# <prefix> is the one build-deps.sh wrote (porting/common/gnome/Backend.cmake: <build>/_deps/gnome-<key>, or
# KOMPOU_GNOME_DEPS_PREFIX); its share/kompou-third-party/sources/ has the files. The archives are checked against the
# SHA-256 of components.tsv before they go in.
set -eu
[ $# -eq 2 ] || { echo "usage: sh source-offer.sh <prefix> <out.tar.gz>" >&2; exit 2; }
tp="$1/share/kompou-third-party"
[ -d "$tp/sources" ] || { echo "$tp/sources not found: build the prefix with build-deps.sh" >&2; exit 1; }
out=$(cd "$(dirname "$2")" && pwd)/$(basename "$2")

sum() { (shasum -a 256 "$1" 2>/dev/null || sha256sum "$1") | cut -d' ' -f1; }
tail -n +2 "$tp/components.tsv" | while IFS="$(printf '\t')" read -r key name version license link url sha256 archive; do
    file="$tp/sources/$archive"
    [ -f "$file" ] || { echo "$file not found ($name $version)" >&2; exit 1; }
    [ "$(sum "$file")" = "$sha256" ] || { echo "checksum mismatch: $file" >&2; exit 1; }
done

stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
dir="$stage/kompou-gnome-sources"
cp -R "$tp/sources" "$dir"
cp "$tp/components.tsv" "$dir/"
cat > "$dir/README.txt" <<'EOF'
The sources of the LGPL libraries that kompou (the gnome backend) loads, with everything to build them again.

components.tsv    each library: name, version, license, how kompou links it, the archive's URL and SHA-256
*.tar.*, *.zip    the source archives (GLib's subprojects and the Meson wrap patches of libffi and PCRE2 included)
patches/          the patches applied to msitools (libmsi)
build-deps.sh     the script that built them: sh build-deps.sh <prefix> <work-dir>

build-deps.sh downloads the archives itself; to build from these copies instead, put the archives of
download.gnome.org in <work-dir> and the others (libffi, PCRE2, proxy-libintl and the *_patch.zip files) in
<work-dir>/packagecache first: an archive that is already there is used when its SHA-256 matches. The libraries
can be replaced: kompou loads them as shared libraries from the directory they are installed in.
EOF
tar czf "$out" -C "$stage" kompou-gnome-sources
echo "wrote $out"
