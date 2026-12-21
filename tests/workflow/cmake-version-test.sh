#!/bin/sh
# Checks .github/actions/release-prepare/cmake-version.sh, which the release workflows use to read the version of the
# commit they release (a release stops when it reads none):
#   - made-up CMakeLists.txt texts: VERSION on the line after project(kompou, on the same line, CR LF line ends, tabs,
#     a project of another name, no VERSION;
#   - the repository's CMakeLists.txt: given the CMakeCache.txt of a tree that CMake configured from it, the version
#     must be its CMAKE_PROJECT_VERSION, the one CMake itself read; without one, it must be <major>.<minor>.<patch>.
#
#   sh tests/workflow/cmake-version-test.sh [build/x64/CMakeCache.txt]
#
# test.yml runs it in the windows job, at both levels, with the tree of the x64-all-hosts preset.
set -eu
cd "$(dirname "$0")/../.."
reader=.github/actions/release-prepare/cmake-version.sh
failed=0

fail() {
  echo "error: $*" >&2
  failed=$((failed + 1))
}

# check <case> <expected version, empty for none> <text, with \n \r \t>
check() {
  got=$(printf '%b' "$3" | sh "$reader")
  if [ "$got" = "$2" ]; then echo "ok: $1: '$got'"; else fail "$1: expected '$2', read '$got'"; fi
}

check "VERSION on the next line" 1.2.3 'cmake_minimum_required(VERSION 3.25)\n\nproject(kompou\n    VERSION 1.2.3\n    DESCRIPTION "x"\n    LANGUAGES C CXX)\n'
check "one line" 1.2.3 'cmake_minimum_required(VERSION 3.25)\nproject(kompou VERSION 1.2.3 LANGUAGES C CXX)\n'
check "CR LF line ends" 1.2.3 'project(kompou\r\n    VERSION 1.2.3\r\n    LANGUAGES C CXX)\r\n'
check "tabs" 10.20.30 'project(kompou\n\tVERSION\t10.20.30)\n'
check "a project of another name" '' 'project(kompou_cahost VERSION 9.9.9)\n'
check "no VERSION" '' 'cmake_minimum_required(VERSION 3.25)\nproject(kompou LANGUAGES C CXX)\n'

version=$(sh "$reader" < CMakeLists.txt)
if [ $# -ge 1 ]; then
  [ -f "$1" ] || { echo "error: $1 not found" >&2; exit 1; }
  cmake_version=$(sed -n 's/^CMAKE_PROJECT_VERSION:STATIC=//p' "$1" | tr -d '\r')
  if [ -z "$cmake_version" ]; then
    fail "no CMAKE_PROJECT_VERSION in $1"
  elif [ "$version" = "$cmake_version" ]; then
    echo "ok: CMakeLists.txt: '$version', as CMake read it ($1)"
  else
    fail "CMakeLists.txt: read '$version', but CMake read '$cmake_version' ($1)"
  fi
elif echo "$version" | grep -Eq '^[0-9]+\.[0-9]+\.[0-9]+$'; then
  echo "ok: CMakeLists.txt: '$version'"
else
  fail "CMakeLists.txt: read '$version', not <major>.<minor>.<patch>"
fi

[ "$failed" -eq 0 ] || { echo "$failed check(s) failed" >&2; exit 1; }
