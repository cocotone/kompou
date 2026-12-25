#!/bin/sh
# Builds, packages and signs Kompou on this Linux system, with the GPG key of .secrets/workflow.json
# (docs/build.md, "Local signed releases"):
#   build    sh porting/build.sh linux-rust --cahost-dir <dir> (kompou, kompou-gui, tests)
#   package  porting/common/tools/package.mjs --deb --rpm: the -gui tar.gz, the .deb and the .rpm in .out/porting/
#   sign     rpmsign: the .rpm; gpg --detach-sign: <file>.asc for SHA256SUMS-linux.txt and each package
#   verify   SHA256SUMS-linux.txt and the .asc signatures
#
#   sh scripts/workflow-linux.sh [--doctor] [--only <steps>] [--skip <steps>] [--no-sign]
#                                [--tests full|minimum|none] [--cahost-dir <dir>] [--incomplete] [--settings <file>]
#   sh scripts/workflow-linux.sh --init             makes .secrets/workflow.json from scripts/workflow/settings.example.json
#   sh scripts/workflow-linux.sh --fetch-cahosts    downloads the CA hosts of this version from GitHub Actions
#   sh scripts/workflow-linux.sh --help
#
# The steps are in scripts/workflow/ (Node.js); the log of each run is .out/workflow/logs/.
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
command -v node > /dev/null 2>&1 || { echo "workflow-linux: node is not on PATH (install Node.js)" >&2; exit 1; }
cd "$root"
exec node scripts/workflow/main.mjs linux "$@"
