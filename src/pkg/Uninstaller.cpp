#include "pkg/Uninstaller.h"

#include "ir/Localization.h"
#include "pkg/Folders.h"

#include <algorithm>
#include <set>

namespace kompou::pkg {

namespace {

/// Folders of macOS besides the MacFolder ids that a product may put files into (a directory below MacLibraryFolder).
const char* const kSystemFolders[] = {
    "/Library/Audio/Apple Loops",
    "/Library/Audio/Impulse Responses",
    "/Library/Audio/MIDI Drivers",
    "/Library/Audio/Plug-Ins/Digidesign",
    "/Library/Audio/Plug-Ins/HAL",
    "/Library/Audio/Plug-Ins/MAS",
    "/Library/Audio/Sounds",
    "/Library/Caches",
    "/Library/ColorPickers",
    "/Library/ColorSync/Profiles",
    "/Library/Components",
    "/Library/Contextual Menu Items",
    "/Library/CoreMediaIO/Plug-Ins/DAL",
    "/Library/Desktop Pictures",
    "/Library/Documentation",
    "/Library/Extensions",
    "/Library/Filesystems",
    "/Library/Image Capture",
    "/Library/Input Methods",
    "/Library/Internet Plug-Ins",
    "/Library/Keyboard Layouts",
    "/Library/Logs",
    "/Library/PreferencePanes",
    "/Library/Printers",
    "/Library/PrivilegedHelperTools",
    "/Library/QuickLook",
    "/Library/QuickTime",
    "/Library/Screen Savers",
    "/Library/Scripts",
    "/Library/ScriptingAdditions",
    "/Library/Security/SecurityAgentPlugins",
    "/Library/Services",
    "/Library/Spotlight",
    "/Library/StartupItems",
    "/Library/SystemExtensions",
    "/Library/User Pictures",
    "/Library/WebServer",
    "/Users/Shared",
    "/usr/local/etc",
    "/usr/local/include",
    "/usr/local/lib",
    "/usr/local/sbin",
    "/usr/local/share/man/man1",
    "/private/etc",
    "/private/var",
    "/opt",
};

/// `lines` as one single-quoted word of the shell, a line each.
std::string shellLines(const std::vector<std::string>& lines) {
    std::string out = "'";
    for (size_t i = 0; i < lines.size(); ++i) {
        if (i) out += '\n';
        for (char c : lines[i]) {
            if (c == '\'') out += "'\\''";
            else out += c;
        }
    }
    return out + "'";
}

// After the header, which sets `name`, `failed`, `ids`, `shared`, `kept`, `hook` and `either`.
const char* const kScript = R"SH(
target=${2%/}
volume=${2:-/}
here=$(cd "$(dirname "$0")" && pwd)

log() { echo "$name: $*"; }
fail() {
  log "error: $*"
  exit "$failed"
}

work=$(mktemp -d) || fail "no temporary folder"
trap 'rm -rf "$work"' EXIT
cd "$target/" || fail "no folder $target/"

# The paths in the receipt of the package $1, relative to the target, into $work/receipt. A receipt lists them relative to
# the location of its package: / for the packages of Kompou, any folder for those of other tools. It does not list that
# folder, so it and the folders above it are added. pkgutil --files ends with 0 also when it cannot read the receipt, with
# no paths and a message on stderr: any message there is an error.
# Not with --only-files or --only-dirs: pkgutil then leaves out names with characters that can be decomposed (é, プ).
read_receipt() {
  pkgutil --volume "$volume" --pkg-info "$1" > "$work/info" || return 1
  pkgutil --volume "$volume" --files "$1" > "$work/list" 2> "$work/messages" || return 1
  if [ -s "$work/messages" ]; then
    cat "$work/messages" >&2
    return 1
  fi
  location=$(sed -n 's/^location: //p' "$work/info")
  location=${location#/}
  location=${location%/}
  LOCATION=$location awk '
    BEGIN { location = ENVIRON["LOCATION"]; prefix = location == "" ? "" : location "/" }
    NR == 1 { for (f = location; f != ""; ) { print f; if (!sub("/[^/]*$", "", f)) f = "" } }
    { print prefix $0 }' "$work/list" > "$work/receipt"
}

# What this release installed. Its receipts do not say it yet: the installer writes them after the scripts. By the inodes of
# the files and not by their names, since a path of the earlier release can lead to a file of this one: macOS takes names
# as equal that differ in case or in how é is written, and a folder can be a symbolic link now.
# "<inode> ./<path>" of the paths in the file $1 that exist.
inodes() {
  [ -s "$1" ] || return 0
  sed 's|^|./|' "$1" | tr '\n' '\0' | xargs -0 ls -di 2> /dev/null
}
# Takes the paths that this release has out of the file $1, and those that do not exist.
drop_kept() {
  [ -n "$kept" ] || return 0
  inodes "$1" | KEPT=$work/kept.inodes awk '
    BEGIN { while ((getline line < ENVIRON["KEPT"]) > 0) { split(line, field, " "); kept[field[1]] = 1 } }
    !($1 in kept) { sub(/^ *[0-9]+ \.\//, ""); print }' | sort > "$1.left"
  mv "$1.left" "$1"
}
printf '%s\n' "$kept" > "$work/kept"
inodes "$work/kept" > "$work/kept.inodes"

# The packages that are installed, and the paths in their receipts. Without a receipt there is nothing to remove.
printf '%s\n' "$ids" > "$work/ids"
printf '%s\n' "$shared" > "$work/shared"
: > "$work/installed"
: > "$work/paths"
while IFS= read -r id; do
  pkgutil --volume "$volume" --pkg-info "$id" > /dev/null 2>&1 || continue
  echo "$id" >> "$work/installed"
  read_receipt "$id" || fail "cannot read the receipt of $id"
  cat "$work/receipt" >> "$work/paths"
done < "$work/ids"
if [ ! -s "$work/installed" ]; then
  if [ -n "$either" ]; then
    # The other destination: the user may have chosen the wrong one.
    if [ -n "$target" ]; then other=/; else other=${HOME:-/}; fi
    while IFS= read -r id; do
      if pkgutil --volume "$other" --pkg-info "$id" > /dev/null 2>&1; then fail "not installed in $volume, but in $other: choose that destination"; fi
    done < "$work/ids"
  fi
  log "not installed: nothing to remove"
  exit 0
fi

# The paths of all other packages. Without one of their receipts, a file that the two share would be deleted: stop before
# anything is.
pkgutil --volume "$volume" --pkgs > "$work/packages" || fail "cannot list the receipts"
grep -v '^com\.apple\.' "$work/packages" | grep -vxFf "$work/ids" > "$work/others"
: > "$work/others-paths"
while IFS= read -r id; do
  read_receipt "$id" || fail "cannot read the receipt of another package, $id, which may have some of the files; nothing was removed"
  cat "$work/receipt" >> "$work/others-paths"
done < "$work/others"
sort -u "$work/others-paths" > "$work/others.sorted"

# The files: paths with nothing below them that are no folder on the disk. A folder that is a symbolic link now (moved
# to another disk) has files below it in the receipt, so the link stays.
sort -u "$work/paths" | grep -vxFf "$work/shared" > "$work/own"
awk '{ path[NR] = $0; if (sub("/[^/]*$", "")) parent[$0] = 1 }
     END { for (i = 1; i <= NR; i++) if (!(path[i] in parent)) print path[i] }' "$work/own" |
  while IFS= read -r f; do
    if [ -L "$f" ] || { [ -e "$f" ] && [ ! -d "$f" ]; }; then printf '%s\n' "$f"; fi
  done > "$work/files"
drop_kept "$work/files"
comm -23 "$work/files" "$work/others.sorted" > "$work/remove"
comm -12 "$work/files" "$work/others.sorted" | while IFS= read -r f; do
  log "kept, another package has it: $target/$f"
done

# Stops the job $2 of the launchd domain $1, whose .plist is $3, and waits until it is gone. The product can be installed in
# the home folder and for the computer, with the same label in both: a job that launchd read from another .plist, one that
# is still there, is not of this destination and goes on. The output of launchctl print is not a documented format: without
# a path in it, the job is stopped.
stop_job() {
  launchctl print "$1/$2" > "$work/job" 2> /dev/null || return 0
  loaded=$(sed -n 's/^[[:space:]]*path = //p' "$work/job" | head -n 1)
  if [ -e "$loaded" ] && ! [ "$loaded" -ef "$3" ]; then
    log "not stopped, $1/$2 is the job of $loaded"
    return 0
  fi
  log "stopping $1/$2"
  launchctl bootout "$1/$2" > /dev/null 2>&1
  tries=0
  while launchctl print "$1/$2" > /dev/null 2>&1; do
    tries=$((tries + 1))
    [ "$tries" -le 60 ] || fail "$1/$2 does not stop"
    sleep 0.5
  done
}
grep -E '^Library/Launch(Daemons|Agents)/[^/]*\.plist$' "$work/remove" > "$work/jobs"
while IFS= read -r f; do
  label=$(/usr/libexec/PlistBuddy -c 'Print :Label' "$target/$f" 2> /dev/null) || continue
  case $f in
    Library/LaunchDaemons/*) stop_job system "$label" "$target/$f" ;;
    *)
      # An agent runs in the session of each user who is logged in (gui). One with the LimitLoadToSessionType Background
      # runs in the domain of each user with a process (user), those of macOS too.
      if [ -n "$target" ]; then uids=$(id -u); else uids=$(ps -axo uid= | sort -un); fi
      for uid in $uids; do
        stop_job "gui/$uid" "$label" "$target/$f"
        stop_job "user/$uid" "$label" "$target/$f"
      done
      ;;
  esac
done < "$work/jobs"

if [ -n "$hook" ]; then
  "$here/uninstall" "$@" || fail "the uninstall script of the product failed (exit code $?)"
fi

)SH" R"SH(
# Root deletes by path only below folders that no user can swap for a symbolic link: below /Users/Shared, or a folder that
# belongs to a user (/usr/local/bin with Homebrew), one could lead rm to a file of the user's choice. There it goes down
# folder by folder, and deletes from inside. A folder is safe when it belongs to root, only root and administrators (the
# groups wheel and admin) can change it, and so are those above it, of which one may be like /tmp (sticky).

# "<state> <path>" of the folders above the paths in the file $1, and of the paths themselves with $2: 2 safe, 1 like /tmp.
# The others are left out.
folder_states() {
  if ls -lde . > /dev/null 2>&1; then acls=e; else acls=; fi
  awk -v self="$2" '
    BEGIN { print "." }
    { if (self != "" && !($0 in seen)) { seen[$0] = 1; print "./" $0 }
      while (sub("/[^/]*$", "") && !($0 in seen)) { seen[$0] = 1; print "./" $0 } }' "$1" |
    tr '\n' '\0' | xargs -0 ls -ldn$acls 2> /dev/null | awk '
      # The entries of an access control list follow their folder.
      /^ *[0-9]+: / { if (/ allow /) own[path] = 0; next }
      { at = index($0, " ./"); path = at ? substr($0, at + 3) : "" }
      !/^d/ || $3 != 0 { next }
      substr($0, 9, 1) == "w" { if (substr($0, 10, 1) ~ /[tT]/) own[path] = 1; next }
      substr($0, 6, 1) == "w" && $4 != 0 && $4 != 80 { next }
      { own[path] = 2 }
      function state(path,  above) {
        if (path in known) return known[path]
        if (path == "") return known[path] = path in own ? own[path] : 0
        above = path
        if (!sub("/[^/]*$", "", above)) above = ""
        return known[path] = state(above) && path in own ? own[path] : 0
      }
      END { for (path in own) if (state(path)) print state(path), path }'
}
# Splits the paths in the file $1: those that can be deleted by path into $1.direct, the others into $1.guarded, each with
# four lines: the state of the last safe folder above it, that folder, the folders from there on, and the path. With $2 the
# paths are folders, which are opened too.
split_guarded() {
  : > "$1.direct"
  : > "$1.guarded"
  if [ "$(id -u)" != 0 ]; then
    cp "$1" "$1.direct"
    return
  fi
  folder_states "$1" "$2" > "$work/states" || return 1
  STATES=$work/states DIRECT=$1.direct GUARDED=$1.guarded awk -v folders="$2" '
    BEGIN {
      while ((getline line < ENVIRON["STATES"]) > 0) state[substr(line, 3)] = substr(line, 1, 1)
      direct = ENVIRON["DIRECT"]; guarded = ENVIRON["GUARDED"]
    }
    { above = $0
      if (!sub("/[^/]*$", "", above)) above = ""
      if (folders == "" ? state[above] > 0 : state[above] == 2 || state[$0] == 2) { print > direct; next }
      base = above
      while (base != "" && !(state[base] > 0)) if (!sub("/[^/]*$", "", base)) base = ""
      print state[base] + 0 > guarded
      print base > guarded
      print substr(above, base == "" ? 1 : length(base) + 2) > guarded
      print > guarded }' "$1"
}
if stat -c %i . > /dev/null 2>&1; then
  folder_id() { stat -c %d:%i "$1"; }
else
  folder_id() { stat -f %d:%i "$1"; }
fi
# Goes into the folder $1 of this one, which a user may swap at any moment: .. of a link's target is another folder.
enter() {
  [ ! -L "./$1" ] || return 1
  from=$(folder_id .) && [ -n "$from" ] && cd -P "./$1" 2> /dev/null && [ "$(folder_id ..)" = "$from" ]
}
# Goes into the folder $3 (or none) of the folder $2, whose state is $1. In a safe folder only an administrator can have
# made a link: a folder that was moved to another disk.
go_to() {
  cd "$target/" && cd -P "./$2" || return 1
  rest=$3
  if [ "$1" = 2 ] && [ -n "$rest" ]; then
    cd -P "./${rest%%/*}" 2> /dev/null || return 1
    case $rest in */*) rest=${rest#*/} ;; *) rest= ;; esac
  fi
  while [ -n "$rest" ]; do
    enter "${rest%%/*}" || return 1
    case $rest in */*) rest=${rest#*/} ;; *) rest= ;; esac
  done
}
# Runs $2 with the name of each path in the file $1.guarded, in the folder that it is in. Prints the paths whose folder
# cannot be reached safely.
each_guarded() (
  last=
  reached=
  while IFS= read -r state && IFS= read -r base && IFS= read -r rest && IFS= read -r f; do
    if [ "$state/$base//$rest" != "$last" ]; then
      last="$state/$base//$rest"
      if go_to "$state" "$base" "$rest"; then reached=yes; else reached=; fi
    fi
    if [ -n "$reached" ]; then "$2" "${f##*/}"; else printf '%s\n' "$f"; fi
  done < "$1.guarded"
)

delete_file() { rm -f "./$1"; }
split_guarded "$work/remove" "" || fail "cannot look at the folders of the files"
sed 's|^|./|' "$work/remove.direct" | tr '\n' '\0' | xargs -0 rm -f
each_guarded "$work/remove" delete_file | sort > "$work/unsafe"
while IFS= read -r f; do
  log "kept, a user can change where its folder leads (a symbolic link?): $target/$f"
done < "$work/unsafe"
comm -23 "$work/remove" "$work/unsafe" > "$work/deleted"
: > "$work/left"
while IFS= read -r f; do
  if [ -L "$f" ] || { [ -e "$f" ] && [ ! -d "$f" ]; }; then printf '%s\n' "$f" >> "$work/left"; fi
done < "$work/deleted"
if [ -s "$work/left" ]; then
  while IFS= read -r f; do log "cannot delete $target/$f"; done < "$work/left"
  fail "some files could not be deleted; the receipts are kept, so that the uninstaller can run again"
fi

# The folders, from the bottom up: the empty ones that are not folders of macOS and that no other package has.
comm -23 "$work/own" "$work/others.sorted" > "$work/empty"
drop_kept "$work/empty"
sort -r "$work/empty" > "$work/folders"
split_guarded "$work/folders" yes || fail "cannot look at the folders"
delete_folder() {
  if [ ! -d "./$1" ] || [ -L "./$1" ]; then return; fi
  (enter "$1" && [ "$(ls -A)" = .DS_Store ] && rm -f ./.DS_Store)
  rmdir "./$1" 2> /dev/null || log "kept, not empty: $target/$f" >&3
}
# First the guarded ones: they are below the others.
each_guarded "$work/folders" delete_folder 3>&1 > /dev/null
while IFS= read -r f; do
  if [ ! -d "$f" ] || [ -L "$f" ]; then continue; fi
  if [ "$(ls -A "$f")" = .DS_Store ]; then rm -f "$f/.DS_Store"; fi
  rmdir "$f" 2> /dev/null || log "kept, not empty: $target/$f"
done < "$work/folders.direct"

while IFS= read -r id; do
  pkgutil --volume "$volume" --forget "$id" > /dev/null || fail "cannot forget the receipt of $id"
  log "removed $id"
done < "$work/installed"
exit 0
)SH";

/// `failed`: the exit code when a step fails. `kept`: paths, relative to the target, that stay. `either`: the packages can be
/// for the computer or in the home folder, and it is an error when they are only where the script does not run.
std::string script(const char* what, const char* name, int failed, const std::vector<std::string>& identifiers,
                   const std::vector<std::string>& shared, const std::vector<std::string>& kept, bool hook, bool either = false) {
    std::string s = std::string("#!/bin/sh\n") + what +
                    "# $2 is the folder that the packages were installed into: / or the home folder of the user.\n"
                    "export LC_ALL=C PATH=/usr/bin:/bin:/usr/sbin:/sbin\n"
                    "name=" + name + "\n"
                    "failed=" + std::to_string(failed) + "\n"
                    "ids=" + shellLines(identifiers) + "\n"
                    "# Folders of macOS, which stay.\n"
                    "shared=" + shellLines(shared) + "\n"
                    "# What this release has installed already, which stays.\n"
                    "kept=" + shellLines(kept) + "\n"
                    "hook=" + (hook ? "yes" : "") + "\n"
                    "either=" + (either ? "yes" : "") + "\n" + kScript;
    s.erase(std::remove(s.begin(), s.end(), '\r'), s.end());
    return s;
}

std::string escapeHtml(const std::string& s) {
    std::string out;
    for (char c : s) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        default: out += c;
        }
    }
    return out;
}

