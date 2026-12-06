# Siri Orb for the LilyGO T-Display-S3 AMOLED 1.75"

An animated orb inspired by the iOS 27 Siri AI animations, running on the
round, glass-domed LilyGO T-Display-S3-AMOLED 1.75" ("Arc").

<p align="center">
  <img src="preview/siri-27/preview.webp" alt="Preview">
</p>

A dark glass orb with a milky lower half, crossed by light waves that carry
spectral fringes, followed by six fluid dots that circle, scatter through the
centre and melt into each other. It is drawn pixel by pixel in 24-bit colour
straight to the panel at 50–60 fps: no LVGL, no graphics library.

Everything runs locally on the board's ESP32-S3: every frame is computed in
real time on the device, with no network connection, no prerecorded video
and no companion app.

The repo also includes a second animation, [Siri 26](#siri-26): the classic
Siri orb of iOS 14 to 26.

## On the device

<p align="center">
  <a href="preview/siri-27/device.mp4">
    <img src="preview/siri-27/device.webp" alt="Siri 27 running on the board" width="480">
  </a>
</p>

## One cycle, frame by frame

![Frames across one cycle](preview/siri-27/contact-sheet.png)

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
pio run -t upload                # Siri 27 (the default)
pio run -e siri-26 -t upload     # or Siri 26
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

## Siri 26

<p align="center">
  <img src="preview/siri-26/preview.webp" alt="Siri 26 preview">
</p>

The classic Siri orb (iOS 14 to 26): translucent lobes of colour and two
thin curved blades of light spin and turn over around a bright white core,
inside a dark glass sphere. Where the lobes overlap, their light turns
whiter instead of mixing into a new colour. The motion is picked from the
random seed at boot and never repeats. It runs continuously at about 30 fps.

To flash it instead of Siri 27:

```bash
pio run -e siri-26 -t upload
```

```text
T-Display-S3-AMOLED 1.75 Arc - Siri 26
Display: 466 x 466, Siri 26, seed=..., rgb888, band=streamed
Siri orb running
Heartbeat: Siri 26 frames=926 fps=30.8 heap=206132 psram=7083083 cpu=240 MHz
```

![Siri 26 frames over 10 s](preview/siri-26/contact-sheet.png)

The look is set by constants at the top of
[`src/siri_26.cpp`](src/siri_26.cpp): the petal table (`kPetalStyles`:
colour, strength, shape, size, bend), `kMotionSpeed` (overall pace),
`kOrbScale` and `kDisplayBrightness`.

## Preview on your computer

`tools/host-preview/` compiles the real launcher and renderer for your
computer, with a fake display driver, and writes one full cycle as PPM frames:

```bash
./tools/host-preview/build.sh                  # Siri 27, frames in /tmp/siri-host-27/
./tools/host-preview/build.sh out/             # or in a directory of your choice
SIRI_VERSION=26 ./tools/host-preview/build.sh  # Siri 26, frames in /tmp/siri-host-26/
```

It needs a C++17 compiler (set `CXX` to choose one). The seed is fixed so
runs repeat; set `SIRI_SEED` to try another. To regenerate the images in
[`preview/siri-27/`](preview/siri-27/) and
[`preview/siri-26/`](preview/siri-26/) (needs Python 3 and Pillow):

```bash
pip install pillow
python3 tools/host-preview/make_previews.py      # both
python3 tools/host-preview/make_previews.py 26   # or one of them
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
  siri_27.cpp     the Siri 27 animation (pure pixel rendering, no Arduino calls)
  siri_26.cpp     the Siri 26 animation (likewise)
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
- Siri 26 redraws the whole orb every frame. It renders it in strips of 24
  rows and sends each strip to the panel in the background (DMA) while the
  next one renders, both cores again splitting each strip. Its light is
  computed on a half-resolution grid (the soft lobes on every fourth row)
  and interpolated; the glass comes from the static background.

## License

[MIT](LICENSE)
