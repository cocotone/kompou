#!/bin/sh
# Prints the version of project(kompou VERSION x.y.z) in the CMakeLists.txt on stdin, or nothing when there is none.
# The arguments of project() may be on separate lines, as CMake allows (the repository's CMakeLists.txt puts VERSION on
# the line after project(kompou), so the text is read as one line. The first project(kompou VERSION) counts.
#
#   git show <commit>:CMakeLists.txt | sh .github/actions/release-prepare/cmake-version.sh
#
# release-prepare reads the version of the commit to release with it; tests/workflow/cmake-version-test.sh (test.yml,
# windows job) checks it against the version CMake itself read.
tr '\r\n' '  ' |
  sed -n 's/project(kompou[[:space:]]\{1,\}VERSION[[:space:]]\{1,\}\([0-9][0-9.]*\).*/@@\1/; s/.*@@//p'
