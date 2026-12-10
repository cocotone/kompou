#!/bin/sh
# The gnome backend's dependencies: libmsi (msitools) and libgcab with
# GLib, libgsf and libxml2, built from pinned source archives (their SHA-256 below) without a package manager, with the
# patches of patches/ applied to msitools. porting/common/gnome/Backend.cmake runs it at configure time; the archives
# and this script are also what the LGPL source offer is made from.
#
#   sh build-deps.sh <prefix> <work-dir> [--libmsi-only]
#
# --libmsi-only builds just libmsi (with patches/) against the GLib and libgsf already found by
# pkg-config, e.g. MSYS2's packages on Windows.
#
# Needs: a C compiler, make, perl, m4, Python 3 with meson and ninja on PATH (pip install meson ninja),
# and pkg-config (or `pip install pkgconf`). GNU bison 3 is built here when the one on PATH is older
# (macOS ships 2.3). Subprojects of GLib (libffi, PCRE2, proxy-libintl) come from GLib's wrap files: libffi and PCRE2
# always (--force-fallback-for), not the system's, so that what kompou loads is the same on every machine.
#
# Into <prefix>/share/kompou-third-party/ it writes what porting/common/tools/third-party.mjs and the LGPL source offer
# need: components.tsv (each component that kompou loads or that is linked into one of them: name, version, SPDX
# license, how it is linked, the archive's URL and SHA-256), licenses/<key>/ (their license texts) and sources/ (the
# archives, the wrap patches, this script and patches/: everything to build the prefix again).
set -eu

only_libmsi=; [ "${3:-}" = --libmsi-only ] && only_libmsi=1
prefix=$(cd "$1" 2>/dev/null && pwd || (mkdir -p "$1" && cd "$1" && pwd))
work=$(mkdir -p "$2" && cd "$2" && pwd)
here=$(cd "$(dirname "$0")" && pwd)
export PKG_CONFIG_PATH="$prefix/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
export PATH="$work/tools/bin:$PATH"

# name, URL, SHA-256 (checked against the .sha256sum files that download.gnome.org publishes)
fetch() {
    file="$work/$(basename "$2")"
    [ -f "$file" ] || curl -sfL -o "$file" "$2"
    sum=$( (shasum -a 256 "$file" 2>/dev/null || sha256sum "$file") | cut -d' ' -f1)
    if [ "$sum" != "$3" ]; then echo "checksum mismatch: $file ($sum)" >&2; exit 1; fi
    rm -rf "$work/$1" && mkdir -p "$work/$1" && tar xf "$file" -C "$work/$1" --strip-components 1
}

if [ -z "$only_libmsi" ]; then
fetch glib https://download.gnome.org/sources/glib/2.90/glib-2.90.2.tar.xz \
    edf473b4f5ee70a31d2410622ee605dc4a2c8c46dbc0ec53c9abbaf3960232fd
fetch libxml2 https://download.gnome.org/sources/libxml2/2.15/libxml2-2.15.4.tar.xz \
    98087fd181d9070724f3fbc65c7377db03038eb92bd882374daff44940138821
fetch libgsf https://download.gnome.org/sources/libgsf/1.14/libgsf-1.14.61.tar.xz \
    59698b8fdf3db2dae03bb492826168dd9073ff762ccc11e980306aabe97087aa
fetch gcab https://download.gnome.org/sources/gcab/1.6/gcab-1.6.tar.xz \
    2f0c9615577c4126909e251f9de0626c3ee7a152376c15b5544df10fc87e560b
fi
fetch msitools https://download.gnome.org/sources/msitools/0.106/msitools-0.106.tar.xz \
    1ed34279cf8080f14f1b8f10e649474125492a089912e7ca70e59dfa2e5a659b

if ! bison --version 2>/dev/null | head -1 | grep -q ' 3\.'; then
    fetch bison https://ftp.gnu.org/gnu/bison/bison-3.8.2.tar.xz \
        9bba0214ccf7f1079c5d59210045227bcf619519840ebfa80cd3849cff5a5bf2
    (cd "$work/bison" && ./configure --prefix="$work/tools" --disable-nls >/dev/null && make -j4 >/dev/null && make install >/dev/null)
fi

meson_build() {  # dir, options...
    dir=$1; shift
    (cd "$work/$dir" && meson setup _build --prefix="$prefix" --libdir=lib --buildtype=release "$@" >/dev/null &&
        ninja -C _build install >/dev/null)
    echo "built $dir"
}

if [ -z "$only_libmsi" ]; then
# Meson downloads GLib's subprojects into subprojects/packagecache unless they are there (<work-dir>/packagecache: the
# copies of a source offer, see source-offer.sh).
[ ! -d "$work/packagecache" ] || cp -R "$work/packagecache" "$work/glib/subprojects/"
meson_build glib --force-fallback-for=libffi,libpcre2-8 -Ddefault_library=shared -Dintrospection=disabled -Dtests=false -Dman-pages=disabled \
    -Ddocumentation=false -Dnls=disabled -Dlibelf=disabled -Dglib_debug=disabled -Dsysprof=disabled \
    -Dlibmount=disabled -Dselinux=disabled -Dxattr=false
meson_build libxml2 -Dpython=disabled -Dhttp=disabled -Dicu=disabled -Dzlib=enabled -Ddocs=disabled
(cd "$work/libgsf" && ./configure --prefix="$prefix" --libdir="$prefix/lib" --disable-introspection --without-gdk-pixbuf \
    --without-bz2 --disable-nls --disable-static >/dev/null && make -j4 >/dev/null && make install >/dev/null)
