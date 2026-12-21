"""The report of the end-to-end test (.github/workflows/e2e-producer-consumer.yml): the authors by the third parties, from the
authors' meta.json and the third parties' result files.

  python3 tests/e2e/report.py --authors <folder of installers-<author>/> --results <folder of e2e-*.json>
                              --expect <JSON: {"authors": [...], "windows": [...], "macos": [...]}> --out <report.md>

A cell is the status of one third party (a runner) with the installers of one author; a cell that is expected but has
no result (a job that failed before it wrote one) is "missing". Also writes the report to the job summary on GitHub
Actions. Exits with 1 when a cell is not ok. Standard library only.
"""

import argparse
import json
import os
import sys
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--authors", required=True)
    parser.add_argument("--results", required=True)
    parser.add_argument("--expect", required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--title", default="End-to-end test")
    args = parser.parse_args()
    expect = json.loads(args.expect)

    metas = {}
    for f in Path(args.authors).glob("*/meta.json"):
        m = json.loads(f.read_text(encoding="utf-8"))
        metas[m["author"]] = m
    results = {}
    for f in Path(args.results).rglob("e2e-*.json"):
        r = json.loads(f.read_text(encoding="utf-8-sig"))
        results[(r["thirdParty"], r["runner"], r["author"])] = r

    columns = [("windows", r) for r in expect.get("windows", [])] + [("macos", r) for r in expect.get("macos", [])]
    lines = [f"# {args.title}", "",
             "Authors (rows) build installers with the kompou that install.sh / install.ps1 installed; third parties "
             "(columns) install and remove them without kompou.", "",
             "| author | kompou | signature | built | " + " | ".join(f"{os} `{r}`" for os, r in columns) + " |",
             "| --- | --- | --- | --- | " + " | ".join("---" for _ in columns) + " |"]
    bad = 0
    details = []
    for author in expect["authors"]:
        m = metas.get(author)
        row = [author, m["kompou"] if m else "missing", m.get("signature", "") if m else "",
               (f"{len(m['built'])}" + (f", failed: {', '.join(m['failed'])}" if m["failed"] else "")) if m else "missing"]
        if not m or m["failed"]:
            bad += 1
        for os_, runner in columns:
            r = results.get((os_, runner, author))
            if r is None:
                row.append("missing")
                bad += 1
                continue
            row.append(r["status"])
            if r["status"] != "ok":
                bad += 1
            details.append(f"- {author} on {os_} `{runner}` ({r.get('os', '')}): " +
                           "; ".join(f"{k} {v}" for k, v in r["cells"].items()))
        lines.append("| " + " | ".join(str(c).replace("|", "\\|") for c in row) + " |")
    lines += ["", "## Cells", ""] + (details or ["(none)"]) + [""]
    lines.append(f"{'FAILED: ' + str(bad) + ' cell(s) not ok' if bad else 'all cells ok'}")
    text = "\n".join(lines) + "\n"
    Path(args.out).write_text(text, encoding="utf-8")
    print(text)
    if os.environ.get("GITHUB_STEP_SUMMARY"):
        with open(os.environ["GITHUB_STEP_SUMMARY"], "a", encoding="utf-8") as f:
            f.write(text)
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
