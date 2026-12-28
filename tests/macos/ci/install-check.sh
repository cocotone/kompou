#!/bin/sh
# Installs the .pkg files of build-pkgs.sh with Apple's installer, on macOS (the macOS job of
# .github/workflows/macos-pkg.yml), and checks where the files went, their modes and owners, the choices and the scripts,
# the features an upgrade selects and removes, those that are cleared, the jobs of launchd it stops, also with the
# product in the home folder and for the computer, symbolic links, an upgrade and the older package over the newer
# one, refused and allowed, then the texts of a package in several languages; then removes what it installed. Uses sudo for
# the packages of the whole computer, and changes the languages of the user for a moment.
#
#   tests/macos/ci/install-check.sh <folder of build-pkgs.sh>
set -eu
pkgs=$1
tests=$(cd "$(dirname "$0")/../.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

fail() {
  echo "error: $*" >&2
  exit 1
}

# "<permissions> <owner>:<group>" of a path, as ls -l writes them.
expect_mode() {
  [ -e "$1" ] || fail "$1 was not installed"
  actual=$(stat -f '%Sp %Su:%Sg' "$1")
  [ "$actual" = "$2" ] || fail "$1: $actual, expected $2"
  echo "ok: $1 $actual"
}

expect_same() {
  cmp "$1" "$2" || fail "$1 is not $2"
}

expect_absent() {
  [ ! -e "$1" ] || fail "$1 was installed"
  echo "ok: no $1"
}

forget() {
  for id in "$@"; do
    sudo pkgutil --forget "$id" > /dev/null 2>&1 || true
  done
}

# <name of the product without "Kompou "> <command>...: an installation that stops, since a newer release is there.
expect_refused() {
  newer="A newer version of Kompou $1 is already installed."
  shift
  if out=$("$@" 2>&1); then fail "the older package was installed: $out"; fi
  echo "$out"
  echo "$out" | grep -qF "$newer" || fail "installer does not say: $newer"
}

# <.plist> <choice>=<0 | 1>...: the choices to select and to clear, for installer -applyChoiceChangesXML.
write_choices() {
  plist=$1
  shift
  {
    echo '<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><array>'
    for choice in "$@"; do
      echo "<dict><key>choiceIdentifier</key><string>${choice%=*}</string><key>choiceAttribute</key><string>selected</string>"
      echo "<key>attributeSetting</key><integer>${choice##*=}</integer></dict>"
    done
    echo '</array></plist>'
  } > "$plist"
}

echo "== unsigned"
for p in keys plugin plugin-1.1 per-user upgrade-1.0 upgrade-1.0-downgrades upgrade-1.1 features-1.0 features-1.1 previous-1.0 previous-1.1 jobs-1.0 jobs-1.1 either-1.0 either-1.1 framework-1.0 framework-1.1 identifiers languages; do
  # pkgutil fails on a package without a signature; the text says which it is.
  out=$(pkgutil --check-signature "$pkgs/$p.pkg" 2>&1 || true)
  echo "$out"
  echo "$out" | grep -q "no signature" || fail "$p.pkg: expected no signature"
done

echo "== keys.pkg: the whole computer, scripts before and after the files"
keys="/Library/Application Support/Keys macOS"
note=/private/tmp/kompou-keys-scripts.txt
sudo rm -rf "$keys" "$note"
forget com.example.kompou.keys.preinstall com.example.kompou.keys.main com.example.kompou.keys.postinstall
installer -pkginfo -pkg "$pkgs/keys.pkg"
installer -volinfo -pkg "$pkgs/keys.pkg"
sudo installer -pkg "$pkgs/keys.pkg" -target /
expect_mode "$keys" "drwxr-xr-x root:wheel"
expect_mode "$keys/hello.txt" "-rw-r--r-- root:wheel"
expect_same "$keys/hello.txt" "$tests/fixtures/hello.txt"
[ -e "$note" ] || fail "the scripts left no note in $note"
printf 'preinstall hello.txt absent\npostinstall hello.txt present\n' > "$work/note.txt"
diff -u "$work/note.txt" "$note" || fail "the scripts did not run before and after the files (- expected, + note)"
echo "ok: preinstall ran before the files, postinstall after them"
pkgutil --pkg-info com.example.kompou.keys.main
pkgutil --pkg-info com.example.kompou.keys.main | grep -q "^version: 1.2.3$" || fail "the receipt of keys.main is not version 1.2.3"
pkgutil --files com.example.kompou.keys.main | grep -qx "Library/Application Support/Keys macOS/hello.txt" ||
  fail "the receipt of keys.main does not list hello.txt"
sudo rm -rf "$keys" "$note"
forget com.example.kompou.keys.preinstall com.example.kompou.keys.main com.example.kompou.keys.postinstall

echo "== plugin.pkg: a choice per format, CLAP not selected"
plugins=/Library/Audio/Plug-Ins
remove_plugins() {
  sudo rm -rf "$plugins/VST3/Unit.vst3" "$plugins/Components/Unit.component" "$plugins/CLAP/Unit.clap"
  forget com.example.kompou.unitsynth.vst3 com.example.kompou.unitsynth.au com.example.kompou.unitsynth.clap
}
expect_bundle() { # <bundle> <the bundle in tests/macos/plugin>
  expect_mode "$1" "drwxr-xr-x root:wheel"
  expect_mode "$1/Contents/MacOS" "drwxr-xr-x root:wheel"
  expect_mode "$1/Contents/MacOS/Unit" "-rwxr-xr-x root:wheel"
  expect_mode "$1/Contents/Info.plist" "-rw-r--r-- root:wheel"
  expect_same "$1/Contents/MacOS/Unit" "$tests/macos/plugin/$2/Contents/MacOS/Unit"
  expect_same "$1/Contents/Info.plist" "$tests/macos/plugin/$2/Contents/Info.plist"
}
remove_plugins
installer -showChoicesXML -pkg "$pkgs/plugin.pkg" -target / > "$work/choices.plist"
plutil -p "$work/choices.plist"
sudo installer -pkg "$pkgs/plugin.pkg" -target /
expect_bundle "$plugins/VST3/Unit.vst3" Unit.vst3
expect_mode "$plugins/VST3/Unit.vst3/Contents/Resources/moduleinfo.json" "-rw-r--r-- root:wheel"
expect_bundle "$plugins/Components/Unit.component" Unit.component
expect_absent "$plugins/CLAP/Unit.clap"
remove_plugins

echo "== plugin.pkg: CLAP chosen, VST3 not"
write_choices "$work/changes.plist" com.example.kompou.unitsynth.clap=1 com.example.kompou.unitsynth.vst3=0
sudo installer -pkg "$pkgs/plugin.pkg" -target / -applyChoiceChangesXML "$work/changes.plist"
expect_bundle "$plugins/CLAP/Unit.clap" Unit.clap
expect_bundle "$plugins/Components/Unit.component" Unit.component
expect_absent "$plugins/VST3/Unit.vst3"

# An upgrade without any choice keeps the choices of the release before: CLAP, not selected by default, is upgraded, and
# VST3, selected by default, is not added.
# <version of the Audio Unit> <of CLAP> <of VST3>, "none" when it is not installed
expect_plugins() {
  for expected in "au $1 Components/Unit.component" "clap $2 CLAP/Unit.clap" "vst3 $3 VST3/Unit.vst3"; do
    set -- $expected
    version=$(pkgutil --pkg-info "com.example.kompou.unitsynth.$1" 2> /dev/null | sed -n 's/^version: //p')
    [ "${version:-none}" = "$2" ] || fail "the receipt of $1 is version ${version:-none}, expected $2"
    if [ "$2" = none ]; then expect_absent "$plugins/$3"; else [ -e "$plugins/$3" ] || fail "$plugins/$3 is gone"; fi
    echo "ok: $1 $2"
  done
}
echo "== plugin-1.1.pkg over plugin.pkg with CLAP and without VST3"
expect_plugins 1.0.0 1.0.0 none
sudo installer -pkg "$pkgs/plugin-1.1.pkg" -target /
expect_plugins 1.1.0 1.1.0 none
remove_plugins

echo "== plugin-1.1.pkg over plugin.pkg with the default choices"
sudo installer -pkg "$pkgs/plugin.pkg" -target /
expect_plugins 1.0.0 none 1.0.0
sudo installer -pkg "$pkgs/plugin-1.1.pkg" -target /
expect_plugins 1.1.0 none 1.1.0

echo "== plugin-1.1.pkg again, with VST3 cleared: it is removed"
write_choices "$work/changes.plist" com.example.kompou.unitsynth.vst3=0
sudo installer -pkg "$pkgs/plugin-1.1.pkg" -target / -applyChoiceChangesXML "$work/changes.plist"
expect_plugins 1.1.0 none none
remove_plugins

echo "== per-user.pkg: the home folder, without root"
home_folder="$HOME/Library/Application Support/Kompou Per User"
user=$(id -un)
rm -rf "$home_folder"
installer -pkg "$pkgs/per-user.pkg" -target CurrentUserHomeDirectory
# The user's files, whatever group the installer gives them.
[ -e "$home_folder/hello.txt" ] || fail "$home_folder/hello.txt was not installed"
actual=$(stat -f '%Sp %Su' "$home_folder/hello.txt")
[ "$actual" = "-rw-r--r-- $user" ] || fail "$home_folder/hello.txt: $actual, expected -rw-r--r-- $user"
echo "ok: $home_folder/hello.txt $(stat -f '%Sp %Su:%Sg' "$home_folder/hello.txt")"
expect_same "$home_folder/hello.txt" "$tests/fixtures/hello.txt"
expect_absent "/Library/Application Support/Kompou Per User"
pkgutil --volume "$HOME" --pkg-info com.example.kompou.peruser.main || true
rm -rf "$home_folder"
pkgutil --volume "$HOME" --forget com.example.kompou.peruser.main > /dev/null 2>&1 || true

# A feature with files and a feature below it, for the whole computer and in the home folder.
feature_id=com.example.kompou.features
features="host extras skin new needed"
# <"" | $HOME>: root for the whole computer, the user for the home folder.
in_domain() {
  domain=$1
  shift
  if [ -n "$domain" ]; then "$@"; else sudo "$@"; fi
}
remove_features() { # <"" | $HOME>
  in_domain "$1" rm -rf "$1/Library/Application Support/Kompou Features"
  for f in $features; do
    in_domain "$1" pkgutil --volume "${1:-/}" --forget "$feature_id.$f" > /dev/null 2>&1 || true
  done
}
expect_features() { # <"" | $HOME> <the version of each of $features, or "none">
  root=$1
  shift
  for f in $features; do
    version=$(pkgutil --volume "${root:-/}" --pkg-info "$feature_id.$f" 2> /dev/null | sed -n 's/^version: //p')
    [ "${version:-none}" = "$1" ] || fail "the receipt of $f in ${root:-/} is version ${version:-none}, expected $1"
    # The files are named after the features: Host.txt for host.
    found=$(find "$root/Library/Application Support/Kompou Features" -iname "$f.txt" 2> /dev/null | wc -l)
    if [ "$1" = none ]; then expected=0; else expected=1; fi
    [ "$found" -eq "$expected" ] || fail "$f.txt in ${root:-/}: $((found)) files, expected $expected"
    echo "ok: $f $1"
    shift
  done
}
# <"" | $HOME> <release> [<feature>=<0 | 1>...]
install_features() {
  root=$1
  package="$pkgs/features-$2.pkg"
  shift 2
  if [ -n "$root" ]; then target=CurrentUserHomeDirectory; else target=/; fi
  for choice in "$@"; do
    shift
    set -- "$@" "$feature_id.$choice"
  done
  write_choices "$work/features.plist" "$@"
  in_domain "$root" installer -pkg "$package" -target "$target" -applyChoiceChangesXML "$work/features.plist"
}
# The file that Host and Skin have.
expect_common() { # <"" | $HOME> <yes | no>
  common="$1/Library/Application Support/Kompou Features/hello.txt"
  if [ "$2" = yes ]; then expect_same "$common" "$tests/fixtures/hello.txt"; else expect_absent "$common"; fi
}
for root in "" "$HOME"; do
  remove_features "$root"
  echo "== features-1.0.pkg, ${root:-/}: Host without Extras below it"
  install_features "$root" 1.0
  expect_features "$root" 1.0.0 none 1.0.0 none none
  echo "== features-1.1.pkg over it: not New, which the user did not choose"
  install_features "$root" 1.1
  expect_features "$root" 1.1.0 none 1.1.0 none 1.1.0
  echo "== features-1.0.pkg over it: refused"
  expect_refused Features install_features "$root" 1.0
  expect_features "$root" 1.1.0 none 1.1.0 none 1.1.0
  remove_features "$root"
  echo "== features-1.0.pkg, ${root:-/}: Extras chosen, which takes Host with it, and Skin not"
  install_features "$root" 1.0 host=0 extras=1 skin=0
  expect_features "$root" 1.0.0 1.0.0 none none none
  echo "== features-1.1.pkg over it"
  install_features "$root" 1.1
  expect_features "$root" 1.1.0 1.1.0 none none 1.1.0
  remove_features "$root"

  # A feature that is installed and cleared is removed.
  echo "== features-1.1.pkg over features-1.0.pkg, ${root:-/}: Skin and Extras cleared, New chosen"
  install_features "$root" 1.0 extras=1
  expect_features "$root" 1.0.0 1.0.0 1.0.0 none none
  install_features "$root" 1.1 skin=0 extras=0 new=1
  expect_features "$root" 1.1.0 none none 1.1.0 1.1.0
  expect_common "$root" yes  # Host has it
  echo "== features-1.1.pkg again, ${root:-/}: Host cleared, Skin chosen"
  install_features "$root" 1.1 host=0 skin=1
  expect_features "$root" none none 1.1.0 1.1.0 1.1.0
  expect_common "$root" yes  # Host took it away, and Skin brought it back
  echo "== features-1.1.pkg again, ${root:-/}: every feature cleared that can be"
  install_features "$root" 1.1 skin=0 new=0
  expect_features "$root" none none none none 1.1.0
  expect_common "$root" no
  remove_features "$root"
  echo "== features-1.1.pkg over features-1.0.pkg, ${root:-/}: Host and Extras cleared"
  install_features "$root" 1.0 extras=1
  install_features "$root" 1.1 host=0 extras=0
  expect_features "$root" none none 1.1.0 none 1.1.0
  expect_common "$root" yes
  remove_features "$root"
done

# Features of 1.0 that 1.1 does not have (macos.pkg.previousFeatures): Legacy removed, Presets renamed to Sounds, Formats
# split into FormatA and FormatB.
previous_id=com.example.kompou.previous
previous_note=/private/tmp/kompou-previous-files.txt
remove_previous() { # <"" | $HOME>
  in_domain "$1" rm -rf "$1/Library/Application Support/Kompou Previous"
  for f in main legacy presets formats sounds more formata formatb; do
    in_domain "$1" pkgutil --volume "${1:-/}" --forget "$previous_id.$f" > /dev/null 2>&1 || true
  done
  sudo rm -f "$previous_note"
}
install_previous() { # <"" | $HOME> <release> [<choice to deselect>...]
  root=$1
  release=$2
  shift 2
  if [ -n "$root" ]; then target=CurrentUserHomeDirectory; else target=/; fi
  for choice in "$@"; do
    shift
    set -- "$@" "$previous_id.$choice=0"
  done
  write_choices "$work/previous.plist" "$@"
  sudo rm -f "$previous_note"
  in_domain "$root" installer -pkg "$pkgs/previous-$release.pkg" -target "$target" -applyChoiceChangesXML "$work/previous.plist"
}
# <"" | $HOME> <"<feature> <version>"...> -- <"<file> <release>"...>: the receipts and the files, and no others.
expect_previous() {
  root=$1
  shift
  folder="$root/Library/Application Support/Kompou Previous"
  : > "$work/expected.txt"
  while [ "$1" != -- ]; do
    echo "receipt $1.0" >> "$work/expected.txt"
    shift
  done
  shift
  for f in "$@"; do echo "file $f" >> "$work/expected.txt"; done
  {
    pkgutil --volume "${root:-/}" --pkgs | sed -n "s/^$previous_id\\.//p" | while IFS= read -r f; do
      echo "receipt $f $(pkgutil --volume "${root:-/}" --pkg-info "$previous_id.$f" | sed -n 's/^version: //p')"
    done
    (cd "$folder" && find . ! -name . | sed 's|^\./||') | while IFS= read -r f; do
      if [ -d "$folder/$f" ]; then
        echo "file $f/"
      elif cmp -s "$folder/$f" "$tests/macos/upgrade/1.0/folder/changed.txt"; then
        echo "file $f 1.0"
      elif cmp -s "$folder/$f" "$tests/macos/upgrade/1.1/folder/changed.txt"; then
        echo "file $f 1.1"
      else
        echo "file $f $(cat "$folder/$f")"
      fi
    done
  } > "$work/installed.txt"
  LC_ALL=C sort -o "$work/expected.txt" "$work/expected.txt"
  # In lower case: macOS writes sound.txt of 1.1 into Sound.txt of 1.0, the same file to it, which keeps its name.
  tr '[:upper:]' '[:lower:]' < "$work/installed.txt" | LC_ALL=C sort -o "$work/installed.txt"
  diff -u "$work/expected.txt" "$work/installed.txt" || fail "not what was expected in $folder (- expected, + installed)"
  # postinstall ran after the features of 1.0 were removed.
  (cd "$folder" && find . -type f | LC_ALL=C sort) | diff -u - "$previous_note" || fail "postinstall found other files (- now, + then)"
  echo "ok: the files and receipts in ${root:-/}"
}
for root in "" "$HOME"; do
  remove_previous "$root"
  echo "== previous-1.1.pkg over previous-1.0.pkg, ${root:-/}: every feature"
  install_previous "$root" 1.0
  echo "the user's" | in_domain "$root" tee "$root/Library/Application Support/Kompou Previous/user.txt" > /dev/null
  install_previous "$root" 1.1
  expect_previous "$root" "main 1.1" "sounds 1.1" "formata 1.1" "formatb 1.1" -- \
    "main.txt 1.1" "moved.txt 1.1" "sound.txt 1.1" "a.txt 1.1" "b.txt 1.1" "user.txt the user's"
  remove_previous "$root"

  echo "== previous-1.1.pkg over previous-1.0.pkg, ${root:-/}: without Presets and Formats, so without what they became"
  install_previous "$root" 1.0 presets formats
  install_previous "$root" 1.1
  expect_previous "$root" "main 1.1" -- "main.txt 1.1" "moved.txt 1.1"
  remove_previous "$root"

  echo "== previous-1.1.pkg over previous-1.0.pkg, ${root:-/}: FormatB and Sounds cleared, so nothing of Formats and Presets stays but FormatA"
  install_previous "$root" 1.0 legacy
  install_previous "$root" 1.1 formatb sounds
  expect_previous "$root" "main 1.1" "formata 1.1" -- "main.txt 1.1" "moved.txt 1.1" "a.txt 1.1"
  echo "== and once more: what was cleared is not selected"
  install_previous "$root" 1.1
  expect_previous "$root" "main 1.1" "formata 1.1" -- "main.txt 1.1" "moved.txt 1.1" "a.txt 1.1"
  remove_previous "$root"

  echo "== previous-1.1.pkg, ${root:-/}: a first installation"
  install_previous "$root" 1.1
  expect_previous "$root" "main 1.1" "sounds 1.1" "formata 1.1" "formatb 1.1" -- \
    "main.txt 1.1" "moved.txt 1.1" "sound.txt 1.1" "a.txt 1.1" "b.txt 1.1"
  remove_previous "$root"
done

# Features of 1.0 with jobs of launchd: Legacy removed, Sync renamed to Share with another .plist for the same job, Helper
# renamed to Assistant with the same .plist. The agents are for the user of the screen.
jobs_id=com.example.kompou.jobs
jobs_note=/private/tmp/kompou-jobs.txt
screen=$(stat -f %u /dev/console)
[ "$screen" != 0 ] || echo "nobody is logged in: the agents of jobs.pkg are not checked"
# "<domain>/<label>" of the jobs that are loaded. An agent in the background can be in the domain of any user: launchd
# loads it there too when a process of that user starts.
loaded_jobs() {
  for label in legacy-daemon-job helper-job; do echo "system/$jobs_id.$label"; done > "$work/jobs.txt"
  for uid in $(ps -axo uid= | sort -un); do
    for label in legacy-agent-job sync-job; do echo "gui/$uid/$jobs_id.$label"; done
    echo "user/$uid/$jobs_id.legacy-background-job"
  done >> "$work/jobs.txt"
  while IFS= read -r job; do
    if sudo launchctl print "$job" > /dev/null 2>&1 < /dev/null; then echo "$job"; fi
  done < "$work/jobs.txt"
}
remove_jobs() {
  loaded_jobs | while IFS= read -r job; do sudo launchctl bootout "$job" < /dev/null || true; done
  sudo rm -rf "/Library/Application Support/Kompou Jobs" "$jobs_note"
  sudo find /Library/LaunchDaemons /Library/LaunchAgents -name "$jobs_id.*.plist" -delete
  for f in main legacy sync helper share assistant; do forget "$jobs_id.$f"; done
}
# <release> <label>...: the jobs that are loaded, and no others; those that have a job in both releases run the one of <release>.
expect_jobs() {
  case $1 in 1.0) seconds=100000 ;; *) seconds=110000 ;; esac
  shift
  loaded_jobs > "$work/loaded.txt"
  while IFS= read -r job; do
    sudo launchctl print "$job" < /dev/null | grep -qx "[[:space:]]*$seconds" || fail "$job is not the one of this release"
  done < "$work/loaded.txt"
  for label in "$@"; do echo "$label"; done | LC_ALL=C sort > "$work/expected.txt"
  sed 's/.*\.//' "$work/loaded.txt" | LC_ALL=C sort -u | diff -u "$work/expected.txt" - || fail "not the jobs that were expected (- expected, + loaded)"
  echo "ok: jobs: $*"
}
# The names of the .plist files and the receipts.
expect_job_files() {
  for f in "$@"; do echo "$f"; done | LC_ALL=C sort > "$work/expected.txt"
  {
    find /Library/LaunchDaemons /Library/LaunchAgents -name "$jobs_id.*.plist" | sed "s|.*/$jobs_id\\.||"
    pkgutil --pkgs | sed -n "s/^$jobs_id\\.//p"
  } | LC_ALL=C sort | diff -u "$work/expected.txt" - || fail "not the files and receipts that were expected (- expected, + installed)"
  echo "ok: files and receipts: $*"
}
remove_jobs
echo "== jobs-1.0.pkg: a daemon, agents, and an agent in the background"
sudo installer -pkg "$pkgs/jobs-1.0.pkg" -target /
expect_job_files legacy-daemon.plist legacy-agent.plist legacy-background.plist sync.plist helper.plist main legacy sync helper
if [ "$screen" = 0 ]; then
  expect_jobs 1.0 legacy-daemon-job helper-job