echo "built libgsf"
meson_build gcab -Ddocs=false -Dintrospection=false -Dnls=false -Dvapi=false -Dtests=false
fi
for p in "$here"/patches/*.patch; do (cd "$work/msitools" && patch -p1 < "$p" >/dev/null); done
meson_build msitools -Dintrospection=false

# ---- share/kompou-third-party/
tp="$prefix/share/kompou-third-party"
rm -rf "$tp" && mkdir -p "$tp/licenses" "$tp/sources/patches"
printf 'key\tname\tversion\tlicense\tlink\turl\tsha256\tarchive\n' > "$tp/components.tsv"
# key, name, version, SPDX license, link (dynamic: a shared library of lib/; static:<key>: inside that one), URL,
# SHA-256, the archive (relative to $work: copied to sources/), then the license files (relative to $work;
# path=name copies it under another name).
record() {
    key=$1; printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' "$1" "$2" "$3" "$4" "$5" "$6" "$7" "$(basename "$8")" \
        >> "$tp/components.tsv"
    cp "$work/$8" "$tp/sources/"
    shift 8
    mkdir -p "$tp/licenses/$key"
    for f in "$@"; do
        case $f in
            *=*) cp -R "$work/${f%%=*}" "$tp/licenses/$key/${f#*=}" ;;
            *) cp -R "$work/$f" "$tp/licenses/$key/" ;;
        esac
    done
}
wrap() {  # subproject, key of its .wrap
    sed -n "s/^$2 *= *//p" "$work/glib/subprojects/$1.wrap"
}
version_of() {  # the version in a wrap's directory name (libffi-3.5.2 -> 3.5.2)
    wrap "$1" directory | sed 's/^.*-//'
}

if [ -z "$only_libmsi" ]; then
record glib GLib 2.90.2 LGPL-2.1-or-later dynamic \
    https://download.gnome.org/sources/glib/2.90/glib-2.90.2.tar.xz \
    edf473b4f5ee70a31d2410622ee605dc4a2c8c46dbc0ec53c9abbaf3960232fd glib-2.90.2.tar.xz glib/COPYING glib/LICENSES
# GLib's subprojects that end up in the prefix: libffi (a shared library), PCRE2 (linked into libglib) and
# proxy-libintl (a shared library, where the C library has no gettext: macOS).
for sub in libffi pcre2 proxy-libintl; do
    dir=glib/subprojects/$(wrap $sub directory)
    case $sub in
        libffi) [ -n "$(ls "$prefix"/lib/libffi.* 2>/dev/null)" ] || continue
            name=libffi; license=MIT; link=dynamic; files="$dir/LICENSE" ;;
        pcre2) name=PCRE2; license="BSD-3-Clause WITH PCRE2-exception"; link=static:glib; files="$dir/LICENCE.md" ;;
        proxy-libintl) [ -n "$(ls "$prefix"/lib/libintl.* 2>/dev/null)" ] || continue
            name=proxy-libintl; license=LGPL-2.0-or-later; link=dynamic; files="$dir/COPYING" ;;
    esac
    record "$sub" "$name" "$(version_of $sub)" "$license" "$link" "$(wrap $sub source_url)" "$(wrap $sub source_hash)" \
        "glib/subprojects/packagecache/$(wrap $sub source_filename)" $files
    patch_file=$(wrap $sub patch_filename)
    [ -z "$patch_file" ] || cp "$work/glib/subprojects/packagecache/$patch_file" "$tp/sources/"
done
record libxml2 libxml2 2.15.4 MIT dynamic \
    https://download.gnome.org/sources/libxml2/2.15/libxml2-2.15.4.tar.xz \
    98087fd181d9070724f3fbc65c7377db03038eb92bd882374daff44940138821 libxml2-2.15.4.tar.xz libxml2/Copyright
record libgsf libgsf 1.14.61 LGPL-2.1-only dynamic \
    https://download.gnome.org/sources/libgsf/1.14/libgsf-1.14.61.tar.xz \
    59698b8fdf3db2dae03bb492826168dd9073ff762ccc11e980306aabe97087aa libgsf-1.14.61.tar.xz libgsf/COPYING
record gcab gcab 1.6 LGPL-2.1-or-later dynamic \
    https://download.gnome.org/sources/gcab/1.6/gcab-1.6.tar.xz \
    2f0c9615577c4126909e251f9de0626c3ee7a152376c15b5544df10fc87e560b gcab-1.6.tar.xz gcab/COPYING
fi
# msitools has no COPYING: its copyright file (libmsi: LGPL-2.1+) and the LGPL 2.1 text of gcab (not with
# --libmsi-only, which does not fetch gcab).
lgpl=; [ -n "$only_libmsi" ] || lgpl=gcab/COPYING=COPYING.LGPL-2.1
record msitools "msitools (libmsi)" 0.106 LGPL-2.1-or-later dynamic \
    https://download.gnome.org/sources/msitools/0.106/msitools-0.106.tar.xz \
    1ed34279cf8080f14f1b8f10e649474125492a089912e7ca70e59dfa2e5a659b msitools-0.106.tar.xz msitools/copyright $lgpl
cp "$0" "$tp/sources/build-deps.sh"
cp "$here"/patches/*.patch "$tp/sources/patches/"
echo "done: $prefix"
