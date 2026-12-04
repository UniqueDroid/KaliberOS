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
# Soft cut: every stroke ends and turns round (cap radius = half the stroke),
# and the stone is a round jewel bearing with its pivot hole, as a real
# ruby in a Kaliber — no hard corners anywhere in the mark.
# Regular cut: stroke 8 (1:12, same ratio as the 2px/24px Lucide icons).
REG = dict(sx=26.5, stroke=8, top=20, bot=76, r=11, hole=3.5)
# Small cut (<= 32 px): stroke 12, stone r 13, no pivot hole (it would fill in).
SMALL = dict(sx=25.5, stroke=12, top=22, bot=74, r=13, hole=0)
GAP_1BIT = 3  # 1-bit: ground ring around the stone


def geom(small=False):
    g = dict(SMALL if small else REG)
    half = g["stroke"] / 2
    g["cx"] = g["sx"] + half + g["r"]          # stone touches the stem
    reach = 48 - g["top"]                       # arms run at 45 degrees
    g["ax"] = g["cx"] + reach                   # arm end x
    g["right"] = g["ax"] + half                 # glyph right edge
    return g


def circle_d(cx, cy, r):
    return (f"M{cx - r:g} {cy:g}a{r:g} {r:g} 0 1 0 {2 * r:g} 0"
            f"a{r:g} {r:g} 0 1 0 {-2 * r:g} 0z")


def stone_d(g, grow=0):
    d = circle_d(g["cx"], 48, g["r"] + grow)
    if g["hole"] and not grow:
        d += circle_d(g["cx"], 48, g["hole"])
    return d


def mark_shapes(ink, stone, small=False, mono=False, dx=0.0):
    g0 = geom(small)
    sw = g0["stroke"]
    # Arms end on the stone's rim, so the pivot hole stays clear.
    e = round(g0["r"] / 2 ** 0.5, 2)
    ex = g0["cx"] + e
    g = f'<g transform="translate({dx:g} 0)">' if dx else "<g>"
    g += (f'<g fill="none" stroke="{ink}" stroke-width="{sw:g}" '
          f'stroke-linecap="round" stroke-linejoin="round">'
          f'<path d="M{g0["sx"]:g} {g0["top"]:g}V{g0["bot"]:g}"/>'
          f'<path d="M{g0["ax"]:g} {g0["top"]:g}L{ex:g} {48 - e:g}M{ex:g} {48 + e:g}L{g0["ax"]:g} {g0["bot"]:g}"/></g>')
    if mono:
        # 1-bit (e-ink): solid stone set into the K by a ground ring,
        # so it stays distinct without colour. `stone` is the ground colour here.
        g += f'<path d="{stone_d(g0, GAP_1BIT)}" fill="{stone}"/>'
        g += f'<path d="{stone_d(g0)}" fill="{ink}" fill-rule="evenodd"/>'
    else:
        g += f'<path d="{stone_d(g0)}" fill="{stone}" fill-rule="evenodd"/>'
    return g + "</g>"


ICON_RADIUS = 22  # app icon field corner radius (~23 %, like a phone launcher)


def svg(w, h, body, title, bg=None, rx=0):
    rr = f' rx="{rx:g}"' if rx else ""
    rect = f'<rect width="{w:g}" height="{h:g}"{rr} fill="{bg}"/>' if bg else ""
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


def text_paths(wm, runs, x0, baseline, size, fill, track=-0.03):
    """Outline `runs` [(text, weight)] at a font size in px (not cap height)."""
    out, x = [], x0
    s = size / wm.upem
    for text, wt in runs:
        f = wm.fonts.get(wt)
        cmap, gs, hmtx = f.getBestCmap(), f.getGlyphSet(), f["hmtx"]
        for ch in text:
            name = cmap[ord(ch)]
            pen = SVGPathPen(gs)
            gs[name].draw(TransformPen(pen, (s, 0, 0, -s, x, baseline)))
            d = pen.getCommands()
            if d:
                out.append(f'<path d="{d}" fill="{fill}"/>')
            x += hmtx[name][0] * s + track * size
    return "".join(out)


TAGLINE = "A JS app framework for ESP32 watches and devices."


def banner(wm, ground, ink, muted, slab, jewel):
    """README header, 960 x 288 — same composition as the design system's cover."""
    b = f'<rect width="960" height="288" fill="{ground}"/>'
    b += f'<rect x="528" y="-24" width="192" height="336" rx="22" fill="{slab}"/>'
    b += (f'<g stroke="{slab}" stroke-width="48" stroke-linecap="round">'
          '<line x1="843" y1="93" x2="936" y2="0"/><line x1="843" y1="195" x2="912" y2="264"/></g>')
    b += f'<circle cx="792" cy="144" r="72" fill="{RUBY}"/><circle cx="792" cy="144" r="20" fill="{ground}"/>'
    b += "".join(f'<circle cx="600" cy="{y}" r="12" fill="{jewel}"/>' for y in (72, 144, 216))
    b += text_paths(wm, (("Kaliber", 800), ("OS", 400)), 40, 196, 80, ink)
    b += text_paths(wm, ((TAGLINE, 400),), 40, 243, 14, muted, track=0)
    return b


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
    write("icon/kaliberos-icon.svg", svg(96, 96, mark_shapes(GROUND, RUBY), "KaliberOS", bg=INK, rx=ICON_RADIUS))
    write("icon/kaliberos-icon-small.svg", svg(96, 96, mark_shapes(GROUND, RUBY, small=True), "KaliberOS", bg=INK, rx=ICON_RADIUS))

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
        # Lockup: gap from glyph edge to text = stone diameter.
        g = geom()
        tx = g["right"] + 2 * g["r"]
        body, end = wm.paths(tx, baseline, ink)
        clear = g["sx"] - g["stroke"] / 2  # same clear space right as left of the glyph
        width = round(end + clear, 2)
        write(f"lockup/kaliberos-lockup{variant}.svg",
              svg(width, 96, mark_shapes(ink, stone, mono=mono) + body, "KaliberOS"))


def main_banner(ttf):
    wm = Wordmark(ttf)
    write("banner/kaliberos-banner.svg",
          svg(960, 288, banner(wm, GROUND, INK, "#605d5d", INK, RUBY_AMB), "KaliberOS — " + TAGLINE))
    write("banner/kaliberos-banner-dark.svg",
          svg(960, 288, banner(wm, "#000000", GROUND, N500, N900, RUBY_AMB), "KaliberOS — " + TAGLINE))


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(sys.argv[1])
    main_banner(sys.argv[1])
