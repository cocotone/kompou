#!/bin/sh
# Installs Kompou on macOS or Linux, in your home folder (no sudo):
#
#   curl -fsSL https://raw.githubusercontent.com/cocotone/kompou/main/install.sh | sh
#
# Options (after "sh -s --" when piped, e.g. `... | sh -s -- --version 0.14.0`):
#   --version <x.y.z>    the release to install (default: the latest)
#   --dir <folder>       where to install (default: ~/.kompou); kompou is <folder>/bin/kompou
#   --no-modify-path     do not add <folder>/bin to PATH in your shell's startup file
# The same as environment variables: KOMPOU_VERSION, KOMPOU_INSTALL, KOMPOU_NO_MODIFY_PATH=1.
# KOMPOU_RELEASES_URL replaces https://github.com/cocotone/kompou/releases (a mirror with the same layout:
# <url>/latest redirecting to <url>/tag/v<version>, and the files in <url>/download/v<version>/).
#
# What it does:
#   1. picks the package of the GitHub release: kompou-<version>-macos-universal.dmg (.zip in earlier releases), or
#      kompou-<version>-linux-<x64|arm64>.tar.gz (the static build: kompou and esbuild, no kompou-gui)
#   2. checks its SHA-256 against SHA256SUMS-macos.txt or SHA256SUMS-linux.txt of the same release
#   3. unpacks it into the folder (macOS: mounts the disk image out of sight, copies its folder, unmounts it),
#      replacing an earlier installation made by this script (a folder that
#      exists and was not made by it is left alone: the script stops)
#   4. adds <folder>/bin to PATH: in GitHub Actions through $GITHUB_PATH, elsewhere in the startup file of
#      your shell (~/.zshrc, ~/.bashrc or ~/.bash_profile on macOS, fish's conf.d, else ~/.profile)
# On Linux, kompou-gui comes with the -gui packages, the .deb or the .rpm (docs/install.md).
# To uninstall: remove the folder, and the line this script added to the startup file.
set -eu

repo_url="https://github.com/cocotone/kompou/releases"
releases=${KOMPOU_RELEASES_URL:-$repo_url}
version=${KOMPOU_VERSION:-}
dir=${KOMPOU_INSTALL:-"$HOME/.kompou"}
modify_path=yes
case ${KOMPOU_NO_MODIFY_PATH:-} in "" | 0) ;; *) modify_path=no ;; esac
marker=.kompou-install

say() { printf 'kompou-install: %s\n' "$*" >&2; }
fail() {
  say "error: $*"
  exit 1
}

while [ $# -gt 0 ]; do
  case $1 in
    --version) [ $# -ge 2 ] || fail "--version needs a value"; version=$2; shift 2 ;;
    --version=*) version=${1#*=}; shift ;;
    --dir) [ $# -ge 2 ] || fail "--dir needs a value"; dir=$2; shift 2 ;;
    --dir=*) dir=${1#*=}; shift ;;
    --no-modify-path) modify_path=no; shift ;;
    -h | --help)
      cat << 'EOF'
Installs Kompou in your home folder: curl -fsSL https://raw.githubusercontent.com/cocotone/kompou/main/install.sh | sh
Options (piped: ... | sh -s -- <options>):
  --version <x.y.z>   the release to install (default: the latest)            KOMPOU_VERSION
  --dir <folder>      where to install (default: ~/.kompou)                  KOMPOU_INSTALL
  --no-modify-path    do not add <folder>/bin to your shell's startup file   KOMPOU_NO_MODIFY_PATH=1
EOF
      exit 0
      ;;
    *) fail "unknown option $1 (see --help)" ;;
  esac
