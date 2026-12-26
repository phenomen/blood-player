"""Makes the fonts in assets/ from the ones Blood's site uses.

    pip install fonttools brotli
    python tools/fonts.py path/to/anomalyco/blood

Open Mono in Blood's own cut comes first. In the regular weight its wider set fills in the letters and marks that cut
lacks; the bold one only draws the player's own words.
"""
import sys
from pathlib import Path

from fontTools.pens.recordingPen import DecomposingRecordingPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont

blood = Path(sys.argv[1])
fonts = blood / "site/vendor/landing-base/public/fonts"
assets = Path(__file__).parent.parent / "assets"


def add(font, code, name, draw, advance):
    pen = TTGlyphPen(None)
    draw(pen)
    font["glyf"][name] = pen.glyph()
    glyph = font["glyf"][name]
    glyph.recalcBounds(font["glyf"])
    font["hmtx"][name] = (advance, getattr(glyph, "xMin", 0))
    for table in font["cmap"].tables:
        if table.isUnicode() and (code < 0x10000 or table.format == 12):
            table.cmap[code] = name


def fill(font, other):
    """Adds the letters and marks only `other` has, as plain outlines."""
    have, glyphs = font.getBestCmap(), other.getGlyphSet()
    for code, name in other.getBestCmap().items():
        if code not in have and code < 0x2190:
            flat = DecomposingRecordingPen(glyphs)
            glyphs[name].draw(flat)
            add(font, code, f"wide{code:04X}", flat.replay, other["hmtx"][name][0])


for weight, cut in (("Regular", "openmono-kinky-400"), ("Bold", "openmono-brand-700")):
    font = TTFont(fonts / f"{cut}.woff2")
    if weight == "Regular":
        fill(font, TTFont(fonts / "openmono-regular-latin.woff2"))
        fill(font, TTFont(fonts / "openmono-regular-rest.woff2"))
    font["maxp"].recalc(font)
    font["hhea"].recalc(font)
    for flavor, end in ((None, "ttf"), ("woff2", "woff2")):
        font.flavor = flavor
        font.save(assets / f"OpenMono-{weight}.{end}")
    print(weight, len(font.getBestCmap()), "characters")
