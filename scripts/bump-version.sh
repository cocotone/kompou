#!/bin/sh
# Changes the Kompou version: project(VERSION) in CMakeLists.txt, the one place it is set. Everything else (the
# code's KOMPOU_VERSION, the CA host's version resource, the release package names, and the version the release
# workflows check) is derived from it. The same as scripts/bump-version.bat (tools/bump-version.ps1), for macOS and
# Linux.
#
#   sh scripts/bump-version.sh                                show the current version
#   sh scripts/bump-version.sh major|minor|patch|x.y.z [--dry-run]
#
# major, minor and patch raise that part and reset the parts after it (0.1.3 minor -> 0.2.0). x.y.z sets the version
# directly. The new version must be higher than the current one, each part at most 65535 (a part of a Windows
# FILEVERSION), and the tag v<version> must not exist locally. --dry-run prints the change without writing it.
# Nothing is committed or tagged: the tag v<version> is made when the release workflows publish the release.
set -eu
cd "$(dirname "$0")/.."

usage="usage: bump-version [major|minor|patch|x.y.z] [--dry-run]"
fail() {
  printf 'bump-version: %s\n' "$*" >&2
  exit 1
}

bump=
dry_run=no
for a in "$@"; do
  case $a in
    --dry-run | -DryRun) dry_run=yes ;;
    -h | --help)
      echo "$usage"
      exit 0
      ;;
    *)
      [ -z "$bump" ] || fail "unexpected argument '$a' ($usage)"
      bump=$a
      ;;
  esac
done

file=CMakeLists.txt
[ -f "$file" ] || fail "$file not found"
# project(kompou VERSION x.y.z), across lines: the version and the number of the line it is on.
found=$(awk '
  { s = s $0 "\n" }
  END {
    if (!match(s, /project\(kompou[ \t\r\n]+VERSION[ \t\r\n]+[0-9]+\.[0-9]+\.[0-9]+/)) exit 1
    upto = substr(s, 1, RSTART + RLENGTH - 1)
    match(upto, /[0-9]+\.[0-9]+\.[0-9]+$/)
    version = substr(upto, RSTART, RLENGTH)
    line = 1 + gsub(/\n/, "", upto)
    print version, line
  }' "$file") || fail "project(kompou VERSION x.y.z) not found in $file"
current=${found% *}
line=${found#* }

[ -n "$bump" ] || { echo "$current"; exit 0; }

not_a_version() { fail "'$bump' is not major, minor, patch or a version x.y.z"; }
# num <variable> <digits>: the part as a decimal number (leading zeros dropped, as sh would read 010 as octal), at
# most 65535. No subshell, so that fail stops the script.
num() {
  case $2 in "" | *[!0-9]*) not_a_version ;; esac
  _n=$2
  while :; do case $_n in 0?*) _n=${_n#0} ;; *) break ;; esac; done
  [ ${#_n} -le 5 ] && [ "$_n" -le 65535 ] || fail "each part of the version must be at most 65535"
  eval "$1=\$_n"
}
# parse <prefix> <x.y.z>: sets <prefix>1, <prefix>2 and <prefix>3.
parse() {
  case $2 in *.*.*.* | *[!0-9.]*) not_a_version ;; *.*.*) ;; *) not_a_version ;; esac
  _rest=${2#*.}
  num "${1}1" "${2%%.*}"
  num "${1}2" "${_rest%%.*}"
  num "${1}3" "${_rest#*.}"
}
parse cur "$current"

case $(printf '%s' "$bump" | tr '[:upper:]' '[:lower:]') in
  major) new1=$((cur1 + 1)) new2=0 new3=0 ;;
  minor) new1=$cur1 new2=$((cur2 + 1)) new3=0 ;;
  patch) new1=$cur1 new2=$cur2 new3=$((cur3 + 1)) ;;
  *) parse new "${bump#[vV]}" ;;
esac
for p in "$new1" "$new2" "$new3"; do [ "$p" -le 65535 ] || fail "each part of the version must be at most 65535"; done
next="$new1.$new2.$new3"

if [ "$new1" -ne "$cur1" ]; then [ "$new1" -gt "$cur1" ]
elif [ "$new2" -ne "$cur2" ]; then [ "$new2" -gt "$cur2" ]
else [ "$new3" -gt "$cur3" ]
fi || fail "$next is not higher than the current version $current"

if command -v git > /dev/null 2>&1 && [ -n "$(git tag -l "v$next" 2> /dev/null)" ]; then
  fail "tag v$next already exists"
fi

if [ "$dry_run" = yes ]; then
  echo "bump-version: $current -> $next (dry run, $file not changed)"
  exit 0
fi

# Only the version digits change, on their line; line endings and the rest of the file stay as they are. Written
# back into the same file, so that its permissions stay.
tmp=$(mktemp "${TMPDIR:-/tmp}/bump-version.XXXXXX")
trap 'rm -f "$tmp"' EXIT
awk -v n="$line" -v old="$current" -v new="$next" '
  NR == n {
    i = index($0, old)
    if (i) $0 = substr($0, 1, i - 1) new substr($0, i + length(old))
  }
  { print }' "$file" > "$tmp"
cat "$tmp" > "$file"

echo "bump-version: $current -> $next ($file)"
echo "Next: rebuild (cmake picks up the new version on its next configure), commit, and start the"
echo "release workflow with version $next."