done
version=${version#v}
[ -n "$dir" ] || fail "the installation folder is empty"
case $dir in /*) ;; *) dir="$(pwd)/$dir" ;; esac
dir=${dir%/}

# ---- the package for this system
case $(uname -s) in
  Darwin)
    os=macos arch=universal ext=dmg sums=SHA256SUMS-macos.txt
    major=$(sw_vers -productVersion 2> /dev/null | cut -d. -f1)
    if [ -n "$major" ] && [ "$major" -lt 11 ] 2> /dev/null; then fail "Kompou needs macOS 11 or later"; fi
    command -v ditto > /dev/null 2>&1 || fail "ditto not found"
    command -v hdiutil > /dev/null 2>&1 || fail "hdiutil not found"
    ;;
  Linux)
    os=linux ext=tar.gz sums=SHA256SUMS-linux.txt
    case $(uname -m) in
      x86_64 | amd64) arch=x64 ;;
      aarch64 | arm64) arch=arm64 ;;
      *) fail "no Linux package for $(uname -m) (there are x64 and arm64)" ;;
    esac
    command -v tar > /dev/null 2>&1 || fail "tar not found"
    ;;
  MINGW* | MSYS* | CYGWIN*) fail "on Windows, run install.ps1 in PowerShell: irm https://raw.githubusercontent.com/cocotone/kompou/main/install.ps1 | iex" ;;
  *) fail "no package for $(uname -s) (there are macOS, Linux and Windows)" ;;
esac
command -v curl > /dev/null 2>&1 || fail "curl not found"
if command -v sha256sum > /dev/null 2>&1; then
  sha256() { sha256sum "$1" | cut -d' ' -f1; }
elif command -v shasum > /dev/null 2>&1; then
  sha256() { shasum -a 256 "$1" | cut -d' ' -f1; }
else
  fail "sha256sum or shasum not found"
fi

# ---- the folder: new, empty, or an earlier installation made by this script
if [ -e "$dir" ] || [ -L "$dir" ]; then
  [ -d "$dir" ] && [ ! -L "$dir" ] || fail "$dir exists and is not a folder"
  if [ ! -f "$dir/$marker" ] && [ -n "$(ls -A "$dir")" ]; then
    fail "$dir exists and was not made by this script; remove it, or choose another folder with --dir"
  fi
fi

# ---- the version: the tag that <releases>/latest redirects to
if [ -z "$version" ]; then
  latest=$(curl -fsSLI -o /dev/null -w '%{url_effective}' "$releases/latest") ||
    fail "no release found at $releases (or it cannot be reached)"
  case $latest in
    */tag/v*) version=${latest##*/tag/v} ;;
    *) fail "no release found at $releases" ;;
  esac
fi
case $version in
  [0-9]*.[0-9]*.[0-9]*) ;;
  *) fail "unexpected version '$version' (expected x.y.z)" ;;
esac
name="kompou-$version-$os-$arch"
base="$releases/download/v$version"