else
  expect_jobs 1.0 legacy-daemon-job legacy-agent-job legacy-background-job sync-job helper-job
fi
echo "== jobs-1.1.pkg over it: the jobs of the features of 1.0 stop, the one whose .plist 1.1 has goes on until postinstall"
sudo installer -pkg "$pkgs/jobs-1.1.pkg" -target /
expect_job_files share.plist helper.plist main share assistant
echo helper-job | diff -u - "$jobs_note" || fail "postinstall found other jobs (- expected, + found)"
if [ "$screen" = 0 ]; then expect_jobs 1.1 helper-job; else expect_jobs 1.1 sync-job helper-job; fi
remove_jobs

# A product in the home folder and for the computer: two installations with an agent of the same label, of which launchd runs
# one. An upgrade to 1.1, which does not have the agent, and the uninstaller stop it only at the destination it came from.
either_id=com.example.kompou.either
either_plist=Library/LaunchAgents/$either_id.agent.plist
either_job=gui/$(id -u)/$either_id.agent-job
# The .plist of the agent that runs, or "none".
either_running() {
  launchctl print "$either_job" > "$work/job.txt" 2> /dev/null || { echo none; return; }
  sed -n 's/^[[:space:]]*path = //p' "$work/job.txt" | head -n 1
}
expect_either_running() {
  running=$(either_running)
  [ "$running" = "$1" ] || fail "the agent that runs is that of $running, expected $1"
  echo "ok: the agent that runs: $1"
}
# <"" | $HOME> <file>
install_either() {
  if [ -n "$1" ]; then target=CurrentUserHomeDirectory; else target=/; fi
  in_domain "$1" installer -pkg "$pkgs/$2" -target "$target"
}
# <"" | $HOME> <1.0 | 1.1 | none>: the receipts and the files, and no others.
expect_either() {
  case $2 in 1.0) expected="agent hello legacy=1.0.0 main=1.0.0" ;; 1.1) expected="hello main=1.1.0" ;; *) expected= ;; esac
  installed=$(
    if [ -e "$1/$either_plist" ]; then echo agent; fi
    if [ -e "$1/Library/Application Support/Kompou Either/hello.txt" ]; then echo hello; fi
    for f in legacy main; do
      pkgutil --volume "${1:-/}" --pkg-info "$either_id.$f" 2> /dev/null | sed -n "s/^version: /$f=/p"
    done
  )
  installed=$(echo "$installed" | tr '\n' ' ' | sed 's/ *$//')
  [ "$installed" = "$expected" ] || fail "${1:-/} has '$installed', expected '$expected'"
  echo "ok: ${1:-/}: ${expected:-nothing}"
}
remove_either() {
  launchctl bootout "$either_job" 2> /dev/null || true
  for root in "" "$HOME"; do
    in_domain "$root" rm -rf "$root/Library/Application Support/Kompou Either" "$root/$either_plist"
    for f in main legacy; do
      in_domain "$root" pkgutil --volume "${root:-/}" --forget "$either_id.$f" > /dev/null 2>&1 || true
    done
  done
}
if [ "$screen" != "$(id -u)" ]; then
  echo "this user is not logged in at the screen: either.pkg is not checked"