std::string page(const std::string& language, const std::string& text) {
    return "<!DOCTYPE html>\n<html lang=\"" + language +
           "\">\n<head>\n<meta charset=\"utf-8\">\n<style>body { font: 13px -apple-system, sans-serif; } "
           "@media (prefers-color-scheme: dark) { body { color: #fff; } }</style>\n</head>\n<body>\n<p>" +
           text + "</p>\n</body>\n</html>\n";
}

/// What the uninstaller says: in Japanese for a Japanese culture, else in English.
struct UninstallerTexts {
    std::string title, welcome, conclusion;  // the pages are HTML
    std::string inHome, inBoth;              // for a product that can be in either domain
};

UninstallerTexts uninstallerTexts(const std::string& culture, const std::string& product) {
    const std::string name = escapeHtml(product);
    // Installer shows the title as "Install <title>" and "Welcome to the <title> Installer".
    if (ir::builtinTextLanguage(culture) == "ja")
        return {product + " (アンインストール)",
                page("ja", name + " をこの Mac から削除します。「続ける」、「インストール」の順にクリックすると、アンインストールが始まります。"),
                page("ja", name + " をアンインストールしました。"),
                product + " は、あなたのホームフォルダにだけインストールされています。インストール先でホームフォルダを選んでください。",
                product + " は、このコンピュータのすべてのユーザ用と、あなたのホームフォルダの両方にインストールされています。"
                          "選んだインストール先から削除します。もう一方を削除するには、もう一度実行してください。"};
    return {product + " (Uninstall)",
            page("en", "This removes " + name + " from this Mac. Click Continue, then Install, to uninstall it."),
            page("en", name + " was uninstalled."),
            product + " is installed in your home folder only. Choose your home folder as the destination.",
            product + " is installed for all users of this computer and in your home folder. It is removed from the "
                      "destination that you choose. Run this again to remove the other one."};
}

} // namespace

