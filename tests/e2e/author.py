"""The author of the end-to-end test (.github/workflows/e2e-producer-consumer.yml): builds the installers of tests/e2e/packages.json with
the kompou on PATH, as a user who installed Kompou with install.sh or install.ps1 builds them, and checks who signed
that kompou.

  python3 tests/e2e/author.py --author <name> --content <checkout of v<version>> --out <folder> [--version <x.y.z>]

--content is the repository at the tag of the installed version: the definitions and tests/macos/ci/build-pkgs.sh are
taken from there, so that they are the ones that kompou was released with. It has no node_modules (no npm ci): kompou
compiles the definitions with the esbuild next to it (docs/cli.md, "Finding esbuild"). --version: the version kompou
must say it is.

The signature of the installed kompou must be the release's:
  Windows   kompou.exe: Authenticode, Valid
  macOS     kompou: Developer ID; kompou-gui.app next to bin/: accepted by Gatekeeper as notarized (spctl)
  Linux     none to check on the program (the packages have GPG signatures, .asc, when the release has them)

<out>/msi/<name>.msi   the msi entries, and SHA256SUMS
<out>/pkgs/            the .pkg and .dmg files of build-pkgs.sh, and its SHA256SUMS (on Windows with the bash of Git
                       for Windows)
<out>/logs/            the output of each build
<out>/meta.json        the author: OS, CPU, the kompou (path, --version, signature), the commit of --content, what was
                       built, what failed

Exits with 1 when an installer fails to build or the signature is not the release's; the installers are written all
the same. Standard library only.
"""

import argparse
import hashlib
import json
import os
import platform
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent


def run(argv, cwd=None, env=None, log=None):
    r = subprocess.run(argv, cwd=cwd, env=env, capture_output=True, text=True, encoding="utf-8", errors="replace")
    out = r.stdout + r.stderr
    if log:
        log.parent.mkdir(parents=True, exist_ok=True)
        log.write_text(f"$ {' '.join(str(a) for a in argv)}\n{out}\nexit code {r.returncode}\n", encoding="utf-8")
    return r.returncode, out


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def os_name():
    return {"Windows": "windows", "Darwin": "macos", "Linux": "linux"}.get(platform.system(), platform.system().lower())


# An error for one cell of the report: one line of at most 200 characters. Windows PowerShell names the error first,
# then where it was; codesign and spctl name the path first, then the reason: keep_end keeps the end.
def one_line(text, keep_end=False):
    text = " ".join(text.split())
    return text[-200:] if keep_end else text[:200]


# (what it is, whether it is the release's)
def signature(kompou):
    system = os_name()
    if system == "windows":
        # Under a pwsh step, PSModulePath names PowerShell 7's modules, which Windows PowerShell cannot load:
        # without it, Windows PowerShell builds its own default.
        env = {k: v for k, v in os.environ.items() if k.upper() != "PSMODULEPATH"}
        code, out = run(["powershell", "-NoProfile", "-Command",
                         f"$s = Get-AuthenticodeSignature -LiteralPath '{kompou}'; \"$($s.Status) $($s.SignerCertificate.Subject)\""],
                        env=env)
        text = out.strip() if code == 0 else f"unknown ({one_line(out)})"
        return text, text.startswith("Valid ")
    if system == "macos":
        code, out = run(["codesign", "-dv", "--verbose=2", str(kompou)])
        authority = [l.split("=", 1)[1] for l in out.splitlines() if l.startswith("Authority=")]
        text = authority[0] if authority else "ad hoc" if "Signature=adhoc" in out else f"unknown ({one_line(out, keep_end=True)})"
        ok = text.startswith("Developer ID Application:")
        app = kompou.parent.parent / "kompou-gui.app"
        code, out = run(["spctl", "--assess", "--type", "execute", "--verbose=2", str(app)])
        notarized = code == 0 and "Notarized Developer ID" in out
        text += "; kompou-gui.app " + ("notarized" if notarized else f"not accepted as notarized ({one_line(out, keep_end=True)})")
        return text, ok and notarized
    return "none (the Linux packages are signed with GPG, not the program)", True


