"""The third party of the end-to-end test on macOS (.github/workflows/e2e-producer-consumer.yml): installs and removes the .pkg and .dmg
files of every author (tests/e2e/author.py) with Apple's tools, and writes what happened. No kompou and no Node.js:
the checks are those of tests/macos/ci (installer, pkgutil, hdiutil, launchctl; sudo for the packages of the whole
computer).

  python3 tests/e2e/macos.py --installers <folder of installers-<author>/> --content <checkout of v<version>>
                             --runner <runner> --results <folder> --ds-store-python <python with ds_store and mac_alias>
                             [--logs <folder>]

The checks are those of tests/macos/ci of --content, the checkout of the tag of the version the authors used.

The authors' packages are the same bytes when their kompou wrote the same (the cross test and macos-pkg.yml check
that); the packages of each different set are installed once, and the result is every author's of the set.
  sums       the files are those the author listed in pkgs/SHA256SUMS
  install    tests/macos/ci/install-check.sh: where the files go, modes, choices, scripts, upgrades, launchd jobs
  uninstall  tests/macos/ci/uninstall-check.sh: the uninstaller kompou writes removes what the package installed
  dmg        tests/macos/ci/dmg-check.sh: the disk images open, show their window, and install from the volume

Writes <results>/e2e-macos-<runner>-<author>.json for each author. It installs on this Mac: run it on a CI runner or
in a throwaway machine (docs/build.md, "Clean environments"). Exits with 1 when a check fails. Standard library only.
"""

import argparse
import hashlib
import json
import platform
import subprocess
import sys
from pathlib import Path

def check(label, argv, logs, cwd):
    print(f"::group::{label}", flush=True)
    r = subprocess.run(argv, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
    print(r.stdout, flush=True)
    print("::endgroup::", flush=True)
    (logs / f"{label.replace(' ', '-').replace('/', '-')}.log").write_text(r.stdout, encoding="utf-8")
    if r.returncode == 0:
        return "ok"
    last = [l for l in r.stdout.splitlines() if l.strip()][-1:] or [f"exit code {r.returncode}"]
    return f"failed: {last[0][:200]}"


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--installers", required=True)
    parser.add_argument("--content", required=True)
    parser.add_argument("--runner", required=True)
    parser.add_argument("--results", required=True)
    parser.add_argument("--ds-store-python", required=True)
    parser.add_argument("--logs", default="e2e-logs")
    args = parser.parse_args()
    content = Path(args.content).resolve()
    ci = content / "tests" / "macos" / "ci"
    results = Path(args.results)
    results.mkdir(parents=True, exist_ok=True)
    logs = Path(args.logs).resolve()
    logs.mkdir(parents=True, exist_ok=True)
    macos = subprocess.run(["sw_vers", "-productVersion"], capture_output=True, text=True).stdout.strip()

    authors = {}
    for meta_file in sorted(Path(args.installers).glob("*/meta.json")):
        meta = json.loads(meta_file.read_text(encoding="utf-8"))
        authors[meta["author"]] = (meta, meta_file.parent)
    if not authors:
        sys.exit(f"macos: no installers in {args.installers}")

    # The sets of identical packages: the authors grouped by their SHA256SUMS.
    cells = {}
    sets = {}
    for name, (meta, folder) in authors.items():
        sums = folder / "pkgs" / "SHA256SUMS"
        if not sums.is_file():
            cells[name] = {"sums": "failed: no packages (the author built none)"}
            continue
        r = subprocess.run(["shasum", "-a", "256", "-c", "SHA256SUMS"], cwd=sums.parent, capture_output=True, text=True)
        if r.returncode != 0:
            cells[name] = {"sums": f"failed: {(r.stdout + r.stderr).strip().splitlines()[-1]}"}
            continue
        count = len([l for l in sums.read_text(encoding="utf-8").splitlines() if l.strip()])
        cells[name] = {"sums": f"ok ({count} files)"}
        sets.setdefault(hashlib.sha256(sums.read_bytes()).hexdigest(), []).append(name)

    for digest, members in sets.items():
        first = members[0]
        pkgs = str((authors[first][1] / "pkgs").resolve())  # the checks run in --content
        print(f"packages {digest[:12]}: {', '.join(members)} (installing {first}'s)", flush=True)
        outcome = {
            "install": check(f"install {first}", ["sh", str(ci / "install-check.sh"), pkgs], logs, content),
            "uninstall": check(f"uninstall {first}", ["sh", str(ci / "uninstall-check.sh"), pkgs], logs, content),
            "dmg": check(f"dmg {first}", ["sh", str(ci / "dmg-check.sh"), pkgs, args.ds_store_python], logs, content),
        }
        for name in members:
            cells[name].update(outcome)
            cells[name]["sameBytes"] = ", ".join(m for m in members if m != name) or "-"
            cells[name]["installed"] = first

    failed = False
    for name, (meta, _) in authors.items():
        ok = all(v.startswith("ok") for k, v in cells[name].items() if k in ("sums", "install", "uninstall", "dmg")) \
            and "install" in cells[name]
        failed |= not ok
        record = {
            "thirdParty": "macos", "runner": args.runner, "author": name, "kompou": meta["kompou"],
            "signature": meta.get("signature"), "os": f"macOS {macos} ({platform.machine()})", "cells": cells[name],
            "status": "ok" if ok else "failed",
        }
        (results / f"e2e-macos-{args.runner}-{name}.json").write_text(json.dumps(record, indent=2) + "\n", encoding="utf-8")
        print(f"{name}: {record['status']} {json.dumps(cells[name])}", flush=True)
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
