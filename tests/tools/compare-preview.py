# Compares `kompou preview` with the real dialogs (the ui-walk job of CI runs it with --max).
#
#   python tests/tools/compare-preview.py [--build build/x64] [--out <dir>] [--no-capture] [--dpi-aware]
#                                         [--max <percent>] [filter]
#
# For each dialog below (in the install, change, repair, remove or resume state): shows it with kompou_dialogshot (Windows Installer itself, no installation),
# renders the preview of the same package with Microsoft Edge (headless) at the same size, and writes
# <out>/<pkg>-<Dialog>.cmp.png (real | preview | difference) with the share of differing pixels.
# Needs the showcase packages (ctest -R ui-showcase), Microsoft Edge and Pillow (pip install pillow).
# A pixel differs when its brightness is outside the range of the 3 x 3 pixels around it in the other
# picture: anti-aliasing (GDI draws Latin text with ClearType, Edge in grey scale) and shifts of less
# than a pixel do not count, text that wraps or moves does. --max fails (exit code 1) when a dialog
# differs in more than that share of its pixels; the dialogs match within about 1.5 %, a missing
# control changes less than that, so look at the pictures as well.
# --dpi-aware captures the dialogs at the DPI of the display (as msiexec shows them on a display scaled
# to 125 %, 150 % or 200 %) and compares them with `kompou preview --dpi` scaled up to the same size.
import argparse, json, os, pathlib, re, subprocess, sys

try:
    from PIL import Image, ImageChops, ImageFilter
except ImportError:
    sys.exit("compare-preview: needs Pillow (pip install pillow)")

# The properties of the installer states (as `kompou preview --state` sets them).
STATES = {
    "change": ["Installed=1", "KompouUIMode=Change"],
    "repair": ["Installed=1", "KompouUIMode=Repair"],
    "remove": ["Installed=1", "KompouUIMode=Remove", "REMOVE=ALL"],
    "resume": ["Installed=1", "RESUME=1"],
}

# package (build/x64/tests/out/ui-<name>.msi), dialog, kompou_dialogshot options[, state]
DIALOGS = [
    ("setup-type", "WelcomeDlg", []),
    ("setup-type", "LicenseDlg", []),
    ("setup-type", "SetupTypeDlg", ["--cost"]),
    ("setup-type", "CustomizeDlg", ["--cost"]),
    ("setup-type", "DiskCostDlg", ["--cost"]),
    ("setup-type", "ProgressDlg", []),
    ("setup-type", "ExitDlg", []),
    ("setup-type", "CancelDlg", []),
    ("setup-type", "FilesInUse", []),
    ("setup-type", "MaintenanceWelcomeDlg", [], "change"),
    ("setup-type", "MaintenanceTypeDlg", [], "change"),
    ("setup-type", "VerifyReadyDlg", ["--cost"], "repair"),
    ("setup-type", "VerifyReadyDlg", ["--cost"], "remove"),
    ("setup-type", "ResumeDlg", [], "resume"),
    ("japanese", "WelcomeDlg", []),
    ("japanese", "LicenseDlg", []),
    ("japanese", "SetupTypeDlg", ["--cost"]),
    ("japanese", "CustomizeDlg", ["--cost"]),
    ("folder", "FolderDlg", ["--cost"]),
    ("folder", "BrowseDlg", ["--cost", "_KompouBrowseProperty=INSTALLFOLDER"]),
    ("scope", "ScopeDlg", ["--cost"]),
    ("scope", "VerifyReadyDlg", ["--cost", "ALLUSERS=1", "MSIINSTALLPERUSER="]),
    ("simple", "WelcomeLicenseDlg", []),
    ("simple", "ExitDlg", []),
    ("branded", "WelcomeDlg", []),
    ("branded", "FolderDlg", ["--cost"]),
    ("pages", "EditionDlg", []),
    ("pages", "ConnectionDlg", []),
]
EDGE = [r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe",
        r"C:\Program Files\Microsoft\Edge\Application\msedge.exe"]