else
  for with in "either-1.1.pkg" "Uninstall either-1.0.pkg"; do
    case $with in Uninstall*) after=none ;; *) after=1.1 ;; esac
    for started in "" "$HOME"; do
      if [ -n "$started" ]; then other=; else other=$HOME; fi
      echo "== $with over either-1.0.pkg in ${other:-/}, then in ${started:-/}, whose agent runs"
      remove_either
      install_either "" either-1.0.pkg
      install_either "$HOME" either-1.0.pkg
      expect_either "" 1.0
      expect_either "$HOME" 1.0
      launchctl bootstrap "gui/$screen" "$started/$either_plist"
      expect_either_running "$started/$either_plist"
      install_either "$other" "$with"
      expect_either "$other" "$after"
      expect_either "$started" 1.0
      expect_either_running "$started/$either_plist"
      install_either "$started" "$with"
      expect_either "$other" "$after"
      expect_either "$started" "$after"
      expect_either_running none
    done
  done
  remove_either
fi

echo "== upgrade-1.1.pkg over upgrade-1.0.pkg"
upgrade="/Library/Application Support/Kompou Upgrade"
upgrade_bundle=$plugins/VST3/Upgrade.vst3
upgrade_id=com.example.kompou.upgrade.main
remove_upgrade() {
  sudo rm -rf "$upgrade" "$upgrade_bundle"
  forget "$upgrade_id"
}
receipt_version() {
  pkgutil --pkg-info "$upgrade_id" | sed -n 's/^version: //p'
}
# <1.0 | 1.1>: the files of this release, none that only the other one has, and a receipt that says the same. A file
# left over in a bundle would break the signature of the bundle.
expect_release() {
  case $1 in
    1.0) only=removed other=added ;;
    1.1) only=added other=removed ;;
    *) fail "expect_release $1" ;;
  esac
  files="$tests/macos/upgrade/$1"
  expect_same "$upgrade/changed.txt" "$files/folder/changed.txt"
  expect_same "$upgrade/$only.txt" "$files/folder/$only.txt"
  expect_same "$upgrade_bundle/Contents/Info.plist" "$files/Upgrade.vst3/Contents/Info.plist"
  expect_same "$upgrade_bundle/Contents/Resources/$only.json" "$files/Upgrade.vst3/Contents/Resources/$only.json"
  for left in "$upgrade/$other.txt" "$upgrade_bundle/Contents/Resources/$other.json"; do
    [ ! -e "$left" ] || fail "$left is left over: it is not in release $1"
  done
  version=$(receipt_version)
  [ "$version" = "$1.0" ] || fail "the receipt of $upgrade_id is version $version, expected $1.0"
  pkgutil --files "$upgrade_id" > "$work/receipt.txt"
  grep -qx "Library/Application Support/Kompou Upgrade/$only.txt" "$work/receipt.txt" || fail "the receipt does not list $only.txt"
  if grep -q "/$other\." "$work/receipt.txt"; then fail "the receipt lists a file that is not in release $1"; fi
  echo "ok: release $1, with nothing of the other one"
}
# A file of the user's in the folder of the product, which no package has.
expect_user_file() {
  [ "$(cat "$upgrade/user.txt" 2> /dev/null)" = "the user's" ] || fail "$upgrade/user.txt, which no package has, is gone or changed"
  echo "ok: the user's file is kept"
}
remove_upgrade
sudo installer -pkg "$pkgs/upgrade-1.0.pkg" -target /
expect_release 1.0
echo "the user's" | sudo tee "$upgrade/user.txt" > /dev/null
sudo installer -pkg "$pkgs/upgrade-1.1.pkg" -target /
expect_release 1.1
expect_user_file

