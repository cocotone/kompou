"""Compares the built-in dialog texts (src/msi/UiStrings.cpp) with the strings of other installer
UI string files (.wxl), to make sure Kompou's texts are its own wording.

    python tools/compare-ui-texts.py <en .wxl> [<ja .wxl>] [--max 0.75] [--all]

The .wxl files are not part of this repository; pass the paths of local copies. For every
built-in text of at least --min-length characters (English) / half of that (Japanese), the most
similar string of the .wxl of the same language is found. Short texts such as button names
("&Next", "Cancel") are the same in every installer and are not compared.

Exit code 1 when a compared text is at least --max similar (0.0-1.0, difflib ratio after
removing access keys and formatting), so the check can run after editing the texts.
"""

import argparse
import difflib
import pathlib
import re
import sys
import xml.etree.ElementTree as ET

ROOT = pathlib.Path(__file__).resolve().parent.parent
BACKSLASH = chr(92)

LITERAL = r'"((?:[^"' + BACKSLASH * 2 + r']|' + BACKSLASH * 2 + r'.)*)"'
ENTRY = re.compile(r"\{\s*" + LITERAL + r"\s*,\s*" + LITERAL + r"\s*,\s*" + LITERAL + r"\s*\}", re.S)


def unescape(s):
    out, i = [], 0
    while i < len(s):
        c = s[i]
        if c == BACKSLASH and i + 1 < len(s):
            n = s[i + 1]
            out.append({"n": "\n", "t": "\t"}.get(n, n))
            i += 2
        else:
            out.append(c)
            i += 1
    return "".join(out)


def builtin_texts():
    """(table, id, en, ja) of every entry of kUiStrings and kUiTextRows."""
    src = (ROOT / "src" / "msi" / "UiStrings.cpp").read_text(encoding="utf-8")
    split = src.index("kUiTextRows[]")
    rows = []
    for m in ENTRY.finditer(src):
        table = "uiText" if m.start() > split else "ui"
        rows.append((table, unescape(m.group(1)), unescape(m.group(2)), unescape(m.group(3))))
    return rows


def wxl_strings(path):
    tree = ET.parse(path)
    out = {}
    for el in tree.iter():
        if el.tag.endswith("String"):
            value = el.get("Value")
            if value is None:
                value = el.text or ""
            out[el.get("Id")] = value
    return out


def normalize(s, ja):
    s = re.sub(r"\{" + BACKSLASH * 2 + r"[^}]*\}", "", s)  # {\Font} style prefixes
    s = re.sub(r"\(&.\)", "", s) if ja else s
    s = s.replace("&", "")
    # [ProductName], [1]: the same in every installer; one character each, so that they do not
    # make short texts look alike.
    s = re.sub(r"\[[^\]]*\]", "#", s)
    s = re.sub(r"\s+", " ", s).strip()
    return s if ja else s.lower()


def best_match(text, candidates):
    best = (0.0, "", "")
    for cid, (norm, raw) in candidates.items():
        sm = difflib.SequenceMatcher(None, text, norm)
        if sm.real_quick_ratio() <= best[0] or sm.quick_ratio() <= best[0]:
            continue
        r = sm.ratio()
        if r > best[0]:
            best = (r, cid, raw)
    return best


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("en_wxl")
    ap.add_argument("ja_wxl", nargs="?")
    ap.add_argument("--max", type=float, default=0.75, help="fail at this similarity or above (default 0.75)")
    ap.add_argument("--min-length", type=int, default=30, help="compare English texts of this length or more (default 30)")
    ap.add_argument("--all", action="store_true", help="list every compared text, not only the similar ones")
    args = ap.parse_args()

    rows = builtin_texts()
    failed = 0
    for lang, path in (("en", args.en_wxl), ("ja", args.ja_wxl)):
        if not path:
            continue
        ja = lang == "ja"
        cands = {k: (normalize(v, ja), v) for k, v in wxl_strings(path).items() if v}
        min_len = args.min_length // 2 if ja else args.min_length
        compared = identical = similar = 0
        for table, sid, en, jt in rows:
            text = jt if ja else en
            norm = normalize(text, ja)
            if len(norm) < min_len:
                continue
            compared += 1
            ratio, cid, raw = best_match(norm, cands)
            if ratio >= 0.999:
                identical += 1
            if ratio >= args.max:
                similar += 1
            if ratio >= args.max or args.all:
                print(f"[{lang}] {ratio:.2f} {table}.{sid}: {text}")
                print(f"        ~ {cid}: {raw}")
        print(f"{lang}: {compared} text(s) compared, {identical} identical, {similar} at {args.max:.2f} or above")
        failed += similar
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
