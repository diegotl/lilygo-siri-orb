# Siri Orb for the LilyGO T-Display-S3 AMOLED 1.75"

Siri animations for the round, glass-domed LilyGO
T-Display-S3-AMOLED 1.75" ("Arc"):

| Animation | Inspired by |
| --- | --- |
| [Siri 27](#siri-27) (default) | The iOS 27 Siri AI animation |
| [Siri 26](#siri-26) | The classic Siri orb from iOS 14 to 26 |
| [Siri 6](#siri-6) | The iOS 6 microphone button |

Everything runs locally on the board's ESP32-S3. The device draws each frame
pixel by pixel in 24-bit colour, straight to the panel, without LVGL or a
graphics library. It needs no network connection, prerecorded video or
companion app.

## On the device

<p align="center">
  <a href="preview/siri-27/device.mp4">
    <img src="preview/siri-27/device.webp" alt="Siri 27 running on the board" width="260">
  </a>
  <a href="preview/siri-26/device.mp4">
    <img src="preview/siri-26/device.webp" alt="Siri 26 running on the board" width="260">
  </a>
  <a href="preview/siri-6/device.mp4">
    <img src="preview/siri-6/device.webp" alt="Siri 6 running on the board" width="260">
  </a>
</p>

<p align="center">Siri 27, Siri 26 and Siri 6 on the Arc, from left to right. Click any preview to watch the video.</p>

## Hardware

- **LilyGO T-Display-S3-AMOLED 1.75" V1.0** (H0175Y003AM panel, CO5300
  controller, 466 × 466, QSPI), with an ESP32-S3R8 (16 MB flash, 8 MB PSRAM).
- A USB-C cable.

This is the only board it has been tested on.

## Quick start

### Flash a prebuilt binary

Download a binary for the **LilyGO T-Display-S3-AMOLED 1.75"** from the
[v1.2.0 release](https://github.com/diegotl/lilygo-siri-orb/releases/tag/v1.2.0).

- [Siri 27](https://github.com/diegotl/lilygo-siri-orb/releases/download/v1.2.0/lilygo-arc-siri-27.bin)
- [Siri 26](https://github.com/diegotl/lilygo-siri-orb/releases/download/v1.2.0/lilygo-arc-siri-26.bin)
- [Siri 6](https://github.com/diegotl/lilygo-siri-orb/releases/download/v1.2.0/lilygo-arc-siri-6.bin)
- [SHA-256 checksums](https://github.com/diegotl/lilygo-siri-orb/releases/download/v1.2.0/SHA256SUMS)

Connect the Arc over USB and use [esptool 5](https://docs.espressif.com/projects/esptool/en/latest/esp32s3/)
to write the downloaded binary at `0x0`. Replace `PORT` with your serial
port and use the filename for the version you downloaded.

```bash
esptool --chip esp32s3 --port PORT --baud 115200 write-flash 0x0 lilygo-arc-siri-27.bin
```

The merged image replaces the existing firmware and clears settings stored
in NVS. A separate flash erase is unnecessary. If esptool cannot connect,
hold **BOOT** while plugging in the board, then release it and retry.

### Build and flash from source

Install [PlatformIO](https://platformio.org/install), connect the board
over USB, and clone the repository.

```bash
git clone https://github.com/diegotl/lilygo-siri-orb.git
cd lilygo-siri-orb
```

Run the upload command for the animation you want.

| Animation | Build and flash |
| --- | --- |
| Siri 27 (default) | `pio run -t upload` |
| Siri 26 | `pio run -e siri-26 -t upload` |
| Siri 6 | `pio run -e siri-6 -t upload` |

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
Heartbeat: Siri 27 frames=4082 fps=65.9 render=9.02ms push=6.14ms heap=67912 psram=6819227 cpu=240 MHz
```

A heartbeat is printed every 30 seconds. It reports the frame rate and
time spent rendering and pushing frames to the panel.

## Animations

### Siri 27

<img src="preview/siri-27/preview.webp" alt="Siri 27 preview" align="left" width="220" hspace="12">

A dark glass orb with a milky lower half, crossed by folding sheets of light with spectral fringes on their edges, followed by six fluid dots that circle, scatter through the centre and melt into each other. It runs at 50–60 fps.

<br clear="left">

Each cycle runs for 18 seconds by default. See [Customizing Siri 27](#customizing-siri-27)
to adjust the phase durations.

| Time | What you see |
| --- | --- |
| 0–4 s | A flash, then the waves open and roll as one thin ribbon (idle) |
| 4–8 s | The ribbon opens into crossing, folding sheets that swell in speaking bursts |
| 8–10 s | Back to the idle ribbon, which then fades out |
| 10–17 s | The fluid dots: a ring of six that spins and pulses; every 5 s three of them fly through the centre and merge with the dots opposite |
| 17–18 s | The plain glass, then the next cycle starts |

The waves follow a screen recording of the iOS 27 Siri animation: three
contours travel right to left and meet at the glass on both sides, and the
two translucent sheets between them are lit from one edge, brighten where
they fold thin and split into blue and orange along their edges. In idle the
contours stay nearly in step; speaking spreads them so the sheets cross.
Speaking is timed and needs no microphone. The waves run at roughly 58 fps
while idle and 52 fps while speaking. The heartbeat also includes the dots
and pause, which are faster to render.

The waves are procedural: their heights, speeds and shapes are computed on
the fly from a random seed picked at boot, smoothly blended between random
targets, with nothing stored or prerecorded. The motion continues from one
cycle to the next, so no two cycles look the same.

#### Customizing Siri 27

The animation durations and the main look are constants at the top of
[`src/siri_27.cpp`](src/siri_27.cpp). Change them and run
`pio run -t upload` again:

| Constant | Default | Meaning |
| --- | --- | --- |
| `kIdleSeconds` | `4.0` | Idle waves at the start, including their opening. `0` starts speaking. |
| `kSpeakingSeconds` | `4.0` | Simulated speaking after the first idle. `0` skips it. |
| `kIdleAfterSeconds` | `2.0` | Idle again after speaking, ending with the fade-out. |
| `kDotsSeconds` | `7.0` | How long the dots show after the waves. `0` skips them. |
| `kPauseSeconds` | `1.0` | Rest on the plain glass before the next cycle. |
| `kRepeatSameMotion` | `false` | `true` replays the same wave motion every cycle. |
| `kOrbScale` | `1.0` | Orb size. The dome hides everything beyond ~195 px from the centre, so the default lets the dome's edge frame the orb. |
| `kDisplayBrightness` | `255` | Panel brightness, 0–255. |

The waves play for the sum of the three wave durations; set all three to `0`
to keep idle waves running forever (no dots).

The dots section further down (`kDots*`, `kDot*`) controls their ring size,
spin, pulse, scatter timing and glow.

### Siri 26

<img src="preview/siri-26/preview.webp" alt="Siri 26 preview" align="left" width="220" hspace="12">

The classic Siri orb (iOS 14 to 26) has translucent sheets of colour that narrow and brighten along one side as they turn. Two curved blades carry colour out from the white core. The glass is a dim teal haze, tinted by the petals that point toward each part of it and lit by a thin rim line, with colours matched to a screen recording of the real orb. The 380 px glass sphere fills most of the Arc's visible width. The renderer fits each petal's projected outline inside the rim so that the tips stay clear of the dome's compressed outer edge. The orb runs continuously with motion seeded at boot. The optimized renderer measured 31.7 fps in its first 30 seconds on the Arc.

<br clear="left">

```text
T-Display-S3-AMOLED 1.75 Arc - Siri 26
Display: 466 x 466, Siri 26, seed=..., rgb888, band=streamed
Siri orb running
Heartbeat: Siri 26 frames=952 fps=31.7 render=31.48ms push=0.00ms heap=194988 psram=7083083 cpu=240 MHz
```

Siri 26 sends each strip while the next one renders, so its transfer is part
of `render` and `push` stays at 0.

The look is set by constants at the top of
[`src/siri_26.cpp`](src/siri_26.cpp): the petal table (`kPetalStyles`:
colour, strength, shape, size, bend), `kMotionSpeed` (overall pace),
`kOrbScale` and `kDisplayBrightness`. Flash it with
`pio run -e siri-26 -t upload`.

### Siri 6

<img src="preview/siri-6/preview.webp" alt="Siri 6 microphone button listening, thinking, and flashing" align="left" width="220" hspace="12">

The iOS 6 microphone button fills the Arc’s visible circle. It pulses twice, then listens for a randomly chosen two to four seconds. The purple meter hovers around halfway during simulated speech, sometimes filling completely on an accent or emptying during a pause.

Thinking lasts two to six seconds. The ring sweeps in over the first second, then completes a turn every 0.84 seconds. A final 36° turn leads into a white flash with a violet halo below the rim. The flash fades to idle before the next cycle.

<br clear="left">

PlatformIO embeds the bundled [atlas](assets/siri6/atlas.bin) using the
matching [header](assets/siri6/atlas.h). The atlas is 3.30 MiB and contains
the base image, 26 fill keyframes, the thinking-ring profiles, and the
completion flash. The renderer composes at the panel’s native 466 × 466
resolution and sends only the part of each strip that covers the animation.

The timing constants are at the top of [`src/siri_6.cpp`](src/siri_6.cpp).
Flash it with `pio run -e siri-6 -t upload`.

## Preview on your computer

`tools/host-preview/` compiles the real launcher and renderer for your
computer, with a fake display driver, and writes PPM frames at 60 fps for
Siri 27 and Siri 6, and 30 fps for Siri 26:

```bash
./tools/host-preview/build.sh                   # Siri 27, frames in /tmp/siri-host-27/
./tools/host-preview/build.sh out/              # or in a directory of your choice
SIRI_VERSION=26 ./tools/host-preview/build.sh   # Siri 26, frames in /tmp/siri-host-26/
SIRI_VERSION=6 ./tools/host-preview/build.sh    # Siri 6, two cycles
```

It needs a C++17 compiler (set `CXX` to choose one). The seed is fixed so
runs repeat; set `SIRI_SEED` to try another. For Siri 6, the preview shows
two consecutive cycles, and `SIRI6_CONTENT_CROSSFADE_SECONDS=0.25f` enables
optional level smoothing.

To regenerate the images in
[`preview/siri-27/`](preview/siri-27/),
[`preview/siri-26/`](preview/siri-26/) and
[`preview/siri-6/`](preview/siri-6/) (needs Python 3 and Pillow):

```bash
pip install pillow
python3 tools/host-preview/make_previews.py        # Siri 27 and 26
python3 tools/host-preview/make_previews.py 26     # one of them
python3 tools/host-preview/make_previews.py 6      # Siri 6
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
  siri_6.cpp      the native 466 px Siri 6 animation
  co5300.cpp      CO5300 QSPI driver on top of ESP-IDF's spi_master
tools/host-preview/
  build.sh, host_main.cpp, ...   desktop preview
```

- The panel runs in 24-bit colour. In 16-bit colour, the dark greys of the
  glass showed visible dither dots on the AMOLED.
- Siri 27 and Siri 26 render on both CPU cores: a worker task on the second
  core draws part of each frame while the main loop draws the rest.

**Siri 27**

- The static glass is drawn once into a full-screen buffer in PSRAM and sent
  to the panel at startup. Each frame, only the band around the waves is
  redrawn, in internal RAM, and pushed to the panel, along with small patches
  for the glow along the lower rim. The dots redraw only the area they cover.
- The worker core draws the left half of each frame and the main loop the
  right half.
- The wave light is computed every 4th pixel column and interpolated in
  between; every pixel is still written. Sine lookups use a table, and the
  wave phase is kept wrapped to avoid slowdowns over time.

**Siri 26**

- The whole orb is redrawn every frame, in strips of 24 rows. Each strip is
  sent to the panel in the background (DMA) while the next one renders.
- Both cores split each strip; each strip's split moves every frame toward
  the core that finished first, so neither waits long for the other.
- The light is computed on a half-resolution grid (the soft lobes on every
  fourth row) and interpolated. The renderer precomputes each row's lit span
  and limits petal blending to the part of the row the petals can reach.
- The glass comes from the static background. The per-pixel render path runs
  from internal RAM (IRAM) rather than through the flash cache.

**Siri 6**

- Frames are composed from the embedded atlas (see [Siri 6](#siri-6)) at the
  native 466 × 466 resolution, sending only the part of each strip that
  covers the animation.

## License

[MIT](LICENSE)