echo "== upgrade-1.0.pkg over upgrade-1.1.pkg: refused"
expect_refused Upgrade sudo installer -pkg "$pkgs/upgrade-1.0.pkg" -target /
expect_release 1.1
echo "== upgrade-1.0-downgrades.pkg over upgrade-1.1.pkg"
sudo installer -pkg "$pkgs/upgrade-1.0-downgrades.pkg" -target /
expect_release 1.0
expect_user_file
remove_upgrade

# A framework with version A in 1.0 and B in 1.1, a folder that is a link in 1.1, and a link that is a file in 1.1
# (framework-bundle.sh). The bundle is compared with one made here: the same files, folders and links, and no others.
bundle=$plugins/VST3/Framework.vst3
framework_id=com.example.kompou.framework.main
remove_framework() {
  sudo rm -rf "$bundle"
  forget "$framework_id"
}
# The files and folders of a folder, with what its links point to and the checksums of its files.
tree() {
  (
    cd "$1"
    find . | LC_ALL=C sort | while IFS= read -r f; do
      if [ -L "$f" ]; then echo "$f -> $(readlink "$f")"; elif [ -d "$f" ]; then echo "$f/"; else echo "$f $(cksum < "$f")"; fi
    done
  )
}
expect_framework() {
  sh "$tests/macos/ci/framework-bundle.sh" "$1" "$work/$1"
  tree "$work/$1/Framework.vst3" > "$work/expected.txt"
  tree "$bundle" > "$work/installed.txt"
  [ "$(grep -c -- ' -> ' "$work/expected.txt")" -eq 4 ] || fail "framework-bundle.sh made no links"
  diff -u "$work/expected.txt" "$work/installed.txt" || fail "$bundle is not the one of release $1 (- expected, + installed)"
  expect_mode "$bundle/Contents/Frameworks/Fx.framework/Versions/Current" "lrwxr-xr-x root:wheel"
  expect_same "$bundle/Contents/Frameworks/Fx.framework/Fx" "$bundle/Contents/MacOS/Unit"
  version=$(pkgutil --pkg-info "$framework_id" | sed -n 's/^version: //p')
  [ "$version" = "$1.0" ] || fail "the receipt of $framework_id is version $version, expected $1.0"
  echo "ok: the bundle of $1, with its links"
}
remove_framework
echo "== framework-1.0.pkg: a framework with symbolic links"
sudo installer -pkg "$pkgs/framework-1.0.pkg" -target /
expect_framework 1.0
echo "== framework-1.1.pkg over it"
sudo installer -pkg "$pkgs/framework-1.1.pkg" -target /
expect_framework 1.1
echo "== framework-1.0.pkg over framework-1.1.pkg"
sudo installer -pkg "$pkgs/framework-1.0.pkg" -target /
expect_framework 1.0
remove_framework