def git_bash():
    for base in (os.environ.get("ProgramFiles"), os.environ.get("ProgramFiles(x86)")):
        bash = base and Path(base, "Git", "bin", "bash.exe")
        if bash and bash.is_file():
            return str(bash)
    return None


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--author", required=True)
    parser.add_argument("--content", required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--version")
    args = parser.parse_args()
    content = Path(args.content).resolve()
    out = Path(args.out).resolve()
    if out.exists():
        shutil.rmtree(out)
    (out / "msi").mkdir(parents=True)

    if (content / "node_modules").exists():
        sys.exit(f"author: {content / 'node_modules'} exists: kompou would use its esbuild, not the one it was installed with")
    found = shutil.which("kompou")
    if not found:
        sys.exit("author: kompou is not on PATH (install it with install.sh or install.ps1 first)")
    kompou = Path(found).resolve()
    code, version = run([str(kompou), "--version"])
    if code != 0:
        sys.exit(f"author: {kompou} does not run: {version}")
    version = version.strip()
    print(f"author {args.author}: {version} ({kompou})", flush=True)

    manifest = json.loads((HERE / "packages.json").read_text(encoding="utf-8"))
    built, failed = [], []
    if args.version and version != f"kompou {args.version}":
        failed.append(f"version ({version}, expected {args.version})")

    for entry in manifest["msi"]:
        name = entry["name"]
        msi = out / "msi" / f"{name}.msi"
        env = dict(os.environ, **entry.get("env", {}))
        code, text = run([str(kompou), "build", entry["definition"], "-o", str(msi)], cwd=content, env=env,
                         log=out / "logs" / f"{name}.log")
        if code == 0 and msi.is_file():
            built.append(f"msi/{name}.msi")
            print(f"ok      {name}.msi", flush=True)
        else:
            failed.append(f"msi/{name}.msi")
            print(f"FAILED  {name}.msi\n" + "".join(f"        {l}\n" for l in text.splitlines()), flush=True)
    with open(out / "msi" / "SHA256SUMS", "w", encoding="ascii", newline="\n") as f:
        for path in sorted((out / "msi").glob("*.msi")):
            f.write(f"{sha256(path)}  {path.name}\n")

    code, text = run([str(kompou), "targets", "--json"])
    targets = json.loads(text) if code == 0 else {"targets": []}
    shell = git_bash() if os_name() == "windows" else "sh"
    if not any(t.get("name") == "pkg" and t.get("available") for t in targets["targets"]):
        failed.append("pkgs (this kompou has no macOS targets)")
    elif not shell:
        failed.append("pkgs (no bash of Git for Windows)")
    else:
        slash = (lambda p: str(p).replace("\\", "/")) if os_name() == "windows" else str
        code, text = run([shell, slash(content / manifest["pkgs"]["script"]), slash(kompou), slash(out / "pkgs")],
                         cwd=content, log=out / "logs" / "pkgs.log")
        if code == 0 and (out / "pkgs" / "SHA256SUMS").is_file():
            # "<hash> *./<name>" (sha256sum -b); some names have spaces ("Uninstall keys.pkg").
            listed = [l.split(None, 1)[1].lstrip("*").removeprefix("./")
                      for l in (out / "pkgs" / "SHA256SUMS").read_text(encoding="utf-8").splitlines() if l.strip()]
            built += [f"pkgs/{n}" for n in listed]
            print(f"ok      pkgs: {len(listed)} files", flush=True)
        else:
            failed.append("pkgs")
            print("FAILED  pkgs\n" + "".join(f"        {l}\n" for l in text.splitlines()[-40:]), flush=True)

    signed, signed_ok = signature(kompou)
    if not signed_ok:
        failed.append(f"signature ({signed})")
    code, commit = run(["git", "rev-parse", "HEAD"], cwd=content)
    meta = {
        "author": args.author, "os": os_name(), "arch": platform.machine().lower(), "kompou": version,
        "kompouPath": str(kompou), "signature": signed, "content": commit.strip() if code == 0 else None,
        "built": built, "failed": failed,
    }
    (out / "meta.json").write_text(json.dumps(meta, indent=2) + "\n", encoding="utf-8")
    print(f"author {args.author}: {len(built)} built" + (f"; FAILED: {', '.join(failed)}" if failed else ""), flush=True)
    print(f"kompou signature: {signed}", flush=True)
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
