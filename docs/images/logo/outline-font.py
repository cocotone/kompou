"""Writes wordmark.json, the outlines of the letters of the wordmark, for gen-logo.mjs.

The wordmark is set in Inter SemiBold (https://rsms.me/inter/, SIL Open Font License 1.1, which
allows outlines of the font in a logo). The logo holds only these outlines, not the font.

    pip install fonttools
    curl -L -o Inter.ttf "https://raw.githubusercontent.com/google/fonts/main/ofl/inter/Inter%5Bopsz%2Cwght%5D.ttf"
    python docs/images/logo/outline-font.py Inter.ttf

The variable font is fixed at weight 600 and optical size 32. Each letter is written with its
outline (SVG path data in font units, y up), its advance width and its bounds; "metrics" has the
units per em and the measured x-height and cap height.
"""
import json
import os
import sys

from fontTools.pens.boundsPen import BoundsPen
from fontTools.pens.svgPathPen import SVGPathPen
from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont

TEXT = "Kompou"
AXES = {"wght": 600, "opsz": 32}
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "wordmark.json")


def main():
    font = TTFont(sys.argv[1])
    family = font["name"].getDebugName(1)
    version = font["name"].getDebugName(5)
    font = instantiateVariableFont(font, AXES)
    glyphs = font.getGlyphSet()
    cmap = font.getBestCmap()

    def bounds(ch):
        pen = BoundsPen(glyphs)
        glyphs[cmap[ord(ch)]].draw(pen)
        return [round(v, 2) for v in pen.bounds]

    letters = []
    for ch in TEXT:
        name = cmap[ord(ch)]
        pen = SVGPathPen(glyphs, ntos=lambda v: ("%.1f" % v).rstrip("0").rstrip("."))
        glyphs[name].draw(pen)
        letters.append({"ch": ch, "d": pen.getCommands(), "advance": glyphs[name].width, "bounds": bounds(ch)})
    data = {
        "font": f"{family} {version}, wght {AXES['wght']}, opsz {AXES['opsz']}",
        "license": "SIL Open Font License 1.1",
        "metrics": {
            "unitsPerEm": font["head"].unitsPerEm,
            "xHeight": bounds("x")[3],    # the flat top of the x
            "capHeight": bounds("H")[3],  # the flat top of the H
        },
        "letters": letters,
    }
    with open(OUT, "w", encoding="utf-8", newline="\n") as f:
        json.dump(data, f, indent=2, ensure_ascii=False)
        f.write("\n")
    print("wrote", OUT)


if __name__ == "__main__":
    main()
