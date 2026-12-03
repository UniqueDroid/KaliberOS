#!/usr/bin/env python3
"""Regenerate every file in branding/ from the geometry below.

The wordmark is outlined from Archivo (SIL OFL 1.1) so the SVGs carry no
font dependency. Usage:

    curl -L -o /tmp/Archivo.ttf \
      "https://raw.githubusercontent.com/google/fonts/main/ofl/archivo/Archivo%5Bwdth%2Cwght%5D.ttf"
    pip install fonttools
    python3 branding/src/build_branding.py /tmp/Archivo.ttf
    # optional PNG export (needs rsvg-convert):
    sh branding/src/export_png.sh
"""
import os
import sys

from fontTools.pens.svgPathPen import SVGPathPen
from fontTools.pens.transformPen import TransformPen
from fontTools.ttLib import TTFont
from fontTools.varLib import instancer

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")

# ── palette (from docs/design/smartwatch-system, "Modernist · Wearable") ──
INK = "#201e1d"        # --color-text
GROUND = "#f3f2f2"     # --color-bg
RUBY = "#ec3013"       # --color-accent (accent 500)
N900 = "#2d2b2b"       # ambient ground (neutral 900)
N500 = "#9b9797"       # ambient ink (neutral 500)
RUBY_AMB = "#ff9783"   # ambient accent (accent 400)

# ── mark geometry, 96 x 96 unit field ──
# Regular cut: stroke 8 (1:12, same ratio as the 2px/24px Lucide icons).
STEM = (24, 16, 8, 64)
ARMS = "70.34,16 81.66,16 49.66,48 81.66,80 70.34,80 38.34,48"
STONE = "44,36 56,48 44,60 32,48"
# 1-bit halo: the stone grown by a 3-unit gap (3 * sqrt 2 on the diagonal).
HALO = "44,31.76 60.24,48 44,64.24 27.76,48"
HALO_S = "44,29.76 62.24,48 44,66.24 25.76,48"
# Small cut (<= 32 px): stroke 12, stone 28.
STEM_S = (20, 16, 12, 64)
ARMS_S = "63.51,16 80.49,16 48.49,48 80.49,80 63.51,80 31.51,48"
STONE_S = "44,34 58,48 44,62 30,48"


def mark_shapes(ink, stone, small=False, mono=False, dx=0.0):
    x, y, w, h = STEM_S if small else STEM
    arms = ARMS_S if small else ARMS
    st = STONE_S if small else STONE
    g = f'<g transform="translate({dx:g} 0)">' if dx else "<g>"
    g += f'<rect x="{x}" y="{y}" width="{w}" height="{h}" fill="{ink}"/>'
    g += f'<polygon points="{arms}" fill="{ink}"/>'
    if mono:
        # 1-bit (e-ink): solid stone set into the K by a 3-unit ground gap,
        # so it stays distinct without colour. `stone` is the ground colour here.
        halo = HALO_S if small else HALO
        g += f'<polygon points="{halo}" fill="{stone}"/><polygon points="{st}" fill="{ink}"/>'
    else:
        g += f'<polygon points="{st}" fill="{stone}"/>'
    return g + "</g>"


def svg(w, h, body, title, bg=None):
    rect = f'<rect width="{w:g}" height="{h:g}" fill="{bg}"/>' if bg else ""
    return (
        f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w:g} {h:g}" '
        f'width="{w:g}" height="{h:g}" role="img" aria-label="{title}">'
        f"<title>{title}</title>{rect}{body}</svg>\n"
    )


class Wordmark:
    """'Kaliber' in Archivo 800 + 'OS' in Archivo 400, tracking -0.03em."""

    CAP = 40.0          # cap height in mark units (5/8 of the 64-unit glyph)
    TRACK = -0.03       # em

    def __init__(self, ttf):
        base = TTFont(ttf)
        self.fonts = {
            wt: instancer.instantiateVariableFont(TTFont(ttf), {"wght": wt, "wdth": 100})
            for wt in (800, 400)
        }
        self.upem = base["head"].unitsPerEm
        self.cap_units = base["OS/2"].sCapHeight
        self.scale = self.CAP / self.cap_units

    def paths(self, x0, baseline, fill):
        out, x = [], x0
        for text, wt in (("Kaliber", 800), ("OS", 400)):
            f = self.fonts[wt]
            cmap, gs, hmtx = f.getBestCmap(), f.getGlyphSet(), f["hmtx"]
            for ch in text:
                name = cmap[ord(ch)]
                pen = SVGPathPen(gs)
                s = self.scale
                gs[name].draw(TransformPen(pen, (s, 0, 0, -s, x, baseline)))
                d = pen.getCommands()
                if d:
                    out.append(f'<path d="{d}" fill="{fill}"/>')
                x += hmtx[name][0] * s + self.TRACK * self.upem * s
        return "".join(out), x - self.TRACK * self.upem * self.scale


def write(name, data):
    path = os.path.join(OUT, name)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as fh:
        fh.write(data)
    print("wrote", os.path.relpath(path, OUT))


def main(ttf):
    # marks (transparent ground)
    write("mark/kaliberos-mark.svg", svg(96, 96, mark_shapes(INK, RUBY), "KaliberOS"))
    write("mark/kaliberos-mark-dark.svg", svg(96, 96, mark_shapes(GROUND, RUBY), "KaliberOS"))
    write("mark/kaliberos-mark-ambient.svg", svg(96, 96, mark_shapes(N500, RUBY_AMB), "KaliberOS", bg=N900))
    write("mark/kaliberos-mark-1bit.svg", svg(96, 96, mark_shapes("#000000", "#ffffff", mono=True), "KaliberOS"))
    write("mark/kaliberos-mark-small.svg", svg(96, 96, mark_shapes(INK, RUBY, small=True), "KaliberOS"))

    # app icon: ink field, ground mark
    write("icon/kaliberos-icon.svg", svg(96, 96, mark_shapes(GROUND, RUBY), "KaliberOS", bg=INK))
    write("icon/kaliberos-icon-small.svg", svg(96, 96, mark_shapes(GROUND, RUBY, small=True), "KaliberOS", bg=INK))

    # wordmark + lockups
    wm = Wordmark(ttf)
    baseline = 48 + wm.CAP / 2  # caps centred on the stone (y = 48)
    for variant, ink, stone, mono, bg in (
        ("", INK, RUBY, False, None),
        ("-dark", GROUND, RUBY, False, None),
        ("-1bit", "#000000", "#ffffff", True, None),
    ):
        body, end = wm.paths(0, baseline, ink)
        write(f"wordmark/kaliberos-wordmark{variant}.svg",
              svg(round(end, 2), 96, body, "KaliberOS"))
        # Lockup: gap from glyph edge (81.66) to text = stone width (24).
        tx = 81.66 + 24
        body, end = wm.paths(tx, baseline, ink)
        width = round(end + 16, 2)  # 16 units clear space at the right, as at the left of the glyph
        write(f"lockup/kaliberos-lockup{variant}.svg",
              svg(width, 96, mark_shapes(ink, stone, mono=mono) + body, "KaliberOS"))


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(sys.argv[1])
