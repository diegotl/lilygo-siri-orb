#!/usr/bin/env python3
"""Regenerate the images in preview/ from the host preview.

For each version (27 and 26, or the ones given as arguments), runs build.sh
into a temporary directory, then writes to preview/siri-<version>/:
  preview.webp       the host preview's run at half resolution (60 fps for
                     Siri 6 and 27, 30 fps for Siri 26) as lossless animated WebP
  contact-sheet.png  12 labelled frames across it
  full-frame.png     one full-resolution frame

Requires Pillow (pip install pillow) and a C++17 compiler.
Usage: python3 tools/host-preview/make_previews.py [27] [26]
"""

import os
import pathlib
import subprocess
import sys
import tempfile

from PIL import Image, ImageDraw

SCRIPT_DIR = pathlib.Path(__file__).resolve().parent
PREVIEW_DIR = SCRIPT_DIR.parent.parent / "preview"

SHEET_COLUMNS = 4
LABEL_HEIGHT = 22

# Per version: the full-resolution frame to keep, and the contact sheet
# times in seconds (see host_main.cpp for what each run covers).
VERSIONS = {
    "6": {"fps": 60},
    # One cycle: waves, dots, pause.
    "27": {
        "fps": 60,
        "full_frame": "full_05000.ppm",
        "sheet_times": [0.3, 0.8, 2.0, 4.0, 6.0, 8.0, 10.2, 11.0, 12.5, 13.0,
                        15.0, 17.5],
    },
    # The orb never stops; 10 s of its motion.
    "26": {
        "fps": 30,
        "full_frame": "full_05000.ppm",
        "sheet_times": [0.5, 1.3, 2.1, 2.9, 3.7, 4.5, 5.3, 6.1, 6.9, 7.7,
                        8.5, 9.3],
    },
}


def make(version):
    config = VERSIONS[version]
    fps = config["fps"]
    with tempfile.TemporaryDirectory() as tmp:
        subprocess.run([str(SCRIPT_DIR / "build.sh"), tmp], check=True,
                       env={**os.environ, "SIRI_VERSION": version},
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        frames_dir = pathlib.Path(tmp)
        frames = [Image.open(path).convert("RGB")
                  for path in sorted(frames_dir.glob("frame_*.ppm"))]
        if not frames:
            sys.exit(f"Siri {version}: no frames produced")
        if version == "6":
            timing, sheet = (frames_dir / "timing.txt").read_text().splitlines()
            full_ms, _, _ = map(int, timing.split())
            full_path = f"full_{full_ms:05d}.ppm"
            sheet_indices = list(map(int, sheet.split()))
        else:
            full_path = config["full_frame"]
            sheet_indices = [min(round(seconds * fps), len(frames) - 1)
                             for seconds in config["sheet_times"]]
        full = Image.open(frames_dir / full_path).convert("RGB")

    out_dir = PREVIEW_DIR / f"siri-{version}"
    out_dir.mkdir(parents=True, exist_ok=True)

    # The last sample is at the end of the run. Show it as the start of
    # the next cycle only, and use integer millisecond intervals with no drift.
    durations = [round((i + 1) * 1000 / fps) - round(i * 1000 / fps)
                 for i in range(len(frames) - 1)]
    frames[0].save(out_dir / "preview.webp", save_all=True,
                   append_images=frames[1:-1], duration=durations,
                   loop=0, lossless=True, quality=90, method=6)

    full.save(out_dir / "full-frame.png", optimize=True)

    thumb_w, thumb_h = frames[0].size
    rows = (len(sheet_indices) + SHEET_COLUMNS - 1) // SHEET_COLUMNS
    sheet = Image.new("RGB", (SHEET_COLUMNS * thumb_w,
                              rows * (thumb_h + LABEL_HEIGHT)))
    draw = ImageDraw.Draw(sheet)
    for n, index in enumerate(sheet_indices):
        x = (n % SHEET_COLUMNS) * thumb_w
        y = (n // SHEET_COLUMNS) * (thumb_h + LABEL_HEIGHT)
        sheet.paste(frames[index], (x, y))
        draw.text((x + 6, y + thumb_h + 4), f"{index / fps:.1f} s",
                  fill=(220, 220, 220))
    sheet.save(out_dir / "contact-sheet.png", optimize=True)

    print(f"Siri {version}: wrote {len(frames)} frames to {out_dir}")


def main():
    versions = sys.argv[1:] or ["27", "26"]
    for version in versions:
        if version not in VERSIONS:
            sys.exit(f"unknown version {version} (expected one of "
                     f"{', '.join(VERSIONS)})")
        make(version)


if __name__ == "__main__":
    main()
