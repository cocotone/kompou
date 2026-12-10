#!/bin/sh
# Puts the gnome backend's shared libraries next to an installed kompou:
# the libraries of <prefix>/lib that kompou loads, directly or through each other, are copied to <lib-dir>, and every
# reference to <prefix> goes. `cmake --install` runs it (porting/common/gnome/Backend.cmake) after it has installed
# kompou to bin/ with its install rpath (macOS @executable_path/../lib, Linux $ORIGIN/../lib).
#
#   sh bundle.sh <prefix> <kompou> <lib-dir>
#
# - macOS: each library's install name becomes @rpath/<name> (with @loader_path as its own rpath), and the references
#   of kompou and the libraries to <prefix>/lib become @rpath/<name>. install_name_tool breaks the signatures, so each
#   file is signed again ad hoc (the distribution signs them with its Developer ID: Phase 7). The libraries stay
#   replaceable (LGPL): replace one in <lib-dir> and sign it again.
# - Linux: the libraries are copied under the names kompou asks for (their SONAME). kompou's DT_RPATH
#   ($ORIGIN/../lib) also applies to the libraries' own dependencies (they have no rpath of their own).
#
# It fails when kompou still refers to <prefix> afterwards.
set -eu
[ $# -eq 3 ] || { echo "usage: sh bundle.sh <prefix> <kompou> <lib-dir>" >&2; exit 2; }
prefix=$(cd "$1/lib" && pwd -P)
kompou=$2
libdir=$3
mkdir -p "$libdir"

# The libraries of <prefix>/lib a file refers to (one per line: the reference as written).
case $(uname -s) in
    Darwin)
        refs() { otool -L "$1" | tail -n +2 | awk '{print $1}' | grep "^$prefix/" || true; }
        ;;
    *)
        refs() {
            readelf -d "$1" | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p' | while read -r n; do
                [ ! -e "$prefix/$n" ] || echo "$n"
            done
        }
        ;;
esac

# The closure from kompou.
todo=$(refs "$kompou")
done_list=
while [ -n "$todo" ]; do
    next=
    for r in $todo; do
        name=$(basename "$r")
        case " $done_list " in *" $name "*) continue ;; esac
        done_list="$done_list $name"
        rm -f "$libdir/$name"
        cp -L "$prefix/$name" "$libdir/$name"
        chmod u+w "$libdir/$name"
        next="$next $(refs "$prefix/$name")"
    done
    todo=$next
done

if [ "$(uname -s)" = Darwin ]; then
    relink() {  # file: references to <prefix>/lib/<name> become @rpath/<name>
        for r in $(refs "$1"); do install_name_tool -change "$r" "@rpath/$(basename "$r")" "$1" 2>/dev/null; done
    }
    for name in $done_list; do
        f="$libdir/$name"
        install_name_tool -id "@rpath/$name" "$f" 2>/dev/null
        relink "$f"
        otool -l "$f" | grep -q "path @loader_path " || install_name_tool -add_rpath @loader_path "$f" 2>/dev/null
        codesign --force --sign - "$f" 2>/dev/null
    done
    relink "$kompou"
    codesign --force --sign - "$kompou" 2>/dev/null
    left=$(otool -L "$kompou" $(for n in $done_list; do echo "$libdir/$n"; done) | grep "$prefix/" || true)
    rpaths=$(otool -l "$kompou" | grep " path " | grep "$prefix" || true)
else
    left=$(for n in $done_list; do refs "$libdir/$n"; done | grep "^/" || true)
    # A library with an rpath of its own (DT_RUNPATH) would not use the one of kompou for its dependencies.
    rpaths=$(for f in "$kompou" $(for n in $done_list; do echo "$libdir/$n"; done); do
        readelf -d "$f" | grep -E "\((RUN)?PATH\)" | grep -v "Library rpath: \[\$ORIGIN/../lib\]" | sed "s|^|$f: |"
    done || true)
fi
if [ -n "$left$rpaths" ]; then
    echo "bundle.sh: still refers to $prefix, or an unexpected rpath:" >&2
    echo "$left$rpaths" >&2
    exit 1
fi
echo "bundle.sh: $(echo $done_list | wc -w | tr -d ' ') libraries in $libdir"
