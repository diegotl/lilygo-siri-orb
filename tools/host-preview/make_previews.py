#!/usr/bin/env python3
"""Regenerate the images in preview/ from the host preview.

Runs build.sh into a temporary directory, then writes:
  preview/preview.webp       one full cycle at half resolution, 15 fps
                             (animated WebP: full colour at a tenth of
                             the size of a GIF)
  preview/contact-sheet.png  12 labelled frames across the cycle
  preview/full-frame.png     one full-resolution frame of the waves

Requires Pillow (pip install pillow) and a C++17 compiler.
Usage: python3 tools/host-preview/make_previews.py
"""

import pathlib
import subprocess
import sys
import tempfile

from PIL import Image, ImageDraw

SCRIPT_DIR = pathlib.Path(__file__).resolve().parent
PREVIEW_DIR = SCRIPT_DIR.parent.parent / "preview"

FPS = 15  # frames saved per second by host_main.cpp
FULL_FRAME = "full_05000.ppm"
# Contact sheet times, seconds into the cycle (waves, dots, pause).
SHEET_TIMES = [0.3, 0.8, 2.0, 4.0, 6.0, 8.0, 10.2, 11.0, 12.5, 13.0, 15.0, 17.5]
SHEET_COLUMNS = 4
LABEL_HEIGHT = 22


def main():
    with tempfile.TemporaryDirectory() as tmp:
        subprocess.run([str(SCRIPT_DIR / "build.sh"), tmp], check=True,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        frames_dir = pathlib.Path(tmp)
        frames = [Image.open(path).convert("RGB")
                  for path in sorted(frames_dir.glob("frame_*.ppm"))]
        if not frames:
            sys.exit("no frames produced")
        full = Image.open(frames_dir / FULL_FRAME).convert("RGB")

    PREVIEW_DIR.mkdir(exist_ok=True)

    frames[0].save(PREVIEW_DIR / "preview.webp", save_all=True,
                   append_images=frames[1:], duration=round(1000 / FPS),
                   loop=0, quality=90, method=6)

    full.save(PREVIEW_DIR / "full-frame.png", optimize=True)

    thumb_w, thumb_h = frames[0].size
    rows = (len(SHEET_TIMES) + SHEET_COLUMNS - 1) // SHEET_COLUMNS
    sheet = Image.new("RGB", (SHEET_COLUMNS * thumb_w,
                              rows * (thumb_h + LABEL_HEIGHT)))
    draw = ImageDraw.Draw(sheet)
    for n, seconds in enumerate(SHEET_TIMES):
        index = min(round(seconds * FPS), len(frames) - 1)
        x = (n % SHEET_COLUMNS) * thumb_w
        y = (n // SHEET_COLUMNS) * (thumb_h + LABEL_HEIGHT)
        sheet.paste(frames[index], (x, y))
        draw.text((x + 6, y + thumb_h + 4), f"{index / FPS:.1f} s",
                  fill=(220, 220, 220))
    sheet.save(PREVIEW_DIR / "contact-sheet.png", optimize=True)

    print(f"wrote {len(frames)} frames to {PREVIEW_DIR}")


if __name__ == "__main__":
    main()
