# Siri Orb for the LilyGO T-Display-S3 AMOLED 1.75"

An animated orb inspired by the iOS 27 Siri AI animations, running on the
round, glass-domed LilyGO T-Display-S3-AMOLED 1.75" ("Arc").

<p align="center">
  <img src="preview/preview.webp" alt="Preview">
</p>

A dark glass orb with a milky lower half, crossed by light waves that carry
spectral fringes, followed by six fluid dots that circle, scatter through the
centre and melt into each other. It is drawn pixel by pixel in 24-bit colour
straight to the panel at 50–60 fps: no LVGL, no graphics library.

Everything runs locally on the board's ESP32-S3: every frame is computed in
real time on the device, with no network connection, no prerecorded video
and no companion app.

## On the device

https://github.com/user-attachments/assets/74f8e05b-a49b-4e0d-9768-e1a2a87c731c

## One cycle, frame by frame

![Frames across one cycle](preview/contact-sheet.png)

## Hardware

- **LilyGO T-Display-S3-AMOLED 1.75" V1.0** (H0175Y003AM panel, CO5300
  controller, 466 × 466, QSPI), with an ESP32-S3R8 (16 MB flash, 8 MB PSRAM).
- A USB-C cable.

This is the only board it has been tested on.

## Quick start

Install [PlatformIO](https://platformio.org/install) (the CLI or the VS Code
extension), connect the board over USB and run:

```bash
git clone https://github.com/<you>/lilygo-siri-orb.git
cd lilygo-siri-orb
pio run -t upload
```

PlatformIO detects the serial port. If you have several devices connected,
add `--upload-port <port>`. If the upload fails, hold the **BOOT** button
while plugging in the board and try again.

To see the log:

```bash
pio device monitor
```

```text
T-Display-S3-AMOLED 1.75 Arc - Siri 27
Display: 466 x 466, Siri 27, seed=..., rgb888, band=SRAM, 168..305
Siri orb running
Heartbeat: Siri 27 frames=1876 fps=62.5 heap=67912 psram=6819227 cpu=240 MHz
```

A heartbeat line is printed every 30 s. The fps includes the cheap frames of
the pause, so it reads higher than while the waves are on screen (~50 fps).

## The animation

By default each cycle is 18 s long (every duration can be changed, see
[Customizing](#customizing)):

| Time | What you see |
| --- | --- |
| 0–10 s | A flash, then the waves open, play and fade out |
| 10–17 s | The fluid dots: a ring of six that spins and pulses; every 5 s three of them fly through the centre and merge with the dots opposite |
| 17–18 s | The plain glass, then the next cycle starts |

The waves are procedural: their heights, speeds and shapes are computed on
the fly from a random seed picked at boot, smoothly blended between random
targets, with nothing stored or prerecorded. The motion continues from one
cycle to the next, so no two cycles look the same.

## Customizing

The animation durations and the main look are constants at the top of
[`src/siri_27.cpp`](src/siri_27.cpp). Change them and run
`pio run -t upload` again:

| Constant | Default | Meaning |
| --- | --- | --- |
| `kRunSeconds` | `10.0` | How long the waves play. `0` keeps them running forever (no dots). |
| `kDotsSeconds` | `7.0` | How long the dots show after the waves. `0` skips them. |
| `kPauseSeconds` | `1.0` | Rest on the plain glass before the next cycle. |
| `kRepeatSameMotion` | `false` | `true` replays the same wave motion every cycle. |
| `kOrbScale` | `1.0` | Orb size. The dome hides everything beyond ~195 px from the centre, so the default lets the dome's edge frame the orb. |
| `kDisplayBrightness` | `255` | Panel brightness, 0–255. |

The dots section further down (`kDots*`, `kDot*`) controls their ring size,
spin, pulse, scatter timing and glow.

## Preview on your computer

`tools/host-preview/` compiles the real launcher and renderer for your
computer, with a fake display driver, and writes one full cycle as PPM frames:

```bash
./tools/host-preview/build.sh            # frames in /tmp/siri-host-27/
./tools/host-preview/build.sh out/       # or in a directory of your choice
```

It needs a C++17 compiler (set `CXX` to choose one). To regenerate the images
in [`preview/`](preview/) (needs Python 3 and Pillow):

```bash
pip install pillow
python3 tools/host-preview/make_previews.py
```

## Frame dump

Send `d` over the serial port to receive the current frame as a
half-resolution PPM image (`P6`, 233 × 233).

## How it works

```text
include/
  co5300.h        display driver interface
  pin_config.h    board pins and panel size
  siri_scene.h    interface between the launcher and the renderer
src/
  main.cpp        launcher: buffers, setup, main loop, heartbeat, frame dump
  siri_27.cpp     the animation (pure pixel rendering, no Arduino calls)
  co5300.cpp      CO5300 QSPI driver on top of ESP-IDF's spi_master
tools/host-preview/
  build.sh, host_main.cpp, ...   desktop preview
```

- The static glass is drawn once into a full-screen buffer in PSRAM and sent
  to the panel at startup. Each frame, only the band around the waves is
  redrawn, in internal RAM, and pushed to the panel, along with small patches
  for the glow along the lower rim. The dots redraw only the area they cover.
- Both CPU cores render: a worker task on the second core draws the left half
  of each frame while the main loop draws the right half.
- The wave light is computed every 4th pixel column and interpolated in
  between; every pixel is still written. Sine lookups use a table, and the
  wave phase is kept wrapped to avoid slowdowns over time.
- The panel runs in 24-bit colour. In 16-bit colour, the dark greys of the
  glass showed visible dither dots on the AMOLED.

## Notes

- **The dome is glass.** Avoid pressure, sharp tools and solvents; hold the
  board by its edges.
- Content near the panel edge is not visible from the front: the dome
  squeezes everything beyond ~170 px from the centre and hides it beyond
  ~195 px.
- The board's power chip (SY6970) can be unstable when powered from USB
  without a battery; connect one for stable power.

## Credits

Inspired by the Siri AI animations in iOS 27. This project is not affiliated
with, endorsed by or sponsored by Apple Inc.; Siri is a trademark of Apple
Inc. No Apple code or assets are used: the animation is drawn from scratch.

[WillSuo-Github/Siri27SiriAnimation](https://github.com/WillSuo-Github/Siri27SiriAnimation)
served as a loose reference for the fluid dots (no code was used).

## License

[MIT](LICENSE)
