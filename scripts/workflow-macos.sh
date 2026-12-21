#!/bin/sh
# Builds, signs and packages Kompou on this Mac, with the Developer ID and the notarization credentials of
# .secrets/workflow.json (docs/build.md, "Local signed releases"):
#   build    sh porting/build.sh macos-universal --cahost-dir <dir> (kompou, kompou-gui.app, tests)
#   package  porting/common/tools/package.mjs: sign (Developer ID), notarize, staple, the .dmg: .out/porting/
#   verify   codesign, stapler and spctl on the .dmg and its contents, and SHA256SUMS-macos.txt
#
#   sh scripts/workflow-macos.sh [--doctor] [--only <steps>] [--skip <steps>] [--no-sign] [--no-notarize]
#                                [--tests full|minimum|none] [--cahost-dir <dir>] [--incomplete] [--settings <file>]
#   sh scripts/workflow-macos.sh --init             makes .secrets/workflow.json from scripts/workflow/settings.example.json
#   sh scripts/workflow-macos.sh --fetch-cahosts    downloads the CA hosts of this version from GitHub Actions
#   sh scripts/workflow-macos.sh --help
#
# The steps are in scripts/workflow/ (Node.js); the log of each run is .out/workflow/logs/.
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
command -v node > /dev/null 2>&1 || { echo "workflow-macos: node is not on PATH (install Node.js)" >&2; exit 1; }
cd "$root"
exec node scripts/workflow/main.mjs macos "$@"