std::vector<std::string> sharedFolders(const std::vector<std::pair<std::string, std::string>>& installLocations) {
    std::set<std::string> out;
    auto add = [&](std::string path) {
        while (path.size() > 1) {
            out.insert(path.substr(1));
            path.resize(path.rfind('/'));
        }
    };
    for (auto& f : macFolders()) add(f.path);
    for (auto* f : kSystemFolders) add(f);
    for (auto& [id, path] : installLocations) add(path);
    return {out.begin(), out.end()};
}

std::string uninstallScript(const std::vector<std::string>& identifiers, const std::vector<std::string>& shared, bool hook, bool either) {
    return script("# Removes what the packages below installed. Written by Kompou (docs/macos.md#uninstalling).\n", "uninstall", 1,
                  identifiers, shared, {}, hook, either);
}

std::string previousScript(const Product& product, const std::string& previous) {
    std::set<std::string> kept;
    for (auto& c : product.packages)
        for (auto& item : c.payload)
            if (item.path.size() > 2) kept.insert(item.path.substr(2));  // without "./"
    return script("# Removes a feature that only earlier releases had. Written by Kompou (docs/macos.md#renamed-and-removed-features).\n",
                  "upgrade", 0, {previous}, product.sharedFolders, {kept.begin(), kept.end()}, false);
}