# examples/localized-pkg: the same files in every language, and the texts in the one that the user prefers.
echo "== languages.pkg: the files of all languages"
example=$tests/../examples/localized-pkg
languages="/Library/Application Support/Kompou Languages Example"
languages_id=com.example.kompou.languages
remove_languages() {
  sudo rm -rf "$languages"
  forget "$languages_id.main" "$languages_id.samples"
}
remove_languages
sudo installer -pkg "$pkgs/languages.pkg" -target /
expect_mode "$languages/languages.txt" "-rw-r--r-- root:wheel"
(cd "$example/payload" && find . -type f | LC_ALL=C sort) > "$work/expected.txt"
(cd "$languages" && find . -type f | LC_ALL=C sort) | diff -u "$work/expected.txt" - || fail "not the files of the example (- expected, + installed)"
while IFS= read -r f; do expect_same "$languages/$f" "$example/payload/$f"; done < "$work/expected.txt"
for f in main samples; do
  pkgutil --pkg-info "$languages_id.$f" | grep -q "^version: 1.0.0$" || fail "the receipt of $f is not version 1.0.0"
done
echo "ok: the files and receipts of languages.pkg"
remove_languages

# installer takes the language from the settings of the user who runs it: with sudo, those of root. Here it runs without sudo.
if user_languages=$(defaults read -g AppleLanguages 2> /dev/null); then :; else user_languages=; fi
restore_languages() {
  if [ -n "$user_languages" ]; then
    defaults write -g AppleLanguages "$user_languages"
  else
    defaults delete -g AppleLanguages || echo "the user had no languages set, and has some now: $(defaults read -g AppleLanguages)"
  fi
}
trap 'restore_languages; rm -rf "$work"' EXIT
# <culture> <id>: a text of the example.
text() { plutil -extract "strings.$2" raw "$example/strings/$1.json"; }
# <culture of the texts> <what the uninstaller adds to the title> <language of the user>...
expect_language() {
  culture=$1
  removal=$2
  shift 2
  defaults write -g AppleLanguages -array "$@"
  title=$(text "$culture" ProductName)
  # The title, and the names of the features.
  { echo "$title"; text "$culture" MainFeature; text "$culture" SamplesFeature; } > "$work/expected.txt"
  installer -pkginfo -pkg "$pkgs/languages.pkg" | diff -u "$work/expected.txt" - || fail "languages.pkg for $*: not the texts of $culture (- expected, + shown)"
  shown=$(installer -pkginfo -pkg "$pkgs/Uninstall languages.pkg" | head -n 1)
  [ "$shown" = "$title ($removal)" ] || fail "Uninstall languages.pkg for $*: $shown, expected $title ($removal)"
  # Refused before installer asks for root.
  newer=$(text "$culture" Newer | sed "s/\[ProductName\]/$title/")
  if out=$(installer -pkg "$pkgs/languages.pkg" -target / 2>&1); then fail "languages.pkg was installed over 2.0.0: $out"; fi
  echo "$out" | grep -qF "$newer" || fail "languages.pkg for $*: $out, expected $newer"
  echo "ok: $*: $title; $shown; $newer"
}
echo "== languages.pkg over a newer release, for users of several languages"
mkdir -p "$work/newer$languages"
echo newer > "$work/newer$languages/languages.txt"
pkgbuild --quiet --root "$work/newer" --identifier "$languages_id.main" --version 2.0.0 "$work/newer.pkg"
sudo installer -pkg "$work/newer.pkg" -target / > /dev/null
expect_language en-US Uninstall en-US
expect_language ja-JP アンインストール ja-JP
expect_language de-DE Uninstall de-DE
expect_language de-DE Uninstall de-AT en-US   # another region
expect_language de-DE Uninstall fr-FR de-DE   # the second choice of the user
expect_language en-US Uninstall fr-FR         # none that the package has
[ "$(cat "$languages/languages.txt")" = newer ] || fail "languages.pkg was installed over 2.0.0"
remove_languages
restore_languages
trap 'rm -rf "$work"' EXIT

sh "$tests/macos/ci/identifiers-check.sh" "$pkgs"

echo "the packages in $pkgs install as expected"