def render(svg, width, height, png, scale=1.0):
    """The client area of the preview (the drawn title bar and frame cropped) as Edge shows it at `scale`."""
    edge = next((e for e in EDGE if os.path.exists(e)), None)
    if not edge:
        sys.exit("compare-preview: Microsoft Edge not found")
    html = png[:-4] + ".html"
    with open(html, "w", encoding="utf-8") as f:
        f.write('<!DOCTYPE html><html><body style="margin:0;overflow:hidden;background:#fff">'
                f'<img src="{pathlib.Path(svg).resolve().as_uri()}" style="position:absolute;left:-1px;top:-30px">'
                '</body></html>')
    subprocess.run([edge, "--headless=new", "--disable-gpu", "--hide-scrollbars", f"--force-device-scale-factor={scale}",
                    f"--window-size={round(width / scale)},{round(height / scale)}", f"--screenshot={os.path.abspath(png)}",
                    pathlib.Path(html).resolve().as_uri()], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    os.remove(html)
    return Image.open(png).convert("RGB").crop((0, 0, width, height))


def outside(a, b, threshold=48):
    """The pixels of `a` whose brightness is more than `threshold` outside the 3 x 3 range around them in `b`."""
    lo, hi = b.filter(ImageFilter.MinFilter(3)), b.filter(ImageFilter.MaxFilter(3))
    return ImageChops.lighter(ImageChops.subtract(lo, a), ImageChops.subtract(a, hi)).point(lambda v: 255 if v > threshold else 0)


def main():
    repo = pathlib.Path(__file__).resolve().parents[2]
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", default=str(repo / "build" / "x64"))
    ap.add_argument("--out", default=str(repo / "build" / "x64" / "tests" / "out" / "preview-compare"))
    ap.add_argument("--no-capture", action="store_true", help="reuse the captures of the last run")
    ap.add_argument("--dpi-aware", action="store_true", help="capture and preview at the DPI of the display")
    ap.add_argument("--max", type=float, help="fail when a dialog differs in more than this percentage of its pixels")
    ap.add_argument("filter", nargs="?", default="", help="regular expression on <pkg>-<Dialog>")
    a = ap.parse_args()
    build, out = pathlib.Path(a.build), pathlib.Path(a.out)
    kompou = build / "src" / "Release" / "kompou.exe"
    shot = build / "tests" / "Release" / "kompou_dialogshot.exe"
    out.mkdir(parents=True, exist_ok=True)

    failed = []
    for pkg, dialog, opts, *state in DIALOGS:
        state = state[0] if state else "install"
        stem = f"{pkg}-{dialog}" + (f".{state}" if state != "install" else "")
        if a.filter and not re.search(a.filter, stem):
            continue
        msi = build / "tests" / "out" / f"ui-{pkg}.msi"
        real = out / stem
        if not a.no_capture or not (out / (stem + ".png")).exists():
            aware = ["--dpi-aware"] if a.dpi_aware else []
            subprocess.run([str(shot), str(msi), dialog, str(real), *opts, *STATES.get(state, []), *aware], check=True,
                           stdout=subprocess.DEVNULL)
        meta = json.load(open(str(real) + ".json", encoding="utf-8"))
        dpi = meta.get("dpi", 96)
        sets = [x for o in opts if "=" in o and not o.startswith("_") for x in ("--set", o)]
        prev_dir = out / (stem + ".preview")
        subprocess.run([str(kompou), "preview", str(msi), "-o", str(prev_dir), "--dialog", dialog, "--state", state,
                        "--dpi", str(dpi), *sets],
                       check=True, stdout=subprocess.DEVNULL)
        w, h = meta["client"]
        r = Image.open(str(real) + ".png").convert("RGB")
        p = render(str(prev_dir / (dialog + ".svg")), w, h, str(out / (stem + ".prev.png")), dpi / 96)
        rl, pl = r.convert("L"), p.convert("L")
        d = ImageChops.lighter(outside(rl, pl), outside(pl, rl))
        score = d.histogram()[255] / (w * h)
        img = Image.new("RGB", (w * 3 + 20, h), "#ff00ff")
        img.paste(r, (0, 0))
        img.paste(p, (w + 10, 0))
        img.paste(Image.merge("RGB", (d, d.point(lambda v: 0), d.point(lambda v: 0))), (2 * w + 20, 0))
        img.save(str(out / (stem + ".cmp.png")))
        over = a.max is not None and score * 100 > a.max
        if over:
            failed.append(stem)
        print(f"{stem:40} {score * 100:5.2f}% differing pixels" + (f" at {dpi} DPI" if dpi != 96 else "") +
              (f" (more than {a.max}%)" if over else ""))
    print(f"comparisons: {out}")
    if failed:
        sys.exit(f"compare-preview: {len(failed)} dialog(s) differ from the preview: {', '.join(failed)}")


if __name__ == "__main__":
    main()
