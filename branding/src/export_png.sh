#!/bin/sh
# Raster exports of the SVGs in branding/. Needs rsvg-convert (librsvg).
set -e
cd "$(dirname "$0")/.."
mkdir -p png
for s in 512 256 192 128 64 48; do
  rsvg-convert -w $s -h $s icon/kaliberos-icon.svg -o png/kaliberos-icon-$s.png
done
for s in 32 16; do
  rsvg-convert -w $s -h $s icon/kaliberos-icon-small.svg -o png/kaliberos-icon-$s.png
done
rsvg-convert -w 512 mark/kaliberos-mark.svg -o png/kaliberos-mark-512.png
rsvg-convert -w 512 mark/kaliberos-mark-dark.svg -o png/kaliberos-mark-dark-512.png
rsvg-convert -w 1200 lockup/kaliberos-lockup.svg -o png/kaliberos-lockup-1200.png
rsvg-convert -w 1200 lockup/kaliberos-lockup-dark.svg -o png/kaliberos-lockup-dark-1200.png
echo "png/ done"
