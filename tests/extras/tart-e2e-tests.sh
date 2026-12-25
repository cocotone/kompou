#!/bin/sh
# extras/tart-e2e without a VM: the scripts parse, the comparison of two versions works, and wrong input ends with exit code 2 and a message before a VM starts.
# A stand-in for tart, first on the PATH, has no image and fails the test when it is asked for a VM.
#
#   tests/extras/tart-e2e-tests.sh <work folder>
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
tool="$root/extras/tart-e2e/tart-e2e.sh"
rm -rf "$1"
mkdir -p "$1/bin"
work=$(cd "$1" && pwd)
failed=0

sh -n "$tool" || failed=1
bash -n "$root/extras/tart-e2e/guest/guest.sh" || failed=1

cat > "$work/bin/tart" << END
#!/bin/sh
case \$1 in
  list) ;;
  --version) echo 0 ;;
  *) echo "tart \$*" >> "$work/started" ;;
esac
END
chmod 755 "$work/bin/tart"
PATH="$work/bin:$PATH"
export PATH
: > "$work/app.pkg"
: > "$work/app.txt"

# only_in of guest.sh: what the previous version alone has.
eval "$(sed -n '/^only_in() {/p' "$root/extras/tart-e2e/guest/guest.sh")"
printf '/a/Readme.txt\n/a/old.txt\n' > "$work/previous"
printf '/a/README.txt\n/a/new.txt\n' > "$work/package"
: > "$work/empty"
only() {
  actual=$(only_in "$work/$1" "$work/$2" | tr '\n' ' ')
  [ "$actual" = "$3" ] || { echo "FAILED: only_in $1 $2: \"$actual\", expected \"$3\""; failed=1; }
}
only previous package "/a/old.txt "
only previous empty "/a/Readme.txt /a/old.txt "
only empty package ""

# expect <exit code> <text of the output> <arguments>...
expect() {
  code=$1 text=$2
  shift 2
  out=$("$tool" "$@" 2>&1)
  actual=$?
  if [ "$actual" -ne "$code" ] || ! printf '%s\n' "$out" | grep -Fq -- "$text"; then
    echo "FAILED: tart-e2e.sh $*: exit code $actual, expected $code and \"$text\":"
    printf '%s\n' "$out"
    failed=1
  fi
}
expect 0 "usage: tart-e2e.sh" --help
expect 2 "usage: tart-e2e.sh"
expect 2 "unknown option --nothing" --nothing "$work/app.pkg"
expect 2 "--image needs a value" "$work/app.pkg" --image
expect 2 "missing.pkg not found" "$work/missing.pkg"
expect 2 "is not a .pkg or a .dmg" "$work/app.txt"
expect 2 "one package at a time" "$work/app.pkg" "$work/app.pkg"
expect 2 "missing.pkg not found" --uninstaller "$work/missing.pkg" "$work/app.pkg"
expect 2 "missing.dmg not found" --previous "$work/missing.dmg" "$work/app.pkg"
expect 2 "missing.pkg not found" --home "$work/missing.pkg"
expect 2 "--home and --hand do not go together" --hand --home "$work/app.pkg"
expect 2 "missing.pkg not found" --hand "$work/missing.pkg"
expect 2 "--quarantine needs --hand" --quarantine "$work/app.pkg"
expect 2 "missing.pkg not found" --quarantine --hand "$work/missing.pkg"
expect 2 "app.txt is not a .pkg or a .dmg" --previous "$work/app.txt" "$work/app.pkg"
# An Intel Mac stops one check earlier.
if [ "$(sysctl -n hw.optional.arm64 2> /dev/null)" = 1 ]; then
  expect 2 "tart pull some/image" --image some/image "$work/app.pkg"
fi
if [ -e "$work/started" ]; then
  echo "FAILED: a VM was asked for:"
  cat "$work/started"
  failed=1
fi
exit "$failed"
