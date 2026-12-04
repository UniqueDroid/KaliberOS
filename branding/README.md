# KaliberOS — branding

The KaliberOS mark: a **K with a set stone**. In a watch movement (the
*Kaliber*) every pivot runs in a red ruby jewel bearing; the round stone with
its pivot hole is that jewel, joining stem and arms the way Unruh and Core
hold the system together.

Everything here follows the design language in
[`docs/design/smartwatch-system`](../docs/design/smartwatch-system/README.md)
("Modernist · Wearable"): ink on ground, no gradients, Archivo, and the red
accent used for **exactly one** element — the stone. The mark itself is the
soft cut: round stroke ends, a round stone and a rounded icon field, so it
reads friendly rather than hard-edged next to the UI.

## Files

| Folder | Contents |
| --- | --- |
| `mark/` | The symbol alone: `kaliberos-mark` (ink, light ground), `-dark` (ground, dark/AMOLED), `-ambient` (always-on: neutral 900 / accent 400), `-1bit` (e-ink), `-small` (small cut, ≤ 32 px) |
| `icon/` | App icon on an ink field with rounded corners (r 22): `kaliberos-icon`, `kaliberos-icon-small` (≤ 32 px, favicons) |
| `wordmark/` | "Kaliber" Archivo 800 + "OS" Archivo 400, outlined (no font needed) — light, `-dark`, `-1bit` |
| `lockup/` | Mark + wordmark, horizontal — light, `-dark`, `-1bit` |
| `banner/` | README header 960 × 288, light and `-dark` (GitHub switches by colour scheme); same composition as the design system's cover, text outlined |
| `png/` | Raster exports: icon 16–512, mark 512, lockup 1200 |
| `src/` | `build_branding.py` regenerates all SVGs; `export_png.sh` the PNGs |

All SVGs except `-ambient` and `icon/` have a transparent ground.

## Colours

| Role | Hex | Token |
| --- | --- | --- |
| Ink | `#201E1D` | `--color-text` |
| Ground | `#F3F2F2` | `--color-bg` |
| Ruby (stone) | `#EC3013` | `--color-accent` |
| Ambient ground / ink / stone | `#2D2B2B` / `#9B9797` / `#FF9783` | neutral 900 / neutral 500 / accent 400 |

On AMOLED boot screens use pure black `#000000` as the ground so the pixels stay off.

## Construction (96 × 96 units)

- **Strokes** 8 wide, round caps and joins. Stroke : field = 1 : 12, the same
  ratio as the 2 px / 24 px Lucide icons — the mark sits next to any system icon.
- **Stem** vertical, centre x 26.5, from y 20 to 76 (16–80 with the caps).
- **Arms** 45°, from the stone's rim out to y 20 and y 76, level with the
  stem's ends.
- **Stone** circle r 11 centred at (41.5, 48), touching the stem; pivot hole
  r 3.5, open (transparent) so the ground shows through.
- **Clear space** the 96-unit field; the glyph is centred in it (22.5 units left and right).
- **Small cut** (≤ 32 px): stroke 12, stone r 13, no pivot hole — otherwise the
  stem drops below 3 px and the hole fills in.
- **1-bit** (Watchy e-ink): stone stays solid ink, separated from the K by a
  3-unit ground ring; no colour needed.
- **App icon** field corner radius 22 units (~23 %).
- **Lockup**: cap height = 40 units (5/8 of the glyph height), centred on
  the stone; gap from glyph to wordmark = stone diameter (22 units).

## Don't

- Don't colour anything else red next to the mark, or the stone in another colour
  (except the ambient accent 400).
- Don't outline, shadow, sharpen the corners back or put the mark on a gradient or photo.
- Don't centre-stack the lockup — like everything in the system it is flush left.
- Don't use the regular cut below 32 px or the small cut above 64 px.

Wordmark outlines are derived from [Archivo](https://github.com/Omnibus-Type/Archivo)
by Omnibus-Type, SIL Open Font License 1.1.
