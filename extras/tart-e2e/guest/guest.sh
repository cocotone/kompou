#!/bin/bash
# The part of tart-e2e.sh that runs in the VM: installs e2e/in/package.pkg (or the package of package.dmg), checks it,
# uninstalls it, and writes what it found to e2e/results. With e2e/in/previous.pkg (or .dmg), installs that one first and the
# package over it. With --home, installs into the home folder. With --hand, puts the files into the folder Downloads and
# waits until somebody has installed them with the mouse; with --quarantine too, as files that were downloaded. Runs with the bash 3.2 and the tools of macOS alone.
# Exit code: 0 passed, 1 a check failed, 2 the package cannot be tested.
set -u
cd "$(dirname "$0")" || exit 2
results=$PWD/results
mkdir -p "$results"
failed="" home="" hand="" quarantine=""
for option; do
  case $option in
    --home) home=yes ;;
    --hand) hand=yes ;;
    --quarantine) quarantine=yes ;;
  esac
done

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

# ---- the packages
# open_image <name>: in/<name>.pkg from in/<name>.dmg, and the uninstaller of the package to test.
open_image() {
  hdiutil verify -quiet "in/$1.dmg" || problem "hdiutil verify refuses the image"
  mkdir -p mnt
  hdiutil attach -quiet -readonly -nobrowse -mountpoint "$PWD/mnt" "in/$1.dmg" < /dev/null || problem "the image cannot be attached"
  local p found=()
  for p in mnt/*.pkg; do
    case $(basename "$p") in
      "*.pkg") ;;
      "Uninstall "*) [ "$1" != package ] || [ -f in/uninstall.pkg ] || cp "$p" in/uninstall.pkg ;;
      *) found+=("$p") ;;
    esac
  done
  [ ${#found[@]} -eq 1 ] || problem "the image must have one package besides the uninstaller, it has ${#found[@]}"
  image_package=$(basename "${found[0]}")
  cp "${found[0]}" "in/$1.pkg"
  hdiutil detach -quiet "$PWD/mnt"
}
attribute() { xmllint --xpath "string($2)" "$1" 2> /dev/null; }
# read_package <name>: expands in/<name>.pkg to expanded.<name>, and sets where it installs: in the home folder, without root, a
# package for one user alone (product.scope "perUser"), and with --home one that can do both ("perUserOrMachine"); any
# other for the computer. With --hand, Installer asks where the one that can do both goes (either=yes).
read_package() {
  local log can_home=""
  log=$(pkgutil --expand-full "in/$1.pkg" "expanded.$1" 2>&1) || problem "pkgutil cannot expand the package: $log"
  root="" target=/ as_root=sudo
  [ "$(attribute "expanded.$1/Distribution" '//domains/@enable_currentUserHome')" != true ] || can_home=yes
  [ -z "$home" ] || [ -n "$can_home" ] || problem "--home: the package installs for the computer only"
  if [ -n "$home" ] || { [ -n "$can_home" ] && [ "$(attribute "expanded.$1/Distribution" '//domains/@enable_localSystem')" = false ]; }; then
    root=$HOME target=CurrentUserHomeDirectory as_root="" can_home=""
  fi
  local signature
  signature=$(pkgutil --check-signature "in/$1.pkg" | sed -n 's/^ *Status: //p')
  either=$can_home
  if [ -n "$hand" ]; then can_home=${either:+Installer asks where}; else can_home=${either:+for the computer; --home tests the home folder}; fi
  about="${root:+for one user, }${can_home:+$can_home; }${signature:-signature unknown}"
}

previous=""
if [ -f in/previous.dmg ]; then
  step "open the previous image"
  open_image previous
  echo "ok ($image_package)"
fi
if [ -f in/package.dmg ]; then
  step "open the disk image"
  open_image package
  echo "ok ($image_package)"
fi
if [ -f in/previous.pkg ]; then
  previous=yes
  step "read the previous version"
  read_package previous
  echo "ok ($about)"
  previous_root=$root
fi
step "read the package"
read_package package
[ -z "$previous" ] || [ "$root" = "$previous_root" ] \
  || problem "the previous version and the package must both install for the computer, or both for one user"
echo "ok ($about)"

receipts_of() { pkgutil --volume "${1:-/}" --pkgs 2> /dev/null | LC_ALL=C sort; }
receipts() { receipts_of "$root"; }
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
receipts_of "$HOME" > receipts.home
snapshot > files.before

# Finder shows the folder to the user who is logged in at the screen: the VM may still be logging in.
if [ -n "$hand" ]; then
  tries=0
  until [ "$(stat -f %Su /dev/console)" = "$(id -un)" ] && pgrep -qx Dock; do
    tries=$((tries + 1))
    [ "$tries" -lt 60 ] || { echo "error: --hand: $(id -un) is not logged in at the screen of the VM"; exit 2; }
    sleep 1
  done
fi
# Images for tests have Gatekeeper turned off. Turned on again, it allows the App Store alone; a new Mac also allows known
# developers. spctl does not change that since macOS 15, so this writes to its rules, all of which are enabled on a new Mac. That
# works in an image with System Integrity Protection turned off, or whose Gatekeeper is as on a new Mac.
gatekeeper_is_on() {
  local status
  status=$(spctl --status --verbose 2>&1)
  case $status in *"assessments enabled"*"developer id enabled"*) ;; *) return 1 ;; esac
}
if [ -n "$quarantine" ]; then
  step "turn on Gatekeeper"
  if ! gatekeeper_is_on; then
    sudo spctl --global-enable > /dev/null 2>&1
    sudo sqlite3 /var/db/SystemPolicyConfiguration/SystemPolicy "UPDATE authority SET disabled = 0" 2> /dev/null
    sudo killall syspolicyd 2> /dev/null
    sleep 2
    gatekeeper_is_on || problem "Gatekeeper does not allow known developers as on a new Mac: $(spctl --status --verbose 2>&1 | tr '\n' ' ')"
  fi
  echo "ok"
fi
# run_installer <name> <file>: installs in/<name>.pkg; what installer prints goes to the file. With --hand, somebody does it with
# the mouse.
run_installer() {
  if [ -z "$hand" ]; then
    $as_root installer -pkg "in/$1.pkg" -target "$target" > "$2" 2>&1
  else
    by_hand "$1"
  fi
}
# put <name>: the file with the name it has on the Mac of the user, into Downloads. With --quarantine, it gets the mark that
# Safari gives a download.
put() {
  local file=in/$1.pkg to
  to=$HOME/Downloads/$(cat "in/$1.name")
  [ ! -f "in/$1.dmg" ] || file=in/$1.dmg
  cp "$file" "$to" || problem "cannot copy to the folder Downloads of the VM"
  [ -z "$quarantine" ] || xattr -w com.apple.quarantine "0081;$(printf %x "$(date +%s)");Safari;$(uuidgen)" "$to" \
    || problem "cannot mark $to as a download"
}
# by_hand <name>: puts the files into Downloads, shows the folder, and waits until Installer has shown its last page and is
# closed. Closed before that, it can be opened again. Fails when the last page says that the installation failed.
by_hand() {
  local log=/var/log/install.log last="Displaying 'Install [A-Z][a-z]*' UI" pages what
  pages=$(grep -c "$last" "$log")
  case $1 in
    previous) put previous ;;
    package)
      [ -z "$previous" ] || rm -f "$HOME/Downloads/$(cat in/previous.name)"
      put package
      [ ! -f in/uninstall.name ] || put uninstall
      ;;
  esac
  if [ "$1" != uninstall ]; then
    what="open $(cat "in/$1.name") in Downloads and install it"
    open "$HOME/Downloads"
  elif [ -f in/uninstall.name ]; then what="open $(cat in/uninstall.name) in Downloads"
  else what="open the uninstaller in $(cat in/package.name)"; fi
  echo "in the VM, $what"
  until [ "$(grep -c "$last" "$log")" -gt "$pages" ] && ! pgrep -qx Installer; do sleep 1; done
  printf '%37s' ""
  grep "$last" "$log" | tail -n 1 | grep -q Succeeded
}
# The place that was chosen in Installer: the home folder when it has a new receipt.
find_root() {
  [ -n "$hand" ] && [ -n "$either" ] || return 0
  cp receipts.before receipts.other
  if [ -n "$(receipts_of "$HOME" | LC_ALL=C comm -13 receipts.home -)" ]; then
    root=$HOME other_root=""
    cp receipts.home receipts.before
  else
    other_root=$HOME
    cp receipts.home receipts.other
  fi
}
# Something was installed in the place that was not chosen the first time: an installation of its own, not an upgrade.
other_place() {
  [ -f receipts.other ] && [ -n "$(receipts_of "$other_root" | LC_ALL=C comm -13 receipts.other -)" ]
}

# installed_version <id>: the version of its receipt, or nothing.
installed_version() { pkgutil --volume "${root:-/}" --pkg-info "$1" 2> /dev/null | sed -n 's/^version: //p'; }
save_log() { sudo cp /var/log/install.log "$results/install.log" && sudo chown "$(id -un)" "$results/install.log"; }

# list_installed <name>: writes <name>.ids (the packages of expanded.<name>), <name>.paths (the files and links of those that
# have a receipt of that version) and <name>.jobs (the jobs of launchd among them). For the package to test it also
# compares them with the disk: results/problems.txt, results/installed.txt.
list_installed() {
  local info id version payload location entry from to label
  : > "$1.ids"
  : > "$1.paths"
  : > "$1.jobs"
  while IFS= read -r -d '' info; do
    id=$(attribute "$info" /pkg-info/@identifier)
    version=$(attribute "$info" /pkg-info/@version)
    printf '%s\n' "$id" >> "$1.ids"
    grep -Fxq "$id" receipts.new || continue
    if [ "$(installed_version "$id")" != "$version" ]; then
      [ "$1" != package ] || echo "receipt not updated: $id is $(installed_version "$id"), the package has $version" >> "$results/problems.txt"
      continue
    fi
    [ "$1" != package ] || echo "receipt $id $version" >> "$results/installed.txt"
    payload=$(dirname "$info")/Payload
    [ -d "$payload" ] || continue
    location=$(attribute "$info" /pkg-info/@install-location)
    location=${location%/}
    while IFS= read -r -d '' entry; do
      from=$payload/${entry#./}
      to=$root$location/${entry#./}
      printf '%s\n' "$to" >> "$1.paths"
      case $to in
        */Library/LaunchDaemons/*.plist) printf 'system/%s\n' "$(/usr/libexec/PlistBuddy -c 'Print :Label' "$from" 2> /dev/null)" >> "$1.jobs" ;;
        */Library/LaunchAgents/*.plist)
          label=$(/usr/libexec/PlistBuddy -c 'Print :Label' "$from" 2> /dev/null)
          printf 'gui/%s/%s\nuser/%s/%s\n' "$UID" "$label" "$UID" "$label" >> "$1.jobs"
          ;;
      esac
      [ "$1" = package ] || continue
      if [ -L "$from" ]; then
        if [ ! -L "$to" ]; then echo "missing: $to"
        elif [ "$(readlink "$from")" != "$(readlink "$to")" ]; then echo "another target: $to"; fi
      elif ! sudo test -f "$to"; then echo "missing: $to"
      elif ! sudo cmp -s "$from" "$to"; then echo "other content: $to"; fi >> "$results/problems.txt"
      sudo stat -f '%Sp %Su:%Sg %N' "$to" 2> /dev/null >> "$results/installed.txt"
    done < <(cd "$payload" && find . \( -type f -o -type l \) -print0)
  done < <(find "expanded.$1" -name PackageInfo -print0)
}
# still_there <paths> <receipts> <jobs>: what of these lists exists.
still_there() {
  local entry
  while IFS= read -r entry; do
    if sudo test -e "$entry" || sudo test -L "$entry"; then printf 'file: %s\n' "$entry"; fi
  done < "$1"
  receipts | LC_ALL=C comm -12 "$2" - | sed 's/^/receipt: /'
  while IFS= read -r entry; do
    if sudo launchctl print "$entry" > /dev/null 2>&1; then echo "job of launchd: $entry"; fi
  done < "$3"
}
# only_in <list> <other list>: the lines of the first that the second does not have. Upper and lower case are the same, as
# on the disk of a Mac. (Not NR == FNR: the other list can be empty.)
only_in() { awk 'FILENAME == ARGV[1] { other[tolower($0)]; next } !(tolower($0) in other)' "$2" "$1" | LC_ALL=C sort -u; }

: > "$results/problems.txt"
: > "$results/installed.txt"
: > previous.ids
: > previous.paths
: > previous.jobs

# ---- install
if [ -n "$previous" ]; then
  step "install the previous one"
  start=$SECONDS
  if ! run_installer previous "$results/install-previous.txt"; then
    echo "failed"
    show "$results/install-previous.txt"
    echo "error: the previous version cannot be installed"
    save_log
    exit 2
  fi
  find_root
  receipts | LC_ALL=C comm -13 receipts.before - > receipts.new
  if [ ! -s receipts.new ]; then
    echo "failed"
    echo "error: the previous version was not installed"
    save_log
    exit 2
  fi
  list_installed previous
  echo "ok ($(count previous.paths) files, $((SECONDS - start)) s)"
  step "install over it"
else
  step "install"
fi
start=$SECONDS
if ! run_installer package "$results/install.txt"; then
  echo "failed"
  show "$results/install.txt"
  save_log
  exit 1
fi
[ -n "$previous" ] || find_root
receipts | LC_ALL=C comm -13 receipts.before - > receipts.new
echo "ok ($((SECONDS - start)) s)"

# ---- check: the files of every package that has a receipt now, and that nothing of the previous version alone is there
step "check"
list_installed package
[ -s receipts.new ] || echo "no receipt: nothing was installed" >> "$results/problems.txt"
if other_place; then
  echo "installed ${other_root:+in the home folder}${root:+for the computer}, the previous version is not there: choose the same place in Installer" >> "$results/problems.txt"
fi
if [ -n "$previous" ]; then
  # package.paths has the files of the features that are installed.
  only_in previous.paths package.paths > old.paths
  only_in previous.ids package.ids > old.ids
  only_in previous.jobs package.jobs > old.jobs
  still_there old.paths old.ids old.jobs | sed 's/^/of the previous version, /' >> "$results/problems.txt"
fi
if [ -s "$results/problems.txt" ]; then
  failed=yes
  echo "failed ($(count "$results/problems.txt") problems, $(count package.paths) files)"
  show "$results/problems.txt"
else
  echo "ok ($(count package.paths) files, $(count receipts.new) receipts)"
fi

# ---- uninstall
step "uninstall"
if [ ! -f in/uninstall.pkg ]; then
  echo "skipped (no uninstaller)"
else
  start=$SECONDS
  if ! run_installer uninstall "$results/uninstall.txt"; then
    failed=yes
    echo "failed"
    show "$results/uninstall.txt"
  else
    LC_ALL=C sort -u package.paths previous.paths > all.paths
    LC_ALL=C sort -u package.jobs previous.jobs > all.jobs
    still_there all.paths receipts.new all.jobs > "$results/remaining.txt"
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
save_log
find "$results" -type f -size 0 -delete
[ -z "$failed" ] || exit 1
