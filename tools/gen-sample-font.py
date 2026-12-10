"""Generates docs/samples/payload/kompou-sample.ttf, the font installed by docs/samples/13-fonts-typelib.ts.

A minimal TrueType font made for Kompou (MIT, like the rest of the samples): every printable ASCII
character is an outlined box. It exists so that the font sample and the CI round trip install a real
font without shipping a third-party one.

    pip install fonttools
    python tools/gen-sample-font.py
"""
import os

from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen

FAMILY = "Kompou Sample"
OUT = os.path.join(os.path.dirname(__file__), "..", "docs", "samples", "payload", "kompou-sample.ttf")


def box(outer, inner=None):
    pen = TTGlyphPen(None)
    x0, y0, x1, y1 = outer
    pen.moveTo((x0, y0)); pen.lineTo((x0, y1)); pen.lineTo((x1, y1)); pen.lineTo((x1, y0)); pen.closePath()
    if inner:  # counter, drawn the other way round
        x0, y0, x1, y1 = inner
        pen.moveTo((x0, y0)); pen.lineTo((x1, y0)); pen.lineTo((x1, y1)); pen.lineTo((x0, y1)); pen.closePath()
    return pen.glyph()


def main():
    fb = FontBuilder(1000, isTTF=True)
    glyphs = [".notdef", "space", "box"]
    fb.setupGlyphOrder(glyphs)
    cmap = {0x20: "space"}
    cmap.update({c: "box" for c in range(0x21, 0x7F)})
    fb.setupCharacterMap(cmap)
    fb.setupGlyf({
        ".notdef": box((50, 0, 450, 700), (100, 50, 400, 650)),
        "space": TTGlyphPen(None).glyph(),
        "box": box((60, 0, 540, 700), (140, 80, 460, 620)),
    })
    fb.setupHorizontalMetrics({".notdef": (500, 50), "space": (300, 0), "box": (600, 60)})
    fb.setupHorizontalHeader(ascent=800, descent=-200)
    fb.setupNameTable({
        "familyName": FAMILY,
        "styleName": "Regular",
        "uniqueFontIdentifier": "Kompou: " + FAMILY + " Regular: 1.0",
        "fullName": FAMILY,
        "psName": "kompou-Sample-Regular",
        "version": "Version 1.000",
        "copyright": "Kompou contributors (MIT)",
        "description": "Test font of the Kompou samples: every character is a box.",
    })
    fb.setupOS2(sTypoAscender=800, sTypoDescender=-200, usWinAscent=800, usWinDescent=200, fsType=0)
    fb.setupPost()
    fb.setupHead(unitsPerEm=1000)
    fb.save(OUT)
    print("wrote", os.path.normpath(OUT))


if __name__ == "__main__":
    main()