# ---- download and check
tmp=$(mktemp -d 2> /dev/null || mktemp -d -t kompou)
stage=
mounted=
cleanup() {
  if [ -n "$mounted" ]; then hdiutil detach "$mounted" -force > /dev/null 2>&1 || true; fi
  rm -rf "$tmp"
  if [ -n "$stage" ]; then rm -rf "$stage"; fi
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM

listed() { awk -v f="$1" '$2 == f || $2 == "*" f { print $1; exit }' "$tmp/$sums"; }
curl -fsSL -o "$tmp/$sums" "$base/$sums" ||
  fail "cannot download $base/$sums (is there a $os package in release v$version?)"
file="$name.$ext"
expected=$(listed "$file")
# Earlier releases have a zip for macOS (0.18.0 and before).
if [ -z "$expected" ] && [ "$os" = macos ]; then
  ext=zip file="$name.zip"
  expected=$(listed "$file")
fi
[ -n "$expected" ] || fail "$sums does not list $name.$ext"

progress=-s
if [ -t 2 ]; then progress=--progress-bar; fi
say "downloading $file (Kompou $version)"
curl -fL $progress -o "$tmp/$file" "$base/$file" || fail "cannot download $base/$file"
actual=$(sha256 "$tmp/$file")
[ "$actual" = "$expected" ] || fail "SHA-256 of $file is $actual, but $sums says $expected"
say "SHA-256 checked against $sums"

# ---- unpack next to the folder, then put it in place
parent=$(dirname "$dir")
mkdir -p "$parent" || fail "cannot create $parent"
stage=$(mktemp -d "$parent/.kompou-install.XXXXXX") || fail "cannot write to $parent"
if [ "$ext" = dmg ]; then
  # Mounted without a Finder window, read-only; ditto keeps the signatures and the stapled ticket. hdiutil's
  # messages (newer macOS warns that attach is deprecated, for diskutil image, which macOS 11 lacks) are shown only
  # when it fails.
  mkdir "$tmp/volume"
  if ! hdiutil attach -nobrowse -readonly -noautoopen -mountpoint "$tmp/volume" "$tmp/$file" > /dev/null 2> "$tmp/attach.log"; then
    cat "$tmp/attach.log" >&2
    fail "cannot mount $file"
  fi
  mounted="$tmp/volume"
  [ -d "$mounted/$name" ] || fail "$file has no $name folder"
  ditto "$mounted/$name" "$stage/$name" || fail "cannot copy $name out of $file"
  hdiutil detach "$mounted" > /dev/null 2>&1 || hdiutil detach "$mounted" -force > /dev/null 2>&1 || true
  mounted=
elif [ "$ext" = zip ]; then
  ditto -x -k "$tmp/$file" "$stage" || fail "cannot unpack $file"
else
  tar -xzf "$tmp/$file" -C "$stage" || fail "cannot unpack $file"
fi
[ -x "$stage/$name/bin/kompou" ] || fail "$file has no $name/bin/kompou"
printf '%s\n' "$version" > "$stage/$name/$marker"

if [ -d "$dir" ]; then
  old="$stage/previous"
  mv "$dir" "$old" || fail "cannot move the earlier installation out of $dir"
  if ! mv "$stage/$name" "$dir"; then
    mv "$old" "$dir" || true
    fail "cannot move the new installation to $dir"
  fi
else
  mv "$stage/$name" "$dir" || fail "cannot move the new installation to $dir"
fi
bin="$dir/bin"
installed=$("$bin/kompou" --version 2>&1) || fail "$bin/kompou does not run: $installed"
say "installed $installed in $dir"

# ---- PATH
on_path=no
case ":$PATH:" in *":$bin:"*) on_path=yes ;; esac
if [ -n "${GITHUB_PATH:-}" ]; then
  printf '%s\n' "$bin" >> "$GITHUB_PATH"
  say "added $bin to PATH for the next steps of the job (\$GITHUB_PATH)"
elif [ "$on_path" = yes ]; then
  :
elif [ "$modify_path" = no ]; then
  say "add $bin to PATH to run kompou"
else
  case $bin in "$HOME"/*) shown="\$HOME${bin#"$HOME"}" ;; *) shown=$bin ;; esac
  case $(basename "${SHELL:-sh}") in
    zsh) rc="${ZDOTDIR:-$HOME}/.zshrc" line="export PATH=\"$shown:\$PATH\"" ;;
    bash)
      if [ "$os" = macos ]; then rc="$HOME/.bash_profile"; else rc="$HOME/.bashrc"; fi
      line="export PATH=\"$shown:\$PATH\""
      ;;
    fish)
      rc="${XDG_CONFIG_HOME:-$HOME/.config}/fish/conf.d/kompou.fish"
      line="contains -- \"$bin\" \$PATH; or set -gx PATH \"$bin\" \$PATH"
      ;;
    *) rc="$HOME/.profile" line="export PATH=\"$shown:\$PATH\"" ;;
  esac
  if [ -f "$rc" ] && grep -qxF "$line" "$rc"; then
    :
  else
    mkdir -p "$(dirname "$rc")"
    printf '\n# Kompou (install.sh)\n%s\n' "$line" >> "$rc" || fail "cannot write to $rc"
    say "added $bin to PATH in $rc"
  fi
  say "open a new terminal, or run: export PATH=\"$bin:\$PATH\""
fi

if [ "$os" = macos ]; then
  say "kompou-gui: open \"$dir/kompou-gui.app\" (or move it to /Applications)"
fi
say "next: kompou init my-installer"
