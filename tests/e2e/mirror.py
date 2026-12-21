"""A mirror of the GitHub releases of Kompou on this machine, for the end-to-end test (.github/workflows/e2e.yml).

install.sh and install.ps1 take their files from KOMPOU_RELEASES_URL when it is set. This serves a folder of release
files in the layout of https://github.com/cocotone/kompou/releases, runs a command with KOMPOU_RELEASES_URL pointing
at it, and stops when the command ends (its exit code is this script's):

  python3 tests/e2e/mirror.py --files <folder> [--files <folder> ...] [--scripts <folder>] -- <command> [args...]

  <url>/releases/latest                      redirects to <url>/releases/tag/v<version>
  <url>/releases/tag/v<version>              a page (200), as GitHub answers
  <url>/releases/download/v<version>/<file>  the files of the --files folders
  <url>/install.sh, <url>/install.ps1        the install scripts of --scripts (the repository's root): the command
                                             fetches them as a user fetches them from raw.githubusercontent.com

The version is the one in the names of the files (kompou-<version>-...): one version only. Files of the same name in
several folders are an error, except the checksums (SHA256SUMS-<os>.txt), whose lines are merged: the Linux packages
of two jobs each come with the checksums of their own.

The command gets, besides KOMPOU_RELEASES_URL, KOMPOU_E2E_MIRROR: <url>, where the install scripts are. "{url}" in its
arguments is replaced by <url> too. The mirror listens on 127.0.0.1 only, on a free port. Standard library only.
"""

import argparse
import http.server
import os
import re
import subprocess
import sys
import threading
from pathlib import Path

VERSIONED = re.compile(r"^kompou[-_](\d+\.\d+\.\d+)[-_.]")
SUMS = re.compile(r"^SHA256SUMS(-[a-z]+)?\.txt$")


def collect(folders):
    files = {}
    sums = {}
    versions = set()
    for folder in folders:
        for path in sorted(Path(folder).rglob("*")):
            if not path.is_file():
                continue
            name = path.name
            if SUMS.match(name):
                lines = sums.setdefault(name, [])
                for line in path.read_text(encoding="ascii").splitlines():
                    if line.strip() and line not in lines:
                        lines.append(line)
                continue
            m = VERSIONED.match(name)
            if not m:
                continue
            if name in files:
                sys.exit(f"mirror: {name} is in {files[name]} and {path}")
            files[name] = path
            versions.add(m.group(1))
    if len(versions) != 1:
        sys.exit(f"mirror: expected the files of one version in {', '.join(folders)}, found {sorted(versions) or 'none'}")
    return versions.pop(), files, {n: ("\n".join(sorted(ls, key=lambda l: l.split()[-1])) + "\n").encode("ascii")
                                   for n, ls in sums.items()}


def handler(version, files, sums, scripts):
    class Handler(http.server.BaseHTTPRequestHandler):
        def answer(self, body):
            path = self.path.split("?", 1)[0]
            content = None
            kind = "application/octet-stream"
            if path == "/releases/latest":
                self.send_response(302)
                self.send_header("Location", f"http://{self.headers['Host']}/releases/tag/v{version}")
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            if path == f"/releases/tag/v{version}":
                content, kind = f"<html><body>Kompou {version}</body></html>\n".encode(), "text/html; charset=utf-8"
            elif path.startswith(f"/releases/download/v{version}/"):
                name = path.rsplit("/", 1)[1]
                if name in sums:
                    content, kind = sums[name], "text/plain; charset=utf-8"
                elif name in files:
                    content = files[name].read_bytes()
            elif scripts and path in ("/install.sh", "/install.ps1"):
                content, kind = (Path(scripts) / path[1:]).read_bytes(), "text/plain; charset=utf-8"
            if content is None:
                self.send_error(404)
                return
            self.send_response(200)
            self.send_header("Content-Type", kind)
            self.send_header("Content-Length", str(len(content)))
            self.end_headers()
            if body:
                self.wfile.write(content)

        def do_GET(self):
            self.answer(True)

        def do_HEAD(self):
            self.answer(False)

        def log_message(self, format, *args):
            sys.stderr.write(f"mirror: {self.command} {self.path} {args[1] if len(args) > 1 else ''}\n")

    return Handler


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--files", action="append", required=True, help="a folder of release files (recursive)")
    parser.add_argument("--scripts", help="the folder with install.sh and install.ps1")
    parser.add_argument("command", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    command = args.command[1:] if args.command[:1] == ["--"] else args.command
    if not command:
        parser.error("no command (after --)")

    version, files, sums = collect(args.files)
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), handler(version, files, sums, args.scripts))
    url = f"http://127.0.0.1:{server.server_address[1]}"
    threading.Thread(target=server.serve_forever, daemon=True).start()
    print(f"mirror: Kompou {version} at {url}/releases: {', '.join(sorted(files))}; {', '.join(sorted(sums))}", flush=True)
    env = dict(os.environ, KOMPOU_RELEASES_URL=f"{url}/releases", KOMPOU_E2E_MIRROR=url)
    try:
        code = subprocess.run([a.replace("{url}", url) for a in command], env=env).returncode
    finally:
        server.shutdown()
    sys.exit(code)


if __name__ == "__main__":
    main()