std::string leftOutScript(const Product& product, const std::string& package) {
    return script("# Removes a feature that was cleared in an upgrade. Written by Kompou (docs/macos.md#features-components-and-files).\n",
                  "upgrade", 0, {package}, product.sharedFolders, {}, false);
}

Product uninstaller(const ir::Package& pkg, const Product& product) {
    auto& mac = pkg.macos.pkg;
    std::vector<std::string> identifiers;
    for (auto& c : product.packages)
        if (!c.payload.empty()) identifiers.push_back(c.identifier);
    for (auto& c : product.packages)
        if (!c.previous.empty()) identifiers.push_back(c.previous);

    // The texts, in each language of the product; the ones of the first language are the keys of the others.
    std::vector<UninstallerTexts> texts;
    if (product.languages.empty()) texts.push_back(uninstallerTexts(pkg.product.culture, product.title));
    for (auto& l : product.languages) texts.push_back(uninstallerTexts(l.culture, l.texts.at(product.title)));
    Product u;
    u.title = texts[0].title;
    u.identifier = product.identifier + ".uninstaller";
    u.version = product.version;
    u.localSystem = product.localSystem;
    u.currentUserHome = product.currentUserHome;
    u.hostArchitectures = product.hostArchitectures;
    u.minimumSystemVersion = product.minimumSystemVersion;
    u.generator = product.generator;
    if (identifiers.empty()) return u;

    const bool either = u.localSystem && u.currentUserHome;
    for (size_t i = 0; i < product.languages.size(); ++i) {
        Language l{product.languages[i].name, product.languages[i].culture, {{texts[0].title, texts[i].title}}};
        if (either) l.texts.insert({{texts[0].inHome, texts[i].inHome}, {texts[0].inBoth, texts[i].inBoth}});
        u.languages.push_back(std::move(l));
    }
    for (size_t i = 0; i < texts.size(); ++i) {
        const auto language = u.languages.empty() ? std::string() : u.languages[i].name;
        u.resources.push_back({"welcome", {}, "welcome.html", texts[i].welcome, language});
        u.resources.push_back({"conclusion", {}, "conclusion.html", texts[i].conclusion, language});
    }
    if (either) {
        u.removes = identifiers;
        u.inHomeMessage = texts[0].inHome;
        u.inBothMessage = texts[0].inBoth;
    }

    ComponentPackage c;
    c.identifier = u.identifier;
    c.fileName = "uninstaller.pkg";
    c.postinstallData = uninstallScript(identifiers, sharedFolders(mac.installLocations), !mac.uninstaller.script.empty(), either);
    c.uninstallHook = mac.uninstaller.script;
    Choice choice;
    choice.id = c.identifier;
    choice.visible = false;
    choice.enabled = false;
    choice.packages.push_back(c.identifier);
    u.packages.push_back(std::move(c));
    u.choices.push_back(std::move(choice));
    return u;
}

} // namespace kompou::pkg
