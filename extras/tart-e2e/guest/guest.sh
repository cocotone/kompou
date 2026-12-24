#!/bin/bash
# The part of tart-e2e.sh that runs in the VM: installs e2e/in/package.pkg (or the package of package.dmg), checks it,
# uninstalls it, and writes what it found to e2e/results. Runs with the bash 3.2 and the tools of macOS alone.
# Exit code: 0 passed, 1 a check failed, 2 the package cannot be tested.
set -u
cd "$(dirname "$0")" || exit 2
results=$PWD/results
mkdir -p "$results"
failed=""

step() {
  line="      $1 "
  while [ ${#line} -lt 36 ]; do line="$line."; done
  printf '%s ' "$line"
}
problem() {
  echo "failed"
  echo "error: $*"
  exit 2
}
# The first lines of a list, indented; all of it is in the results.
show() {
  head -n 10 "$1" | sed 's/^/          /'
  local n
  n=$(($(wc -l < "$1")))
  [ "$n" -le 10 ] || echo "          ... $((n - 10)) more in $(basename "$1")"
}
count() { echo $(($(wc -l < "$1"))); }

# ---- the package
if [ -f in/package.dmg ]; then
  step "open the disk image"
  hdiutil verify -quiet in/package.dmg || problem "hdiutil verify refuses the image"
  mkdir -p mnt
  hdiutil attach -quiet -readonly -nobrowse -mountpoint "$PWD/mnt" in/package.dmg < /dev/null || problem "the image cannot be attached"
  found=()
  for p in mnt/*.pkg; do
    case $(basename "$p") in
      "*.pkg") ;;
      "Uninstall "*) [ -f in/uninstall.pkg ] || cp "$p" in/uninstall.pkg ;;
      *) found+=("$p") ;;
    esac
  done
  [ ${#found[@]} -eq 1 ] || problem "the image must have one package besides the uninstaller, it has ${#found[@]}"
  name=$(basename "${found[0]}")
  cp "${found[0]}" in/package.pkg
  hdiutil detach -quiet "$PWD/mnt"
  echo "ok ($name)"
fi
step "read the package"
pkgutil --expand-full in/package.pkg expanded > "$results/expand.txt" 2>&1 || problem "pkgutil cannot expand the package: $(cat "$results/expand.txt")"
rm -f "$results/expand.txt"
attribute() { xmllint --xpath "string($2)" "$1" 2> /dev/null; }
# A package for the home folder alone (product.scope "perUser") installs there without root, any other for the computer.
root="" target=/ as_root=sudo
if [ -f expanded/Distribution ] && [ "$(attribute expanded/Distribution '//domains/@enable_localSystem')" = false ] \
  && [ "$(attribute expanded/Distribution '//domains/@enable_currentUserHome')" = true ]; then
  root=$HOME target=CurrentUserHomeDirectory as_root=""
fi
signature=$(pkgutil --check-signature in/package.pkg | sed -n 's/^ *Status: //p')
echo "ok (${root:+for one user, }${signature:-signature unknown})"

receipts() { pkgutil --volume "${root:-/}" --pkgs 2> /dev/null | LC_ALL=C sort; }
# The files and folders in the places where packages install, without what macOS writes there on its own (noise.txt).
# Of the home folder only what packages use: macOS writes to the rest of ~/Library all the time.
snapshot() {
  local places=(/Applications /Library /Users/Shared /opt /private/etc /usr/local "$HOME/Applications" "$HOME/Desktop" "$HOME/Documents")
  local folder
  for folder in "Application Support" Audio ColorPickers Extensions Fonts Frameworks "Input Methods" "Internet Plug-Ins" LaunchAgents \
    PreferencePanes Preferences QuickLook "Screen Savers" Services; do
    places+=("$HOME/Library/$folder")
  done
  sudo find -x "${places[@]}" -print 2> /dev/null | grep -Ev -f noise.txt | LC_ALL=C sort
}
# What is in the second list alone, without what is below another entry of it.
new_entries() {
  LC_ALL=C comm -13 "$1" "$2" | awk '{ if (top != "" && index($0, top "/") == 1) next; top = $0; print }'
}
grep -Ev '^(#|$)' noise.txt > noise.tmp && mv noise.tmp noise.txt

receipts > receipts.before
snapshot > files.before

# ---- install
step "install"
start=$SECONDS
if ! $as_root installer -pkg in/package.pkg -target "$target" > "$results/install.txt" 2>&1; then
  echo "failed"
  show "$results/install.txt"
  sudo cp /var/log/install.log "$results/install.log" && sudo chown "$(id -un)" "$results/install.log"
  exit 1
fi
receipts | LC_ALL=C comm -13 receipts.before - > receipts.new
echo "ok ($((SECONDS - start)) s)"

# ---- check: the files of every package that has a new receipt
step "check"
: > "$results/problems.txt"
: > "$results/installed.txt"
: > paths
: > jobs.txt
while IFS= read -r -d '' info; do
  id=$(attribute "$info" /pkg-info/@identifier)
  grep -Fxq "$id" receipts.new || continue
  echo "receipt $id $(attribute "$info" /pkg-info/@version)" >> "$results/installed.txt"
  payload=$(dirname "$info")/Payload
  [ -d "$payload" ] || continue
  location=$(attribute "$info" /pkg-info/@install-location)
  location=${location%/}
  while IFS= read -r -d '' entry; do
    from=$payload/${entry#./}
    to=$root$location/${entry#./}
    if [ -L "$from" ]; then
      if [ ! -L "$to" ]; then echo "missing: $to"
      elif [ "$(readlink "$from")" != "$(readlink "$to")" ]; then echo "another target: $to"; fi >> "$results/problems.txt"
    elif ! sudo test -f "$to"; then
      echo "missing: $to" >> "$results/problems.txt"
    elif ! sudo cmp -s "$from" "$to"; then
      echo "other content: $to" >> "$results/problems.txt"
    fi
    printf '%s\n' "$to" >> paths
    sudo stat -f '%Sp %Su:%Sg %N' "$to" >> "$results/installed.txt" 2> /dev/null
    case $to in
      */Library/LaunchDaemons/*.plist) printf 'system/%s\n' "$(/usr/libexec/PlistBuddy -c 'Print :Label' "$from" 2> /dev/null)" >> jobs.txt ;;
      */Library/LaunchAgents/*.plist)
        label=$(/usr/libexec/PlistBuddy -c 'Print :Label' "$from" 2> /dev/null)
        printf 'gui/%s/%s\nuser/%s/%s\n' "$UID" "$label" "$UID" "$label" >> jobs.txt
        ;;
    esac
  done < <(cd "$payload" && find . \( -type f -o -type l \) -print0)
done < <(find expanded -name PackageInfo -print0)
[ -s receipts.new ] || echo "no receipt: nothing was installed" >> "$results/problems.txt"
if [ -s "$results/problems.txt" ]; then
  failed=yes
  echo "failed ($(count "$results/problems.txt") of $(count paths) files)"
  show "$results/problems.txt"
else
  echo "ok ($(count paths) files, $(count receipts.new) receipts)"
fi

# ---- uninstall
step "uninstall"
if [ ! -f in/uninstall.pkg ]; then
  echo "skipped (no uninstaller)"
else
  start=$SECONDS
  if ! $as_root installer -pkg in/uninstall.pkg -target "$target" > "$results/uninstall.txt" 2>&1; then
    failed=yes
    echo "failed"
    show "$results/uninstall.txt"
  else
    {
      while IFS= read -r path; do
        if sudo test -e "$path" || sudo test -L "$path"; then printf 'file: %s\n' "$path"; fi
      done < paths
      receipts | LC_ALL=C comm -12 receipts.new - | sed 's/^/receipt: /'
      while IFS= read -r job; do
        if sudo launchctl print "$job" > /dev/null 2>&1; then echo "job of launchd: $job"; fi
      done < jobs.txt
    } > "$results/remaining.txt"
    if [ -s "$results/remaining.txt" ]; then
      failed=yes
      echo "failed ($(count "$results/remaining.txt") still there)"
      show "$results/remaining.txt"
    else
      echo "ok ($((SECONDS - start)) s)"
    fi
  fi

  # What else is new: a warning, because macOS writes files at any time.
  step "leftovers"
  snapshot > files.after
  new_entries files.before files.after > "$results/leftovers.txt"
  if [ -s "$results/leftovers.txt" ]; then
    echo "warning ($(count "$results/leftovers.txt"))"
    show "$results/leftovers.txt"
  else
    echo "ok (none)"
  fi
fi
sudo cp /var/log/install.log "$results/install.log" && sudo chown "$(id -un)" "$results/install.log"
find "$results" -type f -size 0 -delete
[ -z "$failed" ] || exit 1
