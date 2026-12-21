#!/bin/sh
# The tests of .github/workflows/test.yml on this Mac or Linux system (docs/build.md, "Tests"):
#   build     porting/build.sh: kompou for this OS, and its tests at the level (minimum: ctest -L minimum)
#   produce   the cross test: every definition and the macOS test packages built with this kompou, into
#             .out/cross/<name>/ (name: macos-arm64, linux-x64, ...)
#   check     the cross test: every producer of .out/cross/ read with this kompou and compared with windows-x64
#   report    the matrix of every check-*.json of .out/cross/, producers by consumers
#   fetch     the producers of a run of test.yml (Windows, the other OSes) into .out/cross/ (gh)
#
#   sh scripts/test.sh [<command>...] [--level minimum|full] [--cross-dir <dir>] [--name <name>] [--kompou <file>]
#                      [--preset <preset>] [--cahost-dir <dir>] [--sample-bin <dir>] [--gui|--no-gui] [--no-tests]
#                      [--strict] [--run <id>]
#   sh scripts/test.sh --help
#
# Without a command: build, produce, check. The steps are in scripts/test/ (Node.js); the log of each run is
# .out/test/logs/.
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
command -v node > /dev/null 2>&1 || { echo "test: node is not on PATH (install Node.js)" >&2; exit 1; }
cd "$root"
exec node scripts/test/main.mjs "$@"
