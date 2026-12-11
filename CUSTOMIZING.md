# Customizing

Each animation's timing and look are set by constants near the top of its
source file. Change them and flash the animation again with
`pio run -e <animation> -t upload`.

## Rotation

All three animations can be turned on the panel, for example to fit a
stand. Set `SIRI_ROTATION` in [`platformio.ini`](platformio.ini) to `0`,
`90`, `180` or `270`, the clockwise turn in degrees, and flash again:

```ini
    -D SIRI_ROTATION=270
```

`0` is the animations' own orientation and `270` turns them 90° counter
clockwise. Rotation does not lower the frame rate. Each animation draws its
pixels straight into the turned position, so nothing is copied or turned
after rendering.

## Siri 27

Constants in [`src/siri_27.cpp`](src/siri_27.cpp):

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

## Siri 26

Constants in [`src/siri_26.cpp`](src/siri_26.cpp):

| Constant | Default | Meaning |
| --- | --- | --- |
| `kPetalStyles` | | The petal table: colour, strength, shape, size and bend of each petal. |
| `kMotionSpeed` | `0.78` | Overall pace of the motion. |
| `kOrbScale` | `190 / 180` | Orb size. |
| `kDisplayBrightness` | `255` | Panel brightness, 0–255. |

## Siri 6

Timing constants in [`src/siri_6.cpp`](src/siri_6.cpp), in milliseconds:

| Constant | Default | Meaning |
| --- | --- | --- |
| `kIdleMs` | `1000` | Idle before the button pulses. |
| `kMinListeningMs`, `kMaxListeningMs` | `2000`, `4000` | Range of the random listening time. |
| `kMinThinkingMs`, `kMaxThinkingMs` | `2000`, `6000` | Range of the random thinking time. |
| `kRingIntroMs` | `1000` | Time for the thinking ring to sweep in. |
| `kRingTurnMs` | `840` | Time for one turn of the thinking ring. |
| `kPauseMs` | `1000` | Rest before the next cycle. |
