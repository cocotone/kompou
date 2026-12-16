#!/bin/sh
# The linux and macos jobs of .github/workflows/macos-pkg.yml on one Mac with Apple silicon, Docker and Tart,
# without GitHub Actions: linux.sh, then macos.sh on what it built (as in the workflow, the macos steps run
# only when the linux steps passed). The windows job has no local counterpart.
#
#   tests/macos/local/run.sh [<out folder>]     (default: build/macos-local)
#
# On two machines, run linux.sh where Docker is, copy <out>/linux to the Mac, and run macos.sh there.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-$(cd "$here/../../.." && pwd)/build/macos-local}
sh "$here/linux.sh" "$out"
sh "$here/macos.sh" "$out"
