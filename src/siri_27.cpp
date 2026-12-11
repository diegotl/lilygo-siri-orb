// Siri 27 renderer, matching the Siri (iOS 27) animations: glass orb with
// dispersed light waves, followed by the fluid dots.
// Pure RGB888 rendering: build() fills the static frame, render() writes the
// animated band. No Arduino/display calls live in this file.

// The Arduino core builds with -Os; this renderer's float loops run
// noticeably faster at -O2 on the ESP32-S3.
#ifdef __XTENSA__
#pragma GCC optimize("O2")
#endif

#include <cstdint>
#include <cstddef>
#include <math.h>
#include <string.h>
#include <stdlib.h>

#include <esp_heap_caps.h>

#ifdef __XTENSA__
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#endif

#include "pin_config.h"
#include "siri_scene.h"

namespace siri27 {

inline int iabs(int value) { return value < 0 ? -value : value; }

constexpr int W = LCD_WIDTH;
constexpr int H = LCD_HEIGHT;

constexpr float kPi = 3.14159265358979f;
constexpr float kTau = kPi * 2.0f;
// The Arc's domed glass hides everything beyond ~195 px from the centre when
// viewed straight on and squeezes the zone from ~170 px outward (measured
// from a photo of a calibration grid). kOrbScale sizes the orb and the pixel
// sizes below with it: 0.79 puts the glass rim (~177 px) inside the visible
// edge; 0.95 (rim at ~212 px) and 1.0 (chosen by eye on the device, rim at
// ~224 px) let the dome's own edge frame the orb.
constexpr float kOrbScale = 1.0f;
// Panel brightness, 0..255 (hardware dimming of the whole panel, set once
// by the launcher's startup ramp).
constexpr int kDisplayBrightness = 255;
constexpr float kDiameter = 0.96f * W * kOrbScale;
constexpr float kOrbRadius = kDiameter * 0.5f;
constexpr float kOrbCx = W * 0.5f;
constexpr float kOrbCy = H * 0.5f;
constexpr float kOrbX = (W - kDiameter) * 0.5f;
constexpr float kOrbY = (H - kDiameter) * 0.5f;
constexpr float kSeamY = kOrbY + kDiameter * 0.51f;

// Run cycle: each run starts with a flash and the waves opening, the waves
// play, then close, the fluid dots show (see the dots section below), and the
// orb rests on its glass before the next run.
// Seconds from the start of a run unless noted.
constexpr float kFlashSeconds = 0.20f;  // flash rise at the start of a run
constexpr float kFlashLevel = 0.86f;    // flash peak (fades as waves open)
constexpr float kOpenStart = 0.12f;     // waves start opening
constexpr float kOpenDuration = 0.70f;  // ...and are fully open after this
// The waves play idle, then speaking, then idle again; the run ends with the
// second idle (its last kCloseSeconds fade the waves out). All three 0 keeps
// the waves running forever (idle, no dots).
constexpr float kIdleSeconds = 4.0f;       // idle at the start (with the opening)
constexpr float kSpeakingSeconds = 4.0f;   // simulated speech; 0 = none
constexpr float kIdleAfterSeconds = 2.0f;  // idle again before the waves close
constexpr float kSpeakingBlendSeconds = 0.25f;  // idle <-> speaking blend
static_assert(kIdleSeconds >= 0.0f && kSpeakingSeconds >= 0.0f
                  && kIdleAfterSeconds >= 0.0f,
              "Wave durations must be nonnegative");
constexpr float kRunSeconds = kIdleSeconds + kSpeakingSeconds + kIdleAfterSeconds;
constexpr float kCloseSeconds = 0.60f;  // fade-out at the end of the run
constexpr float kDotsSeconds = 7.0f;    // fluid dots after the waves; 0 = none
constexpr float kPauseSeconds = 1.0f;   // rest between runs (glass only)
// false: the wave motion carries on across runs, so every run differs.
// true: every run replays the same motion from the start.
constexpr bool kRepeatSameMotion = false;
constexpr int kBandTop = 168;
constexpr int kBandBottom = 306;
constexpr int kBandHeight = kBandBottom - kBandTop;
constexpr int kOrbLimit2 =
    static_cast<int>((kOrbRadius - 2.5f) * (kOrbRadius - 2.5f));
constexpr int kSineSize = 1024;
constexpr float kSineScale = static_cast<float>(kSineSize) / kTau;

// ---------------------------------------------------------------------------
// Waves: the iOS 27 Siri AI look
//
// A dark glass orb with a milky lower half and a bright water line at the
// equator. Light inside the orb is two translucent sheets between three
// contours that travel right to left and meet at the glass on both sides
// (modelled on a screen recording of the iOS 27 Siri animation). The sheets
// cross and fold, are lit from one edge, brighten where they fold thin and
// split into blue and orange along their edges. Idle keeps the contours
// nearly in step (one thin ribbon rolling as a whole); speaking spreads them
// and swells them in bursts. A soft haze surrounds the sheets. Three slower
// waves (below) drive the glass edge's spectral flare and lower-rim glow.
// ---------------------------------------------------------------------------

constexpr int kWaveCount = 3;
constexpr int kFringeSteps = 5;
constexpr float kMaxWavePx = 46.0f * kOrbScale;

// Sheets: the contours meet at +-kSheetHalfSpan from the centre and the light
// fades out toward there; about one wavelength spans the waves.
constexpr float kSheetHalfSpan = 216.0f * kOrbScale;
constexpr float kSheetLightSpan = 150.0f * kOrbScale;
constexpr float kWavelength = 680.0f * kOrbScale;
constexpr float kRollSeconds = 1.3f;  // travel period
constexpr int kContours = 3;
constexpr float kIdleAmplitude = 24.0f;       // px
constexpr float kSpeakAmplitude = 20.0f;      // px, plus the swell part
constexpr float kSpeakSwellAmplitude = 14.0f;
constexpr float kSpeakRoll = 13.0f;           // px, shared roll
// Contours ease in before they come this far from the centre line, so the
// waves and most of their haze stay inside the band.
constexpr float kContourRoom = 44.0f * kOrbScale;
// Edge dispersion: colour split (px) per unit of contour slope, and its cap.
constexpr float kDispersion = 3.0f * kOrbScale;
constexpr float kMaxDispersion = 1.7f * kOrbScale;
// Sheet light (x its colour): everywhere, toward its lit edge, and when
// folded thin; the contour lines.
constexpr float kSheetBase = 0.30f;
constexpr float kSheetLit = 0.85f;
constexpr float kSheetFold = 0.45f;
constexpr float kLineGain = 90.0f;
constexpr float kLineWidth = 2.0f * kOrbScale;  // half-width, px
constexpr float kSheetSoft = 1.8f * kOrbScale;  // edge half-width, px
constexpr int kRimInner = static_cast<int>(20.0f * kOrbScale + 0.5f);
constexpr int kRimOuter = 2;
constexpr int kFlareSteps = 33;

// Refracted light along the lower glass edge, scaled by wave height.
constexpr int kGlowInner = static_cast<int>(26.0f * kOrbScale + 0.5f);
constexpr int kGlowOuter = 3;
constexpr int kGlowColors = 33;
constexpr float kGlowPeak = 255.0f;
constexpr int kPatchSlab = 8;
constexpr int kMaxPatches = 48;
constexpr int kPatchPoolPx = 24576;
constexpr int kColumns = W;  // one column per pixel
// Light is computed every kComputeStep pixel columns and linearly
// interpolated in between (the waves change slowly across x); every pixel is
// still written. 1, 2 or 4.
constexpr int kComputeShift = 2;
constexpr int kComputeStep = 1 << kComputeShift;
// Haze reach (px) and the falloff length used for the haze.
constexpr int kHazeRows = static_cast<int>(32.0f * kOrbScale + 0.5f);
constexpr float kFalloffLength = 18.0f * kOrbScale;

// Pixels are RGB888, 3 bytes (R, G, B) each, as the panel takes them in
// 24-bit mode; RGB565 left visible dither dots in the dark greys.
constexpr int kBpp = 3;
uint8_t *background_buffer = nullptr;
uint8_t *band_buffer = nullptr;

constexpr int kRotation = siri::kRotation;

// The band and patches go to the panel turned by SIRI_ROTATION
// (siri_scene.h): pixels are written straight to their turned place, so the
// only change from the upright picture is the step between writes. The
// background stays upright. At rotation 0 every step below is the plain
// kBpp / W * kBpp, as compile-time constants.
constexpr siri::TurnLayout kBandLayout = siri::turnLayout(W, kBandHeight);
constexpr ptrdiff_t kBandPx = kBandLayout.pixel;  // to the next x
constexpr ptrdiff_t kBandRow = kBandLayout.row;   // to the next band row
// Pixel x of band row y is at bandRow(y) + x * kBandPx.
inline uint8_t *bandRow(int y) {
    return band_buffer + kBandLayout.origin + y * kBandRow;
}

// A row of a turned w x h rectangle whose left column is x0: pixel x of
// the row (screen column) is at base + x * step.
struct TurnedRow {
    uint8_t *base;
    ptrdiff_t step;
};
inline TurnedRow turnedRow(uint8_t *buffer, int x0, int w, int h, int r) {
    const siri::TurnLayout l = siri::turnLayout(w, h);
    const ptrdiff_t step = kRotation == 0 ? kBpp : l.pixel;
    return TurnedRow{buffer + l.origin + r * l.row - x0 * step, step};
}

// Fills a turned w x h rectangle at (x, y) with the background under it.
void copyBackgroundTurned(uint8_t *buffer, int x, int y, int w, int h) {
    for (int r = 0; r < h; ++r) {
        const uint8_t *bg = background_buffer
                            + (static_cast<size_t>(y + r) * W + x) * kBpp;
        if (kRotation == 0) {
            memcpy(buffer + static_cast<size_t>(r) * w * kBpp, bg,
                   static_cast<size_t>(w) * kBpp);
            continue;
        }
        const TurnedRow row = turnedRow(buffer, 0, w, h, r);
        for (int c = 0; c < w; ++c) {
            memcpy(row.base + c * row.step, bg + c * kBpp, kBpp);
        }
    }
}

uint32_t random_seed = 0;
uint32_t total_frames = 0;

float sine_lut[kSineSize + 1];
float envelope_lut[W];
float haze_x_lut[W];
// Indexed by distance from the centre column (sheetIndex); the waves are
// symmetric, and full-width tables would cost internal RAM the panel
// driver's DMA bounce buffer needs.
constexpr int kHalfW = W / 2 + 1;
float sheet_env_lut[kHalfW];    // contour envelope, 1 at the centre, 0 at the ends
float sheet_light_lut[kHalfW];  // light across the waves
inline int sheetIndex(int x) {
    const int d = x - W / 2;
    return d >= 0 ? d : -1 - d;
}
uint8_t flash_x_lut[W];
// Haze/caustic falloff per pixel of distance (plus one guard entry for
// interpolation).
float falloff_lut[kHazeRows + 2];
float row_window_lut[kBandHeight];
int16_t rim_dx_lut[kBandHeight];
uint8_t rim_flare_lut[2][kFlareSteps][kBpp];

float glow_weight_lut[kGlowOuter + kGlowInner + 2];
uint8_t glow_color_index_lut[W];
int16_t glow_span_first[H];
int16_t glow_span_last[H];
constexpr int kRimSpan = kGlowInner + 3 + kGlowOuter + 1;
// Static glow weights (0..255): rim pixels of each band row/side, indexed by
// offset from the rim, and every patch pixel (parallel to patch_pool).
uint8_t rim_glow_weight[kBandHeight][2][kRimSpan];
uint8_t rim_flare_radial[kRimSpan];
// Screen columns the rim pass covers on each side (left, right).
constexpr int kRimColumns = 64;
int rim_col_first[2];
int rim_col_last[2];
int glow_r[kGlowColors];
int glow_g[kGlowColors];
int glow_b[kGlowColors];
bool glow_active = false;

siri::Patch patch_list[kMaxPatches];
int patch_count = 0;
// Patches [0, patch_split) are refreshed on the helper core, the rest here
// (about half the pixels each).
int patch_split = 0;
// Allocated in buildScene(), after the launcher's band buffer: as a static
// array it would shrink the internal-SRAM block the band needs.
uint8_t *patch_pool = nullptr;
uint8_t patch_weight[kPatchPoolPx];
bool patches_changed = false;
// Glow colors the patches were last rendered with.
int patch_glow_r[kGlowColors];
int patch_glow_g[kGlowColors];
int patch_glow_b[kGlowColors];
bool patch_glow_active = false;
// Whether the rim pass changed each band row last frame.
bool rim_row_touched[2][kBandHeight];

// Rows of each pixel column that lie inside the orb, and the rows that were
// lit last frame (rows outside both still hold the static background).
int16_t orb_row_first[kColumns];
int16_t orb_row_last[kColumns];
int16_t lit_row_first[kColumns];
int16_t lit_row_last[kColumns];

// Per-column light, one entry per band row. The column pass runs on both
// cores, each with its own set.
struct Accum {
    // Final light per row as 8-bit r/g/b in 10-bit fields (r << 20 | g << 10
    // | b), zero where it is too faint to show; interpolates with one
    // multiply-add per field group.
    uint32_t packed[kBandHeight];
    int first = 0;
    int last = -1;
};
Accum accums[2][2];  // [core][ping-pong]
// Per-core scratch light of the sheet rows of the column being computed
// (r, g, b per band row; only the rows in use are cleared and read).
float sheet_light_rows[2][3][kBandHeight];

struct Rgb {
    float r;
    float g;
    float b;
};

inline float clampf(float value, float low, float high) {
    if (value < low) {
        return low;
    }
    if (value > high) {
        return high;
    }
    return value;
}

// fminf/fmaxf compile to libm calls on Xtensa; these stay inline.
inline float minf(float a, float b) { return a < b ? a : b; }
inline float maxf(float a, float b) { return a > b ? a : b; }

inline float lerpf(float from, float to, float t) {
    return from + (to - from) * t;
}

inline float smoothstepf(float t) {
    t = clampf(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline float fastSin(float value) {
    const float scaled = value * kSineScale;
    const int index = static_cast<int>(scaled) & (kSineSize - 1);
    const float fraction = scaled - static_cast<int>(scaled);
    return sine_lut[index] + (sine_lut[index + 1] - sine_lut[index]) * fraction;
}

inline float easef(float t) { return smoothstepf(t); }

inline Rgb operator*(const Rgb &a, float scale) {
    return Rgb{a.r * scale, a.g * scale, a.b * scale};
}

inline Rgb lerpRgb(const Rgb &from, const Rgb &to, float t) {
    return Rgb{
        lerpf(from.r, to.r, t),
        lerpf(from.g, to.g, t),
        lerpf(from.b, to.b, t),
    };
}

Rgb hsvToRgb(float hue, float saturation, float value) {
    hue -= floorf(hue);
    const float h = hue * 6.0f;
    const int sector = static_cast<int>(h) % 6;
    const float f = h - floorf(h);

    const float p = value * (1.0f - saturation);
    const float q = value * (1.0f - saturation * f);
    const float t = value * (1.0f - saturation * (1.0f - f));

    Rgb result;
    switch (sector) {
    case 0:
        result = Rgb{value, t, p};
        break;
    case 1:
        result = Rgb{q, value, p};
        break;
    case 2:
        result = Rgb{p, value, t};
        break;
    case 3:
        result = Rgb{p, q, value};
        break;
    case 4:
        result = Rgb{t, p, value};
        break;
    default:
        result = Rgb{value, p, q};
        break;
    }

    return result * 255.0f;
}

uint32_t hash32(uint32_t value) {
    value ^= value >> 16;
    value *= 0x7feb352dU;
    value ^= value >> 15;
    value *= 0x846ca68bU;
    value ^= value >> 16;
    return value;
}

float randomKeyframe(int lane, uint32_t step) {
    const uint32_t mixed = random_seed
                           ^ (static_cast<uint32_t>(lane) * 0xD1B54A32U)
                           ^ (step * 0x9E3779B9U);
    return static_cast<float>(hash32(mixed) >> 8) * (1.0f / 16777216.0f);
}

float sampleValue(float time, int lane, float interval) {
    const float position = time / interval + static_cast<float>(lane) * 0.37f;
    const uint32_t step = static_cast<uint32_t>(position);
    const float fraction = position - static_cast<float>(step);
    const float from = randomKeyframe(lane, step);
    const float to = randomKeyframe(lane, step + 1);
    return lerpf(from, to, easef(fraction));
}

inline uint8_t toByte(float value) {
    return static_cast<uint8_t>(clampf(value, 0.0f, 255.0f) + 0.5f);
}

inline void storeRgb(uint8_t *out, const Rgb &color) {
    out[0] = toByte(color.r);
    out[1] = toByte(color.g);
    out[2] = toByte(color.b);
}

// Ordered dither of the static background to 8 bits per channel: each
// channel is floored after adding the same 8x8 Bayer threshold, so it moves
// by at most one level and dark gradients show no contour steps.
void storeRgbDithered(uint8_t *out, const Rgb &color, int x, int y) {
    static const uint8_t kBayer8[8][8] = {
        {0, 32, 8, 40, 2, 34, 10, 42},  {48, 16, 56, 24, 50, 18, 58, 26},
        {12, 44, 4, 36, 14, 46, 6, 38}, {60, 28, 52, 20, 62, 30, 54, 22},
        {3, 35, 11, 43, 1, 33, 9, 41},  {51, 19, 59, 27, 49, 17, 57, 25},
        {15, 47, 7, 39, 13, 45, 5, 37}, {63, 31, 55, 23, 61, 29, 53, 21},
    };
    const float t = (kBayer8[y & 7][x & 7] + 0.5f) / 64.0f;
    const float channels[3] = {color.r, color.g, color.b};
    for (int i = 0; i < 3; ++i) {
        const int v = static_cast<int>(clampf(channels[i], 0.0f, 255.0f) + t);
        out[i] = static_cast<uint8_t>(v > 255 ? 255 : v);
    }
}

inline void copyPx(uint8_t *out, const uint8_t *in) {
    out[0] = in[0];
    out[1] = in[1];
    out[2] = in[2];
}

// out = base + light, saturating per channel (out may alias base).
inline void addPx(uint8_t *out, const uint8_t *base, int red, int green,
                  int blue) {
    const int r = base[0] + red;
    const int g = base[1] + green;
    const int b = base[2] + blue;
    out[0] = static_cast<uint8_t>(r > 255 ? 255 : r);
    out[1] = static_cast<uint8_t>(g > 255 ? 255 : g);
    out[2] = static_cast<uint8_t>(b > 255 ? 255 : b);
}

// px moved toward target by fraction / 256 (in place).
inline void lerpPx(uint8_t *px, const uint8_t *target, int fraction) {
    for (int i = 0; i < 3; ++i) {
        px[i] = static_cast<uint8_t>(
            (px[i] * (256 - fraction) + target[i] * fraction) >> 8);
    }
}

struct FringePalette {
    float r[kFringeSteps];
    float g[kFringeSteps];
    float b[kFringeSteps];
};

// One palette per wave; index 0 sits on the edge, higher indices further out.
FringePalette fringe_palettes[kWaveCount];

const Rgb kHazeLight = {235.0f, 232.0f, 226.0f};

// Highlight roll-off: light above kKnee eases toward 255 instead of
// clipping, so bright sheets keep soft edges (and interpolate smoothly
// between computed columns) and overlaps bloom rather than flatten.
constexpr float kKnee = 170.0f;
// The roll-off as a byte table over whole light levels 0..1023 (1 KB).
constexpr int kRollOffSize = 1024;
uint8_t roll_off_lut[kRollOffSize];

void buildLuts() {
    for (int i = 0; i <= kSineSize; ++i) {
        sine_lut[i] =
            sinf(kTau * static_cast<float>(i) / static_cast<float>(kSineSize));
    }

    for (int x = 0; x < W; ++x) {
        const float progress = clampf(
            (static_cast<float>(x) + 1.0f - kOrbX) / kDiameter, 0.0f, 1.0f);
        const float arc = sinf(kPi * progress);
        envelope_lut[x] = powf(arc, 1.25f);
        haze_x_lut[x] = powf(arc, 2.0f);
        if (x >= W / 2) {
            const float dx = fabsf(static_cast<float>(x) + 0.5f - kOrbCx);
            const float along = minf(dx / kSheetHalfSpan, 1.0f);
            sheet_env_lut[sheetIndex(x)] =
                powf(maxf(0.0f, cosf(along * kPi * 0.5f)), 1.5f);
            const float spread = dx / kSheetLightSpan;
            sheet_light_lut[sheetIndex(x)] = expf(-spread * spread * spread);
        }
        flash_x_lut[x] = static_cast<uint8_t>(
            255.0f * expf(-powf((progress - 0.5f) / 0.22f, 2.0f)));
    }

    for (int i = 0; i < kRollOffSize; ++i) {
        constexpr float kRoom = 255.0f - kKnee;
        const float light = static_cast<float>(i);
        const float over = light - kKnee;
        const float rolled =
            over <= 0.0f ? light
                         : (over >= 2.0f * kRoom
                                ? 255.0f
                                : kKnee + over - over * over * (0.25f / kRoom));
        roll_off_lut[i] = static_cast<uint8_t>(minf(rolled, 255.0f));
    }

    for (int d = 0; d <= kHazeRows + 1; ++d) {
        const float t = minf(static_cast<float>(d) / kHazeRows, 1.0f);
        falloff_lut[d] = expf(-static_cast<float>(d) / kFalloffLength)
                         * (1.0f - smoothstepf(t));
    }

    for (int column = 0; column < kColumns; ++column) {
        // Doubled coordinates of the pixel centre relative to the orb centre.
        const int cx = column * 2 + 1 - W;
        int first = kBandHeight;
        int last = -1;
        for (int row = 0; row < kBandHeight; ++row) {
            const int cy = (kBandTop + row) * 2 + 1 - H;
            if (cx * cx + cy * cy <= 4 * kOrbLimit2) {
                first = row < first ? row : first;
                last = row;
            }
        }
        orb_row_first[column] = static_cast<int16_t>(first);
        orb_row_last[column] = static_cast<int16_t>(last);
        lit_row_first[column] = static_cast<int16_t>(kBandHeight);
        lit_row_last[column] = -1;
    }

    for (int row = 0; row < kBandHeight; ++row) {
        const float py = static_cast<float>(kBandTop + row) + 0.5f;
        // Fade additive light to zero before the band buffer edges so the
        // band never shows a seam against the static frame.
        const float top = (py - kBandTop) / 14.0f;
        const float bottom = (kBandBottom - py) / 14.0f;
        row_window_lut[row] = smoothstepf(minf(top, bottom));
    }

    const float hues[kWaveCount][kFringeSteps] = {
        {0.48f, 0.53f, 0.58f, 0.64f, 0.72f},  // cool: cyan -> blue -> violet
        {0.15f, 0.11f, 0.07f, 0.03f, 0.97f},  // warm: yellow -> orange -> red
        {0.12f, 0.24f, 0.40f, 0.55f, 0.66f},  // rainbow: yellow -> blue
    };
    const float levels[kFringeSteps] = {0.95f, 0.88f, 0.70f, 0.42f, 0.0f};
    for (int wave = 0; wave < kWaveCount; ++wave) {
        for (int step = 0; step < kFringeSteps; ++step) {
            const Rgb color = hsvToRgb(hues[wave][step], 0.85f, levels[step]);
            fringe_palettes[wave].r[step] = color.r;
            fringe_palettes[wave].g[step] = color.g;
            fringe_palettes[wave].b[step] = color.b;
        }
    }

    for (int y = 0; y < kBandHeight; ++y) {
        const float screen_y = static_cast<float>(kBandTop + y) + 0.5f;
        const float dy = screen_y - kOrbCy;
        const float dx2 = kOrbRadius * kOrbRadius - dy * dy;
        rim_dx_lut[y] = dx2 > 0.0f ? static_cast<int16_t>(lroundf(sqrtf(dx2)))
                                   : static_cast<int16_t>(0);
    }

    // Equator flare: dispersion along the glass edge, warm above / cool
    // below on the left, mirrored on the right. Indexed by the position
    // within the flare (top to bottom), whose height follows the waves.
    for (int step = 0; step < kFlareSteps; ++step) {
        const float along =
            static_cast<float>(step) / static_cast<float>(kFlareSteps - 1);
        // White at the water line, orange toward one end and blue toward
        // the other (no green midpoint).
        const Rgb rim_white = Rgb{240.0f, 242.0f, 248.0f};
        const Rgb warm = hsvToRgb(0.07f, 0.80f, 1.0f);
        const Rgb cool = hsvToRgb(0.58f, 0.75f, 1.0f);
        const float edge = fabsf(along - 0.5f) * 2.0f;
        const Rgb upper_left = lerpRgb(rim_white, warm, edge * 0.85f);
        const Rgb lower_left = lerpRgb(rim_white, cool, edge * 0.85f);
        storeRgb(rim_flare_lut[0][step],
                 along < 0.5f ? upper_left : lower_left);
        storeRgb(rim_flare_lut[1][step],
                 along < 0.5f ? lower_left : upper_left);
    }

    // Lower-edge glow: weight by distance from the rim (negative = outside),
    // color index by horizontal position along the lower arc.
    for (int i = 0; i <= kGlowOuter + kGlowInner + 1; ++i) {
        const float d = static_cast<float>(i - kGlowOuter);
        float weight;
        if (d < 0.0f) {
            weight = 1.0f + d / kGlowOuter;
            weight *= weight;
        } else {
            weight = expf(-d / 10.0f) * (1.0f - smoothstepf(d / kGlowInner));
        }
        glow_weight_lut[i] = maxf(weight, 0.0f);
    }
    for (int x = 0; x < W; ++x) {
        const float along = clampf(
            (static_cast<float>(x) + 0.5f - kOrbX) / kDiameter, 0.0f, 1.0f);
        glow_color_index_lut[x] =
            static_cast<uint8_t>(along * (kGlowColors - 1) + 0.5f);
    }
    const float outer_r = kOrbRadius + kGlowOuter;
    const float inner_r = kOrbRadius - kGlowInner;
    for (int y = 0; y < H; ++y) {
        const float dy = static_cast<float>(y) + 0.5f - kOrbCy;
        if (fabsf(dy) >= outer_r) {
            glow_span_first[y] = 0;
            glow_span_last[y] = -1;
            continue;
        }
        const float first = kOrbCx - sqrtf(outer_r * outer_r - dy * dy);
        const float last = fabsf(dy) < inner_r
                               ? kOrbCx - sqrtf(inner_r * inner_r - dy * dy)
                               : kOrbCx;
        glow_span_first[y] = static_cast<int16_t>(maxf(first - 0.5f, 0.0f));
        glow_span_last[y] = static_cast<int16_t>(last + 0.5f);
    }
}

// Static glow weight (0..1) at screen pixel (x, y), from its distance to
// the rim. Build time only.
float glowWeight(int x, int y) {
    const float dx = static_cast<float>(x) + 0.5f - kOrbCx;
    const float dy = static_cast<float>(y) + 0.5f - kOrbCy;
    const float d = kOrbRadius - sqrtf(dx * dx + dy * dy);
    const float position = d + static_cast<float>(kGlowOuter);
    if (position <= 0.0f
        || position >= static_cast<float>(kGlowOuter + kGlowInner)) {
        return 0.0f;
    }
    const int index = static_cast<int>(position);
    const float fraction = position - static_cast<float>(index);
    return glow_weight_lut[index]
           + (glow_weight_lut[index + 1] - glow_weight_lut[index]) * fraction;
}

inline uint8_t toWeight8(float weight) {
    return static_cast<uint8_t>(clampf(weight, 0.0f, 1.0f) * 255.0f + 0.5f);
}

// Adds the glow color for column x at an 8-bit weight: out = base + glow.
inline void glowApply(uint8_t *out, const uint8_t *base, int x, int weight) {
    const int c = glow_color_index_lut[x];
    addPx(out, base, (glow_r[c] * weight) >> 8, (glow_g[c] * weight) >> 8,
          (glow_b[c] * weight) >> 8);
}

void buildRimWeights() {
    for (int offset = 0; offset < kRimSpan; ++offset) {
        const int o = offset - (kGlowInner + 3);  // <0 inside, >0 outside
        float radial = 0.0f;
        if (o >= -kRimInner && o <= 0) {
            radial = 1.0f + static_cast<float>(o) / (kRimInner + 1);
            radial *= radial;
        } else if (o > 0 && o <= kRimOuter) {
            radial = 1.0f - static_cast<float>(o) / (kRimOuter + 1);
        }
        rim_flare_radial[offset] = toWeight8(radial);
    }

    for (int side = 0; side < 2; ++side) {
        int first = W;
        int last = -1;
        for (int y = 0; y < kBandHeight; ++y) {
            const int rim_dx = rim_dx_lut[y];
            if (rim_dx <= 0) {
                continue;
            }
            const int rim_x =
                static_cast<int>(kOrbCx) + (side ? rim_dx : -rim_dx);
            const int a = side ? rim_x - (kGlowInner + 3) : rim_x - kGlowOuter;
            const int b = side ? rim_x + kGlowOuter : rim_x + kGlowInner + 3;
            first = a < first ? a : first;
            last = b > last ? b : last;
        }
        first = first < 0 ? 0 : first;
        last = last >= W ? W - 1 : last;
        if (last - first + 1 > kRimColumns) {
            last = first + kRimColumns - 1;  // never at this geometry
        }
        rim_col_first[side] = first;
        rim_col_last[side] = last;
    }

    for (int y = 0; y < kBandHeight; ++y) {
        const int screen_y = kBandTop + y;
        const float offset_y = static_cast<float>(screen_y) + 0.5f - kSeamY;
        // The lower glow fades in just below the water line.
        const float fade =
            offset_y > 0.0f ? smoothstepf(offset_y / 14.0f) : 0.0f;
        for (int side = 0; side < 2; ++side) {
            const int rim_x = static_cast<int>(kOrbCx)
                              + (side ? rim_dx_lut[y] : -rim_dx_lut[y]);
            for (int offset = 0; offset < kRimSpan; ++offset) {
                const int o = offset - (kGlowInner + 3);
                const int x = rim_x + (side ? o : -o);
                rim_glow_weight[y][side][offset] =
                    rim_dx_lut[y] > 0 && x >= 0 && x < W
                        ? toWeight8(fade * glowWeight(x, screen_y))
                        : 0;
            }
        }
    }
}

// Even-aligned rectangles covering the lower rim glow below the band.
void buildPatches() {
    patch_count = 0;
    patch_split = 0;
    if (patch_pool == nullptr) {
        return;  // no memory: the lower-rim glow stays off
    }
    size_t used = 0;
    const int bottom = static_cast<int>(kOrbCy + kOrbRadius) + kGlowOuter + 2;

    for (int y = kBandBottom; y < bottom && y < H; y += kPatchSlab) {
        const int h = (y + kPatchSlab <= H ? kPatchSlab : H - y) & ~1;
        if (h <= 0) {
            break;
        }
        int first = W;
        int last = -1;
        for (int row = y; row < y + h; ++row) {
            if (glow_span_last[row] < glow_span_first[row]) {
                continue;
            }
            first = glow_span_first[row] < first ? glow_span_first[row] : first;
            last = glow_span_last[row] > last ? glow_span_last[row] : last;
        }
        if (last < first) {
            continue;
        }
        first &= ~1;
        last = (last + 2) & ~1;  // exclusive, even

        int16_t xs[2] = {static_cast<int16_t>(first),
                         static_cast<int16_t>(W - last)};
        int16_t ws[2] = {static_cast<int16_t>(last - first),
                         static_cast<int16_t>(last - first)};
        int count = 2;
        if (last >= W - last) {
            // Left and right arcs meet near the bottom: one rectangle.
            ws[0] = static_cast<int16_t>(W - 2 * first);
            count = 1;
        }

        for (int i = 0; i < count; ++i) {
            const size_t size = static_cast<size_t>(ws[i]) * h;
            if (patch_count >= kMaxPatches || used + size > kPatchPoolPx) {
                return;
            }
            uint8_t *pixels = patch_pool + used * kBpp;
            uint8_t *weights = patch_weight + used;
            copyBackgroundTurned(pixels, xs[i], y, ws[i], h);
            for (int row = 0; row < h; ++row) {
                for (int col = 0; col < ws[i]; ++col) {
                    weights[static_cast<size_t>(row) * ws[i] + col] =
                        toWeight8(glowWeight(xs[i] + col, y + row));
                }
            }
            patch_list[patch_count++] = siri::Patch{
                xs[i], static_cast<int16_t>(y), ws[i], static_cast<int16_t>(h),
                reinterpret_cast<const uint16_t *>(pixels)};
            used += size;
        }
    }

    int total = 0;
    for (int p = 0; p < patch_count; ++p) {
        total += patch_list[p].w * patch_list[p].h;
    }
    int acc = 0;
    patch_split = 0;
    while (patch_split < patch_count && acc * 2 < total) {
        acc += patch_list[patch_split].w * patch_list[patch_split].h;
        ++patch_split;
    }
}

void renderPatches(int p_begin, int p_end) {
    for (int p = p_begin; p < p_end; ++p) {
        const siri::Patch &patch = patch_list[p];
        const size_t base_index = static_cast<size_t>(
            (reinterpret_cast<const uint8_t *>(patch.pixels) - patch_pool)
            / kBpp);
        uint8_t *pixels = patch_pool + base_index * kBpp;
        const uint8_t *weights = patch_weight + base_index;
        const int x_end = patch.x + patch.w;

        for (int row = 0; row < patch.h; ++row) {
            const int y = patch.y + row;
            const int first = glow_span_first[y];
            const int last = glow_span_last[y];
            if (last < first) {
                continue;
            }
            const uint8_t *bg =
                background_buffer + static_cast<size_t>(y) * W * kBpp;
            // Indexed by screen x (times step; kBpp upright), like bg.
            const TurnedRow turned =
                turnedRow(pixels, patch.x, patch.w, patch.h, row);
            uint8_t *out = turned.base;
            const ptrdiff_t step = turned.step;
            const uint8_t *weight =
                weights + static_cast<size_t>(row) * patch.w - patch.x;

            // Left arc span and its mirror on the right.
            const int spans[2][2] = {{first, last},
                                     {W - 1 - last, W - 1 - first}};
            for (int side = 0; side < 2; ++side) {
                int a = spans[side][0] > patch.x ? spans[side][0] : patch.x;
                int b = spans[side][1] < x_end - 1 ? spans[side][1] : x_end - 1;
                if (side == 1 && a <= last) {
                    a = last + 1;  // merged spans near the bottom
                }
                if (!glow_active) {
                    for (int x = a; x <= b; ++x) {
                        copyPx(out + x * step, bg + x * kBpp);
                    }
                    continue;
                }
                for (int x = a; x <= b; ++x) {
                    const int w = weight[x];
                    if (w) {
                        glowApply(out + x * step, bg + x * kBpp, x, w);
                    } else {
                        copyPx(out + x * step, bg + x * kBpp);
                    }
                }
            }
        }
    }
}

// Height over which the dark upper glass blends into the milky lower half.
constexpr float kSeamBlendPx = 160.0f * kOrbScale;

void buildBackground() {
    const float liquid_depth = kOrbCy + kOrbRadius - kSeamY;

    for (int y = 0; y < H; ++y) {
        const float py = static_cast<float>(y) + 0.5f;

        for (int x = 0; x < W; ++x) {
            const float px = static_cast<float>(x) + 0.5f;
            const float dx = px - kOrbCx;
            const float dy = py - kOrbCy;
            const float distance = sqrtf(dx * dx + dy * dy);
            const float radial = distance / kOrbRadius;

            Rgb color = Rgb{0.0f, 0.0f, 0.0f};

            if (distance < kOrbRadius) {
                const float side = dx / kOrbRadius;
                // Upper glass: nearly black, lifting slightly toward the
                // rim.
                const float upper = 2.0f + 14.0f * powf(radial, 4.0f);

                // Milky lower half: brighter toward the bottom center,
                // darker at the sides.
                const float below = maxf(py - kSeamY, 0.0f);
                const float depth = below / liquid_depth;
                const float spot = dx / (kDiameter * 0.26f);
                float lower = 16.0f + 14.0f * depth
                              + 58.0f * expf(-spot * spot) * depth * depth;
                lower *= 0.70f + 0.30f * (1.0f - side * side);

                // Blend the halves over a tall span around the water line
                // so the orb brightens gradually from top to bottom, with
                // no visible line when no waves cover it.
                const float mix =
                    smoothstepf((py - kSeamY) / kSeamBlendPx + 0.5f);
                float level = upper + (lower - upper) * mix;

                level = maxf(level, 0.0f);
                color = Rgb{level * 0.97f, level, level * 1.04f};
            }

            // Glass rim: white ring (~6 px), brighter toward the bottom.
            const float rim_distance = fabsf(distance - kOrbRadius);
            if (rim_distance < 16.0f) {
                const float lower = smoothstepf(dy / kOrbRadius * 0.5f + 0.5f);
                const float bright = 0.45f + 0.55f * lower;
                constexpr float kRimHalfWidth = 3.0f;
                const float ring =
                    1.0f - smoothstepf(rim_distance / kRimHalfWidth);
                const float inner =
                    distance < kOrbRadius
                        ? expf(-(kOrbRadius - distance) / (6.0f * kOrbScale))
                        : 0.0f;
                const float mix =
                    clampf((0.85f * ring + 0.22f * inner) * bright, 0.0f, 1.0f);
                color = lerpRgb(color, Rgb{232.0f, 236.0f, 244.0f}, mix);
            }

            storeRgbDithered(
                background_buffer + (static_cast<size_t>(y) * W + x) * kBpp,
                color, x, y);
        }
    }
}

struct Wave {
    float amplitude;
    float phase;
    float frequency;
};

struct BandState {
    Wave waves[kWaveCount];
    float loudness;
    float center;
};

inline float wrapPhase(float cycles) {
    cycles -= floorf(cycles);
    return cycles * kTau;
}

float loudness(float time) {
    const float raw = sampleValue(time, 20, 0.85f);
    return 0.22f + 0.78f * smoothstepf((raw - 0.10f) / 0.70f);
}

void updateBand(float time, float opening, BandState &state) {
    state.loudness = loudness(time);
    state.center = kSeamY - 3.0f + (sampleValue(time, 15, 2.0f) - 0.5f) * 8.0f;

    const float speeds[kWaveCount] = {0.34f, -0.26f, 0.47f};
    const float frequencies[kWaveCount] = {0.78f, 0.92f, 0.62f};
    for (int i = 0; i < kWaveCount; ++i) {
        const float swing =
            0.40f + 0.60f * sampleValue(time, 40 + i, 0.9f + 0.25f * i);
        state.waves[i] = Wave{
            kMaxWavePx * state.loudness * swing * opening,
            wrapPhase(time * speeds[i] + randomKeyframe(50 + i, 0)),
            frequencies[i] * kPi,
        };
    }
}

struct RibbonState {
    float phase;  // travel phase at the centre column
    float speaking;
    float amplitude[kContours];  // px at the centre
    float offset[kContours];     // phase of each contour behind the first
    float roll;                  // px, shared by all contours
};

RibbonState updateRibbon(float time, float speaking) {
    // Speaking swells: warp the pulse clock so peaks bunch together. The
    // slower phrase shape keeps the sheets open between nearby peaks.
    const float pulse = time / 0.51f
                        + 0.25f * fastSin(wrapPhase(time * 0.37f))
                        + 0.14f * fastSin(wrapPhase(time * 0.62f));
    const auto beat = static_cast<uint32_t>(pulse);
    const float progress = pulse - static_cast<float>(beat);
    const float attack = smoothstepf(progress / 0.23f);
    const float release = 1.0f - smoothstepf((progress - 0.38f) / 0.62f);
    const float accent = randomKeyframe(73, beat);
    const float phrase = sampleValue(time, 74, 0.82f);
    const float swell = 0.16f + 0.24f * phrase
                        + attack * release * (0.29f + 0.38f * smoothstepf(accent));

    RibbonState state;
    state.phase = wrapPhase(time / kRollSeconds + randomKeyframe(71, 0));
    state.speaking = speaking;
    const float size = kOrbScale
                       * lerpf(kIdleAmplitude,
                               kSpeakAmplitude + kSpeakSwellAmplitude * swell,
                               speaking);
    // Idle keeps the contours nearly in step; speaking spreads them so the
    // sheets cross and fold.
    const float idle_offsets[kContours] = {0.0f, 1.0f, 2.0f};
    const float speak_offsets[kContours] = {0.0f, 1.9f, 3.9f};
    for (int i = 0; i < kContours; ++i) {
        const float wander = sampleValue(time, 80 + i, 1.1f + 0.3f * i);
        state.amplitude[i] = size * (0.72f + 0.56f * wander);
        state.offset[i] = lerpf(idle_offsets[i], speak_offsets[i], speaking)
                          + (0.5f + 0.4f * speaking)
                                * (sampleValue(time, 84 + i, 1.7f) - 0.5f);
    }
    // Speaking also rolls the whole group up and down (idle contours in
    // step already do).
    state.roll = kSpeakRoll * kOrbScale * speaking;
    return state;
}


// Continuous falloff for a distance in px (>= 0), linearly interpolated so
// sub-pixel wave motion doesn't produce column-to-column brightness steps.
inline float falloffAt(float distance) {
    if (distance >= static_cast<float>(kHazeRows)) {
        return 0.0f;
    }
    const int index = static_cast<int>(distance);
    const float fraction = distance - static_cast<float>(index);
    return falloff_lut[index]
           + (falloff_lut[index + 1] - falloff_lut[index]) * fraction;
}

inline int rowOf(float y) {
    // Floor without a libcall; valid for y well above the band.
    return static_cast<int>((y - kBandTop) + 64.0f) - 64;
}

inline float rowCenter(int row) {
    return static_cast<float>(kBandTop + row) + 0.5f;
}

inline int clampRow(int row) {
    return row < 0 ? 0 : (row >= kBandHeight ? kBandHeight - 1 : row);
}

// Compress only the tallest excursions; the curve keeps them rounded as
// they approach the limit.
inline float limitSheetWidth(float width, float limit) {
    constexpr float shoulder = 12.0f;
    const float excess = maxf(0.0f, width - (limit - shoulder));
    return width - excess * excess / (excess + shoulder);
}


// Glass edge inside the band: lower-rim glow plus the equator flare whose
// height follows the waves. Starts from what the band pass left there (its
// light where the pixel was lit this frame, else the static background).
void drawRimReflection(int side, float flare_strength, float flare_extent) {
    const float inv_extent = 1.0f / flare_extent;
    constexpr int kInward = kGlowInner + 3;
    const bool glow_on = glow_active;
    const int col_first = rim_col_first[side];
    const int col_count = rim_col_last[side] - col_first + 1;

    // Rows of each rim column holding this frame's light: inside the orb
    // and lit (lo > hi when none).
    int16_t lit_lo[kRimColumns];
    int16_t lit_hi[kRimColumns];
    // Glow color of each rim column.
    int16_t col_r[kRimColumns];
    int16_t col_g[kRimColumns];
    int16_t col_b[kRimColumns];
    for (int c = 0; c < col_count; ++c) {
        const int x = col_first + c;
        const int lo = orb_row_first[x] > lit_row_first[x] ? orb_row_first[x]
                                                           : lit_row_first[x];
        const int hi = orb_row_last[x] < lit_row_last[x] ? orb_row_last[x]
                                                         : lit_row_last[x];
        lit_lo[c] = static_cast<int16_t>(lo);
        lit_hi[c] = static_cast<int16_t>(hi);
        if (glow_on) {
            const int ci = glow_color_index_lut[x];
            col_r[c] = static_cast<int16_t>(glow_r[ci]);
            col_g[c] = static_cast<int16_t>(glow_g[ci]);
            col_b[c] = static_cast<int16_t>(glow_b[ci]);
        }
    }

    for (int y = 0; y < kBandHeight; ++y) {
        const int rim_dx = rim_dx_lut[y];
        if (rim_dx <= 0) {
            continue;
        }
        const int screen_y = kBandTop + y;
        const float offset_y = static_cast<float>(screen_y) + 0.5f - kSeamY;
        const float t = clampf(offset_y * inv_extent, -1.0f, 1.0f);
        const int vertical = static_cast<int>((1.0f - smoothstepf(fabsf(t)))
                                              * flare_strength * 256.0f);
        const int flare_index =
            static_cast<int>((t + 1.0f) * 0.5f * (kFlareSteps - 1) + 0.5f);

        // Rows with neither flare nor glow this frame only need restoring
        // if the previous frame changed them.
        const bool glowing = glow_on && offset_y > 0.0f;
        const bool touched = vertical > 0 || glowing;
        if (!touched && !rim_row_touched[side][y]) {
            continue;
        }
        rim_row_touched[side][y] = touched;

        const int rim_x = static_cast<int>(kOrbCx) + (side ? rim_dx : -rim_dx);
        // Screen x range covered on this side, left to right.
        int x_first = side ? rim_x - kInward : rim_x - kGlowOuter;
        int x_last = side ? rim_x + kGlowOuter : rim_x + kInward;
        x_first = x_first < 0 ? 0 : x_first;
        x_last = x_last >= W ? W - 1 : x_last;

        const uint8_t *__restrict bg =
            background_buffer + static_cast<size_t>(screen_y) * W * kBpp;
        uint8_t *__restrict out = bandRow(y);

        if (!touched) {
            // Put back the background the last frame covered.
            for (int x = x_first; x <= x_last; ++x) {
                const int c = x - col_first;
                if (y < lit_lo[c] || y > lit_hi[c]) {
                    copyPx(out + x * kBandPx, bg + x * kBpp);
                }
            }
            continue;
        }

        const uint8_t *target = rim_flare_lut[side][flare_index];
        const int tr = target[0];
        const int tg = target[1];
        const int tb = target[2];
        const uint8_t *glow = rim_glow_weight[y][side];
        // Offset from the rim plus kInward (< kInward inside): rises with x
        // on the right, falls on the left.
        const int step = side ? 1 : -1;
        int offset = side ? x_first - rim_x + kInward : rim_x - x_first + kInward;
        for (int x = x_first; x <= x_last; ++x, offset += step) {
            const int c = x - col_first;
            const bool lit = y >= lit_lo[c] && y <= lit_hi[c];
            uint8_t *px = out + x * kBandPx;
            const uint8_t *raw = lit ? px : bg + x * kBpp;
            const int weight = (vertical * rim_flare_radial[offset]) >> 8;
            const int g = glowing ? glow[offset] : 0;
            if (weight <= 0 && g == 0) {
                if (!lit) {
                    copyPx(px, raw);
                }
                continue;
            }
            int r = raw[0];
            int gr = raw[1];
            int b = raw[2];
            if (g != 0) {
                r += (col_r[c] * g) >> 8;
                gr += (col_g[c] * g) >> 8;
                b += (col_b[c] * g) >> 8;
                r = r > 255 ? 255 : r;
                gr = gr > 255 ? 255 : gr;
                b = b > 255 ? 255 : b;
            }
            if (weight > 0) {
                const int f = weight < 256 ? weight : 256;
                r = (r * (256 - f) + tr * f) >> 8;
                gr = (gr * (256 - f) + tg * f) >> 8;
                b = (b * (256 - f) + tb * f) >> 8;
            }
            px[0] = static_cast<uint8_t>(r);
            px[1] = static_cast<uint8_t>(gr);
            px[2] = static_cast<uint8_t>(b);
        }
    }
}

// Wave position at column x (same formula as the band pass).
inline float waveAt(const BandState &state, int i, int x) {
    const float px = static_cast<float>(x) + 0.5f;
    const float progress = clampf((px - kOrbX) / kDiameter, 0.0f, 1.0f);
    const Wave &wave = state.waves[i];
    const float arg = wave.phase + kTau + wave.frequency * progress * 2.0f;
    const float shape = fastSin(arg) + 0.18f * fastSin(arg * 2.0f + 1.3f);
    return state.center + envelope_lut[x] * wave.amplitude * shape;
}

// Glow colors along the lower arc: the left/right ends take the fringe
// color of the lowest wave at that side, the bottom stays warm white.
void updateGlow(const BandState &state, float opening, float height_norm) {
    const float level = opening
                        * (0.05f + 0.95f * height_norm * sqrtf(height_norm))
                        * kGlowPeak;
    glow_active = level > 1.0f;
    if (!glow_active) {
        return;
    }

    Rgb ends[2];
    const int sample_x[2] = {static_cast<int>(kOrbX + kDiameter * 0.12f),
                             static_cast<int>(kOrbX + kDiameter * 0.88f)};
    for (int side = 0; side < 2; ++side) {
        int lowest = 0;
        float lowest_y = waveAt(state, 0, sample_x[side]);
        for (int i = 1; i < kWaveCount; ++i) {
            const float y = waveAt(state, i, sample_x[side]);
            if (y > lowest_y) {
                lowest_y = y;
                lowest = i;
            }
        }
        const FringePalette &palette = fringe_palettes[lowest];
        ends[side] = lerpRgb(
            kHazeLight, Rgb{palette.r[0], palette.g[0], palette.b[0]}, 0.75f);
    }

    const float scale = level / 255.0f;  // colors are 0..255
    for (int i = 0; i < kGlowColors; ++i) {
        const float t = static_cast<float>(i) / (kGlowColors - 1);
        const Rgb color = t < 0.5f
                              ? lerpRgb(ends[0], kHazeLight, t * 2.0f)
                              : lerpRgb(kHazeLight, ends[1], t * 2.0f - 1.0f);
        glow_r[i] = static_cast<int>(color.r * scale);
        glow_g[i] = static_cast<int>(color.g * scale);
        glow_b[i] = static_cast<int>(color.b * scale);
    }
}

// Inputs of the per-column pass for one frame.
struct ColumnJob {
    BandState state;
    RibbonState ribbon;
    float opening;
    float flash;
    float haze_level;
    float flare_strength;
    float flare_extent;
    bool refresh_patches;
};
ColumnJob column_job;

inline void accumulateColumn(Accum &acc, int x, int core);

// Light for column x (only every kComputeStep-th column is computed; the
// ones in between are interpolated when written). Clears what the
// accumulator held before, so entries outside [first, last] are always zero.
__attribute__((noinline)) void computeColumn(Accum &acc, int x, int core) {
    if (acc.last >= acc.first) {
        const size_t count = static_cast<size_t>(acc.last - acc.first + 1);
        memset(acc.packed + acc.first, 0, count * sizeof(uint32_t));
    }
    acc.first = kBandHeight;
    acc.last = -1;
    if (x >= W) {
        return;
    }
    accumulateColumn(acc, x, core);
}

// Packs one row's light (with the band-edge window and highlight roll-off)
// for the writer; rows too faint to show stay zero.
inline uint32_t packValue(int row, float r, float g, float b) {
    const float window = row_window_lut[row];
    int ri = static_cast<int>(r * window);
    int gi = static_cast<int>(g * window);
    int bi = static_cast<int>(b * window);
    ri = ri < kRollOffSize ? ri : kRollOffSize - 1;
    gi = gi < kRollOffSize ? gi : kRollOffSize - 1;
    bi = bi < kRollOffSize ? bi : kRollOffSize - 1;
    const uint32_t rr = roll_off_lut[ri];
    const uint32_t gg = roll_off_lut[gi];
    const uint32_t bb = roll_off_lut[bi];
    if (rr + gg + bb <= 1u) {
        return 0;
    }
    return (rr << 20) | (gg << 10) | bb;
}

inline bool packLight(Accum &acc, int row, float r, float g, float b) {
    const uint32_t value = packValue(row, r, g, b);
    if (value == 0) {
        return false;
    }
    acc.packed[row] = value;
    return true;
}

// Haze-only rows [first, last] (outside the sheets): packed, and the lit
// range in [lit_first, lit_last] widened to the rows that show.
// The haze changes slowly from row to row: every other row is computed and
// the rows between take the mean of their neighbours.
inline uint32_t hazeValue(int row, float top, float bottom, float hr, float hg,
                          float hb) {
    const float y = rowCenter(row);
    const float d = y < top ? top - y : (y > bottom ? y - bottom : 0.0f);
    const float falloff = falloffAt(d);
    return packValue(row, hr * falloff, hg * falloff, hb * falloff);
}

inline void packHaze(Accum &acc, int first, int last, float top, float bottom,
                     float hr, float hg, float hb, int &lit_first,
                     int &lit_last) {
    if (last < first) {
        return;
    }
    constexpr uint32_t kFieldMask = 0xFFu | (0xFFu << 10) | (0xFFu << 20);
    auto store = [&](int row, uint32_t value) {
        if (value != 0) {
            acc.packed[row] = value;
            lit_first = row < lit_first ? row : lit_first;
            lit_last = row > lit_last ? row : lit_last;
        }
    };
    uint32_t prev = hazeValue(first, top, bottom, hr, hg, hb);
    store(first, prev);
    int row = first + 2;
    for (; row <= last; row += 2) {
        const uint32_t cur = hazeValue(row, top, bottom, hr, hg, hb);
        store(row - 1, ((prev + cur) >> 1) & kFieldMask);
        store(row, cur);
        prev = cur;
    }
    if (row - 1 == last) {
        store(last, hazeValue(last, top, bottom, hr, hg, hb));
    }
}

// Computes the light of column x in one pass over its rows and packs it
// into acc (cleared by the caller).
inline void accumulateColumn(Accum &acc, int x, int core) {
    const ColumnJob &job = column_job;
    const BandState &state = job.state;
    const RibbonState &ribbon = job.ribbon;
    const float flash = job.flash;

    const float px = static_cast<float>(x) + 0.5f;
    if (fabsf(px - kOrbCx) >= kOrbRadius) {
        return;
    }

    const float equator = state.center;
    const float env = sheet_env_lut[sheetIndex(x)];
    const float light = job.opening * sheet_light_lut[sheetIndex(x)];
    if (light > 0.004f) {
        // Contours: position and slope (for the dispersion) at this column.
        // Arguments stay positive for the sine LUT.
        const float k = kTau / kWavelength;
        const float theta = ribbon.phase + (px - kOrbCx) * k + 2.0f * kTau;
        const int xl = x > 0 ? x - 1 : x;
        const int xr = x < W - 1 ? x + 1 : x;
        const float env_slope =
            (sheet_env_lut[sheetIndex(xr)] - sheet_env_lut[sheetIndex(xl)])
            / static_cast<float>(xr - xl);
        const float roll_s = fastSin(theta + 0.6f);
        const float roll_c = fastSin(theta + 0.6f + kPi * 0.5f);
        const float roll_y = ribbon.roll * env * roll_s;
        const float roll_slope = ribbon.roll * (env_slope * roll_s + env * k * roll_c);
        float cy[kContours];
        float shift[kContours];  // blue moves up by this, red down
        // Edge half-width: wider on steep contours, which move several rows
        // between computed columns (interpolation would step them).
        float soft[kContours];
        float top_all = 1e9f;
        float bottom_all = -1e9f;
        for (int i = 0; i < kContours; ++i) {
            const float arg = theta + ribbon.offset[i];
            const float s = fastSin(arg);
            const float c = fastSin(arg + kPi * 0.5f);
            const float amplitude = ribbon.amplitude[i];
            const float raw = roll_y + amplitude * env * s;
            const float squeeze = raw < 0.0f ? -limitSheetWidth(-raw, kContourRoom)
                                             : limitSheetWidth(raw, kContourRoom);
            cy[i] = equator + squeeze;
            const float slope = roll_slope + amplitude * (env_slope * s + env * k * c);
            // Rising edges (slope < 0) put blue outside, falling ones red.
            shift[i] = clampf(-slope * kDispersion, -kMaxDispersion, kMaxDispersion);
            soft[i] = maxf(1.0f, fabsf(slope) * (0.8f * kComputeStep));
            top_all = minf(top_all, cy[i]);
            bottom_all = maxf(bottom_all, cy[i]);
        }

        int first = clampRow(rowOf(top_all - kHazeRows));
        int last = clampRow(rowOf(bottom_all + kHazeRows));

        // Each sheet spans two neighbouring contours; it is lit from the
        // edge of its first contour and brightens as it folds thin.
        struct Sheet {
            float top[3];  // per channel r, g, b
            float bottom[3];
            float y0;
            float inv;
            float soft;
            bool lit_top;
            float fold;
            Rgb color;
        };
        Sheet sheets[kContours - 1];
        const Rgb sheet_colors[kContours - 1] = {
            {255.0f, 246.0f, 236.0f},
            {236.0f, 243.0f, 255.0f},
        };
        for (int j = 0; j < kContours - 1; ++j) {
            const int a = j;
            const int b = j + 1;
            const bool a_top = cy[a] < cy[b];
            const int t = a_top ? a : b;
            const int u = a_top ? b : a;
            Sheet &sheet = sheets[j];
            for (int ch = 0; ch < 3; ++ch) {
                // Blue (ch 2) grows outward on rising edges, red shrinks.
                const float sign = static_cast<float>(ch - 1);
                sheet.top[ch] = cy[t] - sign * shift[t];
                sheet.bottom[ch] = cy[u] + sign * shift[u];
            }
            const float thickness = cy[u] - cy[t];
            sheet.y0 = cy[t];
            sheet.inv = 1.0f / maxf(thickness, 0.5f);
            sheet.soft = kSheetSoft * maxf(soft[t], soft[u]);
            sheet.lit_top = a_top;
            sheet.fold = 1.0f / (1.0f + thickness * (1.0f / 10.0f));
            sheet.color = sheet_colors[j];
        }
        const int lowest = cy[0] > cy[1] ? (cy[0] > cy[2] ? 0 : 2)
                                         : (cy[1] > cy[2] ? 1 : 2);

        // Per contour: line reach, inverse width and gain.
        float line_reach[kContours];
        float line_inv[kContours];
        float line_gain[kContours];
        float line_split[kContours];
        for (int i = 0; i < kContours; ++i) {
            const float width = kLineWidth * soft[i];
            line_reach[i] = width + kMaxDispersion + 0.5f;
            line_inv[i] = 1.0f / width;
            line_gain[i] = light * kLineGain / soft[i];
            // Blue toward the outside of the waves' lowest contour.
            line_split[i] = i == lowest ? -shift[i] : shift[i];
        }
        float sheet_inv_soft[kContours - 1];
        float sheet_lo[kContours - 1];
        float sheet_hi[kContours - 1];
        Rgb sheet_light[kContours - 1];
        float core_top = top_all;
        float core_bottom = bottom_all;
        for (int j = 0; j < kContours - 1; ++j) {
            sheet_inv_soft[j] = 1.0f / sheets[j].soft;
            sheet_light[j] = sheets[j].color * light;
            sheet_lo[j] = minf(sheets[j].top[0], sheets[j].top[2]) - sheets[j].soft;
            sheet_hi[j] = maxf(sheets[j].bottom[0], sheets[j].bottom[2])
                          + sheets[j].soft;
            core_top = minf(core_top, minf(sheets[j].top[0], sheets[j].top[2])
                                          - sheets[j].soft);
            core_bottom = maxf(core_bottom,
                               maxf(sheets[j].bottom[0], sheets[j].bottom[2])
                                   + sheets[j].soft);
        }
        for (int i = 0; i < kContours; ++i) {
            core_top = minf(core_top, cy[i] - line_reach[i]);
            core_bottom = maxf(core_bottom, cy[i] + line_reach[i]);
        }
        const int core_first = clampRow(rowOf(core_top));
        const int core_last = clampRow(rowOf(core_bottom) + 1);

        // Haze around the waves, as around the old strands.
        const float haze = job.haze_level * haze_x_lut[x];
        const bool hazy = haze > 0.5f;
        const float hr = haze * (kHazeLight.r / 255.0f);
        const float hg = haze * (kHazeLight.g / 255.0f);
        const float hb = haze * (kHazeLight.b / 255.0f);
        if (!hazy) {
            first = core_first;
            last = core_last;
        }

        // Opening flash: a white line spreading from the middle.
        const int flash_row = rowOf(state.center);
        const float flash_level =
            flash > 0.0f ? flash * static_cast<float>(flash_x_lut[x]) : 0.0f;
        if (flash_level > 0.0f) {
            const int flash_first = clampRow(flash_row - 6);
            const int flash_last = clampRow(flash_row + 6);
            first = flash_first < first ? flash_first : first;
            last = flash_last > last ? flash_last : last;
        }

        // Sheet and line light of the core rows, built sheet by sheet and
        // line by line (each over its own rows only) in per-core scratch.
        float *lr = sheet_light_rows[core][0];
        float *lg = sheet_light_rows[core][1];
        float *lb = sheet_light_rows[core][2];
        const size_t core_count = static_cast<size_t>(core_last - core_first + 1);
        memset(lr + core_first, 0, core_count * sizeof(float));
        memset(lg + core_first, 0, core_count * sizeof(float));
        memset(lb + core_first, 0, core_count * sizeof(float));
        for (int j = 0; j < kContours - 1; ++j) {
            const Sheet &sheet = sheets[j];
            const int lo = clampRow(rowOf(sheet_lo[j]));
            const int hi = clampRow(rowOf(sheet_hi[j]) + 1);
            // Rows fully covered in all three channels skip the edge ramps.
            const float in_top =
                maxf(sheet.top[0], maxf(sheet.top[1], sheet.top[2])) + sheet.soft;
            const float in_bottom =
                minf(sheet.bottom[0], minf(sheet.bottom[1], sheet.bottom[2]))
                - sheet.soft;
            const float half = 0.5f * sheet_inv_soft[j];
            const float base = kSheetBase + kSheetFold * sheet.fold;
            const Rgb color = sheet_light[j];
            float y = rowCenter(lo);
            for (int row = lo; row <= hi; ++row, y += 1.0f) {
                const float across = clampf((y - sheet.y0) * sheet.inv, 0.0f, 1.0f);
                const float toward = sheet.lit_top ? 1.0f - across : across;
                const float shade = base + kSheetLit * toward * toward;
                if (y >= in_top && y <= in_bottom) {
                    lr[row] += shade * color.r;
                    lg[row] += shade * color.g;
                    lb[row] += shade * color.b;
                    continue;
                }
                const float cr = clampf(
                    (minf(y - sheet.top[0], sheet.bottom[0] - y) + sheet.soft) * half,
                    0.0f, 1.0f);
                const float cg = clampf(
                    (minf(y - sheet.top[1], sheet.bottom[1] - y) + sheet.soft) * half,
                    0.0f, 1.0f);
                const float cb = clampf(
                    (minf(y - sheet.top[2], sheet.bottom[2] - y) + sheet.soft) * half,
                    0.0f, 1.0f);
                lr[row] += cr * shade * color.r;
                lg[row] += cg * shade * color.g;
                lb[row] += cb * shade * color.b;
            }
        }
        // Thin bright lines along the contours, split by dispersion.
        for (int i = 0; i < kContours; ++i) {
            const int lo = clampRow(rowOf(cy[i] - line_reach[i]));
            const int hi = clampRow(rowOf(cy[i] + line_reach[i]) + 1);
            const float inv = line_inv[i];
            const float split = line_split[i];
            const float gain = line_gain[i];
            float d = rowCenter(lo) - cy[i];
            for (int row = lo; row <= hi; ++row, d += 1.0f) {
                const float orr = (d - split) * inv;
                const float og = d * inv;
                const float ob = (d + split) * inv;
                const float qr = maxf(0.0f, 1.0f - orr * orr);
                const float qg = maxf(0.0f, 1.0f - og * og);
                const float qb = maxf(0.0f, 1.0f - ob * ob);
                lr[row] += gain * qr * qr;
                lg[row] += gain * qg * qg;
                lb[row] += gain * qb * qb;
            }
        }

        // Pack: haze everywhere, the scratch light on the core rows, and the
        // opening flash when on. Lit rows are those whose light shows (the
        // writer restores the rest).
        int lit_first = kBandHeight;
        int lit_last = -1;
        const int core_lo = core_first > first ? core_first : first;
        const int core_hi = core_last < last ? core_last : last;
        if (hazy && flash_level <= 0.0f) {
            packHaze(acc, first, core_lo - 1, top_all, bottom_all, hr, hg, hb,
                     lit_first, lit_last);
        }
        const int pass_first = flash_level > 0.0f || !hazy ? first : core_lo;
        const int pass_last = flash_level > 0.0f || !hazy ? last : core_hi;
        float y = rowCenter(pass_first);
        for (int row = pass_first; row <= pass_last; ++row, y += 1.0f) {
            float r = 0.0f;
            float g = 0.0f;
            float b = 0.0f;
            if (hazy) {
                const float d = y < top_all ? top_all - y
                                            : (y > bottom_all ? y - bottom_all : 0.0f);
                const float falloff = falloffAt(d);
                r = hr * falloff;
                g = hg * falloff;
                b = hb * falloff;
            }
            if (row >= core_first && row <= core_last) {
                r += lr[row];
                g += lg[row];
                b += lb[row];
            }
            if (flash_level > 0.0f) {
                const int fd = iabs(row - flash_row);
                if (fd <= 6) {
                    const float f = flash_level * falloff_lut[fd * 2];
                    r += f;
                    g += f;
                    b += f;
                }
            }
            if (packLight(acc, row, r, g, b)) {
                lit_first = row < lit_first ? row : lit_first;
                lit_last = row;
            }
        }
        if (hazy && flash_level <= 0.0f) {
            packHaze(acc, core_hi + 1, last, top_all, bottom_all, hr, hg, hb,
                     lit_first, lit_last);
        }
        acc.first = lit_first;
        acc.last = lit_last;
        return;
    }

    // No waves in this column: only the opening flash.
    if (flash > 0.0f) {
        const float level = flash * static_cast<float>(flash_x_lut[x]);
        const int center_row = rowOf(state.center);
        const int first = clampRow(center_row - 6);
        const int last = clampRow(center_row + 6);
        for (int row = first; row <= last; ++row) {
            const float f = level * falloff_lut[iabs(row - center_row) * 2];
            packLight(acc, row, f, f, f);
        }
        acc.first = first;
        acc.last = last;
    }
}

// Writes pixel column x from accumulator a blended toward b by
// weight / kComputeStep (weight 0: a alone): rows lit now or last frame,
// everything else is untouched background already.
void writeColumn(int x, const Accum &a, const Accum &b, int weight) {
    int lit_first = a.first;
    int lit_last = a.last;
    if (weight != 0) {
        lit_first = b.first < lit_first ? b.first : lit_first;
        lit_last = b.last > lit_last ? b.last : lit_last;
    }
    int write_first =
        lit_first < lit_row_first[x] ? lit_first : lit_row_first[x];
    int write_last = lit_last > lit_row_last[x] ? lit_last : lit_row_last[x];
    write_first =
        write_first > orb_row_first[x] ? write_first : orb_row_first[x];
    write_last = write_last < orb_row_last[x] ? write_last : orb_row_last[x];
    lit_row_first[x] = static_cast<int16_t>(lit_first);
    lit_row_last[x] = static_cast<int16_t>(lit_last);

    // Fields stay below 1024 for weights summing to kComputeStep <= 4.
    constexpr uint32_t kFieldMask = 0xFFu | (0xFFu << 10) | (0xFFu << 20);
    const uint32_t wa = static_cast<uint32_t>(kComputeStep - weight);
    const uint32_t wb = static_cast<uint32_t>(weight);
    const uint8_t *bg =
        background_buffer + (static_cast<size_t>(kBandTop) * W + x) * kBpp;
    uint8_t *out = bandRow(0) + x * kBandPx;
    for (int row = write_first; row <= write_last; ++row) {
        const size_t index = static_cast<size_t>(row) * W * kBpp;
        // Upright, the band row stride equals the background's.
        const ptrdiff_t out_index =
            kRotation == 0 ? static_cast<ptrdiff_t>(index) : row * kBandRow;
        uint32_t light = a.packed[row];
        if (weight != 0) {
            light = ((light * wa + b.packed[row] * wb) >> kComputeShift)
                    & kFieldMask;
        }
        if (row < lit_first || row > lit_last || light == 0) {
            // Unlit: restore the exact (dithered) background.
            copyPx(out + out_index, bg + index);
            continue;
        }
        addPx(out + out_index, bg + index, static_cast<int>(light >> 20),
              static_cast<int>((light >> 10) & 0x3FF),
              static_cast<int>(light & 0x3FF));
    }
}

// Pixel columns [x_begin, x_end) of the band, x_begin a multiple of
// kComputeStep. Light is computed every kComputeStep columns (up to the
// first computed column at or past x_end, which the next half computes
// too) and interpolated in between. Columns are independent, so the two
// halves can run on different cores.
__attribute__((noinline)) void renderColumns(Accum *pair, int x_begin,
                                             int x_end) {
    Accum *prev = &pair[0];
    Accum *cur = &pair[1];
    const int core = pair == accums[0] ? 0 : 1;
    for (int x = x_begin;; x += kComputeStep) {
        computeColumn(*cur, x, core);
        if (x > x_begin) {
            for (int k = 1; k < kComputeStep; ++k) {
                const int column = x - kComputeStep + k;
                if (column < x_end) {
                    writeColumn(column, *prev, *cur, k);
                }
            }
        }
        if (x >= x_end) {
            break;
        }
        writeColumn(x, *cur, *cur, 0);
        Accum *t = prev;
        prev = cur;
        cur = t;
    }
}

// Split point between the two cores' halves.
constexpr int kSplitX = (W / 2) / kComputeStep * kComputeStep;

// ---------------------------------------------------------------------------
// Fluid dots, shown for kDotsSeconds after the waves of each run (modeled on
// screen recordings of the iOS 27 animation). Six white dots circle in a
// ring, each pulsing in size; every kDotsEventPeriod the three dots nearest
// kDotsEventAngleDeg fly one after another through the centre, melt into the
// dots opposite them, and fly back, the ring overshooting as it re-forms.
//
// Timing taken from the reference (ring radius 55 px there): spin ~40 deg/s
// clockwise, size pulse period 2.0 s with core radius 10..18.5 px, the
// per-dot pulse phases in kDotPulsePhaseDeg, and a scatter every ~5 s.
//
// The dots are metaballs: each adds a kernel ~ (r / d)^4 to a field, and a
// tone curve maps the field to light (a flat core, a soft edge and a halo),
// so touching dots melt into one blob. The light is blended toward kDotColor
// over the glass background.
//
// They live in a fixed square around the orb centre, of which only the part
// lit this frame or the last is redrawn: its rows inside the band go into
// the band buffer, the rows above and below into two patches that replace
// the lower-rim glow patches while the dots show.

constexpr float kDotsInSeconds = 0.6f;     // fade and grow in
constexpr float kDotsOutSeconds = 0.6f;    // fade and shrink out at the end
constexpr float kDotsAppearScale = 0.55f;  // ring and dot size when invisible
constexpr int kDotCount = 6;
constexpr float kDotsCx = W * 0.5f;
constexpr float kDotsCy = H * 0.5f;
constexpr float kDotsRingRadius = 60.0f;  // px
constexpr float kDotsSpin = 0.70f;        // rad/s, clockwise on screen
constexpr float kDotRadius = 13.0f;       // mean core radius, px
constexpr float kDotPulse = 0.42f;        // size swing, fraction of the mean
constexpr float kDotPulseSeconds = 2.0f;
constexpr float kDotPulsePhaseDeg[kDotCount] = {5.0f,   336.0f, 304.0f,
                                                271.0f, 65.0f,  34.0f};
// Scatter: first one this far into the dots phase, then every period.
constexpr float kDotsEventStart = 2.0f;
constexpr float kDotsEventPeriod = 5.0f;
constexpr float kDotsEventAngleDeg = 155.0f;  // movers' side (lower left)
constexpr float kDotsEventStagger = 0.20f;    // between the three movers
constexpr float kDotsEventHold = 0.75f;       // mover start to its return
constexpr float kDotsSpringFreq = 6.0f;       // rad/s, of the moves
constexpr float kDotsSpringDamp = 4.0f;       // 1/s; lower = more overshoot
constexpr float kDotsRecoil = 0.15f;  // partner pushed out (x ring radius)
constexpr float kDotsRecoilLag = 0.20f;
constexpr float kDotsMergeSwell = 0.25f;     // size gain while merged
constexpr float kDotsTransitShrink = 0.45f;  // size lost at the centre
// Light of one dot against rho = distance / core radius.
// As in the reference: pure white cores with a crisp edge, and a halo only
// around the larger dots (none below ~0.7 of the mean size, full from ~1.3x:
// about +55/255 just outside the edge, falling by e every ~0.65 radii).
constexpr float kDotEdgeSoft = 0.06f;     // edge half-width, radii
constexpr float kDotHaloGain = 0.36f;     // halo at the edge (largest dots)...
constexpr float kDotHaloFalloff = 0.65f;  // ...falling by e per this many radii
constexpr float kDotHaloMinScale = 0.73f;   // no halo below this x kDotRadius
constexpr float kDotHaloFullScale = 1.30f;  // full halo from this x kDotRadius
constexpr float kDotTaperStart = 2.4f;      // field eases out from here...
constexpr float kDotReach = 3.6f;           // ...to zero here
constexpr uint8_t kDotColor[3] = {255, 255, 255};

// Drawn square (even-aligned for the CO5300 window).
constexpr int kDotsHalf = 164;
constexpr int kDotsX0 = (static_cast<int>(kDotsCx) - kDotsHalf) & ~1;
constexpr int kDotsY0 = (static_cast<int>(kDotsCy) - kDotsHalf) & ~1;
constexpr int kDotsW = (2 * kDotsHalf + 2) & ~1;
constexpr int kDotsX1 = kDotsX0 + kDotsW;
constexpr int kDotsY1 = kDotsY0 + kDotsW;
constexpr int kDotsTopRows = kBandTop - kDotsY0;
constexpr int kDotsBottomRows = kDotsY1 - kBandBottom;
static_assert(kDotsX0 >= 0 && kDotsX1 <= W, "dots square off screen");
static_assert(kDotsTopRows > 0 && kDotsTopRows % 2 == 0 && kDotsBottomRows > 0
                  && kDotsBottomRows % 2 == 0 && kBandTop % 2 == 0
                  && kBandBottom % 2 == 0,
              "dots square must cover the band with even patches");

constexpr int kDotKernelSize = 2048;
constexpr float kDotKernelMaxU = kDotReach * kDotReach;
constexpr float kDotKernelScale = kDotKernelSize / kDotKernelMaxU;
constexpr int kDotToneSize = 8192;
constexpr float kDotToneMaxField = 2.0f;  // above: full core (rho < kDotEdgeIn)
constexpr float kDotToneScale = (kDotToneSize - 1) / kDotToneMaxField;

float dot_kernel[kDotKernelSize];  // field of one dot vs (d / r)^2
float dot_halo[kDotKernelSize];   // halo of one dot vs (d / r)^2, 1 at the edge
uint16_t dot_tone[kDotToneSize];  // core light 0..256 vs field

uint8_t *dots_top = nullptr;     // rows [kDotsY0, kBandTop)
uint8_t *dots_bottom = nullptr;  // rows [kBandBottom, kDotsY1)
siri::Patch dots_patch_list[2];
int dots_patch_count = 0;

enum class DotsState { Off, On, Cleaned };
DotsState dots_state = DotsState::Off;

// One dot this frame: u = k (dx^2 + dy^2) is its squared distance in core
// radii.
struct DotShape {
    float cx;
    float cy;
    float k;       // 1 / r^2
    float reach2;  // squared pixel radius where u reaches kDotKernelMaxU
    float halo;    // halo gain, 0..kDotHaloGain
    int x_first;
    int x_last;
    int y_first;
    int y_last;
};
DotShape dot_shapes[kDotCount];
int dot_light_level = 0;  // 0..256

// Pixel rectangle [x0, x1) x [y0, y1), even-aligned.
struct DotsRect {
    int x0;
    int y0;
    int x1;
    int y1;
    bool empty() const { return x1 <= x0 || y1 <= y0; }
};
// Only the part of the square lit this frame or the last one is drawn and
// pushed: dots_dirty. Its rows above and below the band are packed into
// dots_top / dots_bottom with its width as the stride.
DotsRect dots_lit_last = {0, 0, 0, 0};
DotsRect dots_dirty = {0, 0, 0, 0};
int dots_bottom_first = 0;  // first row held in dots_bottom
// Heights of this frame's top and bottom dots patches (their turned layout).
int dots_top_rows = 0;
int dots_bottom_rows = 0;

void buildDotLuts() {
    for (int i = 0; i < kDotKernelSize; ++i) {
        const float u = (i + 0.5f) / kDotKernelScale;
        const float rho = sqrtf(u);
        // (r / d)^4, capped in the core and eased to zero at the reach
        // (a hard cut would draw faint outlines where halos overlap).
        const float k = rho < 0.5f ? 16.0f : 1.0f / (u * u);
        const float taper = 1.0f
                            - smoothstepf((rho - kDotTaperStart)
                                          / (kDotReach - kDotTaperStart));
        dot_kernel[i] = k * taper;
        // Exponential halo from the edge, reaching zero at the reach.
        const float end = expf(-(kDotReach - 1.0f) / kDotHaloFalloff);
        const float halo =
            rho < 1.0f ? 1.0f : expf(-(rho - 1.0f) / kDotHaloFalloff);
        dot_halo[i] = maxf(0.0f, (halo - end) / (1.0f - end)) * taper;
    }
    for (int i = 0; i < kDotToneSize; ++i) {
        const float field = i / kDotToneScale;
        float light = 0.0f;
        if (field > 0.0f) {
            // Distance in radii a single dot would have at this field.
            const float rho = powf(field, -0.25f);
            light = 1.0f
                    - smoothstepf((rho - (1.0f - kDotEdgeSoft))
                                  / (2.0f * kDotEdgeSoft));
        }
        dot_tone[i] = static_cast<uint16_t>(light * 256.0f + 0.5f);
    }
}

// Step response of a damped spring (0 -> 1, overshooting) and its rate.
float dotsSettle(float tau) {
    if (tau <= 0.0f) {
        return 0.0f;
    }
    const float e = expf(-kDotsSpringDamp * tau);
    return 1.0f
           - e
                 * (cosf(kDotsSpringFreq * tau)
                    + kDotsSpringDamp / kDotsSpringFreq
                          * sinf(kDotsSpringFreq * tau));
}

// Visibility of the dots t seconds into their phase (0 outside it).
float dotsVisibility(float t) {
    if (t < 0.0f || t >= kDotsSeconds) {
        return 0.0f;
    }
    return smoothstepf(t / kDotsInSeconds)
           * smoothstepf((kDotsSeconds - t) / kDotsOutSeconds);
}

void updateDots(float t, float visibility) {
    const float appear = lerpf(kDotsAppearScale, 1.0f, visibility);
    const float ring = kDotsRingRadius * appear;
    const float step = kTau / kDotCount;
    const float spin = kDotsSpin * t;

    float radial[kDotCount];
    float swell[kDotCount];
    for (int i = 0; i < kDotCount; ++i) {
        radial[i] = ring;
        swell[i] = 1.0f;
    }

    // Scatter: movers fly through the centre to the dot opposite them.
    const float since = t - kDotsEventStart;
    if (since >= 0.0f && kDotsEventPeriod > 0.0f) {
        const float count = floorf(since / kDotsEventPeriod);
        const float te = since - count * kDotsEventPeriod;
        const float start_spin =
            kDotsSpin * (kDotsEventStart + count * kDotsEventPeriod);
        // Dot nearest the movers' side at the start of this scatter.
        const float target = kDotsEventAngleDeg * (kPi / 180.0f);
        int nearest = 0;
        float best = 1e9f;
        for (int i = 0; i < kDotCount; ++i) {
            float diff = i * step + start_spin - target;
            diff -= floorf(diff / kTau + 0.5f) * kTau;
            if (fabsf(diff) < best) {
                best = fabsf(diff);
                nearest = i;
            }
        }
        for (int k = 0; k < 3; ++k) {
            const int mover = (nearest + k - 1 + kDotCount) % kDotCount;
            const int partner = (mover + kDotCount / 2) % kDotCount;
            const float go = te - k * kDotsEventStagger;
            const float back = go - kDotsEventHold;
            const float m = dotsSettle(go) - dotsSettle(back);
            radial[mover] = ring * (1.0f - 2.0f * m);
            const float rec = dotsSettle(go - kDotsRecoilLag)
                              - dotsSettle(back - kDotsRecoilLag);
            radial[partner] = ring * (1.0f + kDotsRecoil * rec);
            const float merged = 1.0f + kDotsMergeSwell * clampf(m, 0.0f, 1.0f);
            swell[mover] = merged;
            swell[partner] = merged;
        }
    }

    for (int i = 0; i < kDotCount; ++i) {
        const float angle = i * step + spin;
        const float ux = cosf(angle);
        const float uy = sinf(angle);
        const float pulse = cosf(kTau * t / kDotPulseSeconds
                                 - kDotPulsePhaseDeg[i] * (kPi / 180.0f));
        // Movers shrink as they cross the centre.
        const float inward = 1.0f - minf(1.0f, fabsf(radial[i]) / ring);
        const float r = kDotRadius * (1.0f + kDotPulse * pulse) * appear
                        * swell[i] * (1.0f - kDotsTransitShrink * inward);
        DotShape &dot = dot_shapes[i];
        dot.cx = kDotsCx + radial[i] * ux;
        dot.cy = kDotsCy + radial[i] * uy;
        dot.k = 1.0f / (r * r);
        dot.reach2 = kDotKernelMaxU * r * r;
        // Only the larger dots glow (merged dots count as larger).
        dot.halo = kDotHaloGain
                   * clampf((r / kDotRadius - kDotHaloMinScale)
                                / (kDotHaloFullScale - kDotHaloMinScale),
                            0.0f, 1.0f);
        // Extent of the circle u <= kDotKernelMaxU.
        const float reach = kDotReach * r;
        dot.x_first = static_cast<int>(dot.cx - reach) - 1;
        dot.x_last = static_cast<int>(dot.cx + reach) + 1;
        dot.y_first = static_cast<int>(dot.cy - reach) - 1;
        dot.y_last = static_cast<int>(dot.cy + reach) + 1;
    }
    dot_light_level = static_cast<int>(visibility * 256.0f + 0.5f);
}

inline int clampi(int value, int low, int high) {
    return value < low ? low : (value > high ? high : value);
}

// Sets this frame's dirty rectangle and patches. lit: whether the dots show
// (false for the clean-up frame, which only redraws what was lit).
void beginDotsFrame(bool lit) {
    DotsRect now = {0, 0, 0, 0};
    if (lit) {
        now = DotsRect{W, H, 0, 0};
        for (int i = 0; i < kDotCount; ++i) {
            const DotShape &dot = dot_shapes[i];
            now.x0 = dot.x_first < now.x0 ? dot.x_first : now.x0;
            now.y0 = dot.y_first < now.y0 ? dot.y_first : now.y0;
            now.x1 = dot.x_last + 1 > now.x1 ? dot.x_last + 1 : now.x1;
            now.y1 = dot.y_last + 1 > now.y1 ? dot.y_last + 1 : now.y1;
        }
        now.x0 = clampi(now.x0, kDotsX0, kDotsX1) & ~1;
        now.y0 = clampi(now.y0, kDotsY0, kDotsY1) & ~1;
        now.x1 = (clampi(now.x1, kDotsX0, kDotsX1) + 1) & ~1;
        now.y1 = (clampi(now.y1, kDotsY0, kDotsY1) + 1) & ~1;
    }
    DotsRect dirty = now;
    if (!dots_lit_last.empty()) {
        if (dirty.empty()) {
            dirty = dots_lit_last;
        } else {
            dirty.x0 =
                dots_lit_last.x0 < dirty.x0 ? dots_lit_last.x0 : dirty.x0;
            dirty.y0 =
                dots_lit_last.y0 < dirty.y0 ? dots_lit_last.y0 : dirty.y0;
            dirty.x1 =
                dots_lit_last.x1 > dirty.x1 ? dots_lit_last.x1 : dirty.x1;
            dirty.y1 =
                dots_lit_last.y1 > dirty.y1 ? dots_lit_last.y1 : dirty.y1;
        }
    }
    dots_lit_last = now;
    dots_dirty = dirty;
    dots_bottom_first = dirty.y0 > kBandBottom ? dirty.y0 : kBandBottom;

    dots_patch_count = 0;
    if (dirty.empty()) {
        return;
    }
    const int16_t width = static_cast<int16_t>(dirty.x1 - dirty.x0);
    const int top_end = dirty.y1 < kBandTop ? dirty.y1 : kBandTop;
    dots_top_rows = top_end - dirty.y0;
    dots_bottom_rows = dirty.y1 - dots_bottom_first;
    if (top_end > dirty.y0) {
        dots_patch_list[dots_patch_count++] = siri::Patch{
            static_cast<int16_t>(dirty.x0), static_cast<int16_t>(dirty.y0),
            width, static_cast<int16_t>(top_end - dirty.y0),
            reinterpret_cast<const uint16_t *>(dots_top)};
    }
    if (dirty.y1 > dots_bottom_first) {
        dots_patch_list[dots_patch_count++] =
            siri::Patch{static_cast<int16_t>(dirty.x0),
                        static_cast<int16_t>(dots_bottom_first), width,
                        static_cast<int16_t>(dirty.y1 - dots_bottom_first),
                        reinterpret_cast<const uint16_t *>(dots_bottom)};
    }
}

// Where row y of the dirty rectangle is drawn: its first pixel, and the
// step to the next (kBpp upright).
inline TurnedRow dotsRow(int y) {
    const int width = dots_dirty.x1 - dots_dirty.x0;
    if (y < kBandTop) {
        return turnedRow(dots_top, 0, width, dots_top_rows, y - dots_dirty.y0);
    }
    if (y >= kBandBottom) {
        return turnedRow(dots_bottom, 0, width, dots_bottom_rows,
                         y - dots_bottom_first);
    }
    return TurnedRow{bandRow(y - kBandTop) + dots_dirty.x0 * kBandPx, kBandPx};
}

inline const uint8_t *dotsBackgroundRow(int y) {
    return background_buffer
           + (static_cast<size_t>(y) * W + dots_dirty.x0) * kBpp;
}

// Per-core row scratch (kept off the worker task's small stack).
float dot_field_rows[2][kDotsW];
float dot_halo_rows[2][kDotsW];

__attribute__((noinline)) void renderDotRows(int side, int y_begin, int y_end) {
    float *field = dot_field_rows[side];
    float *halo_row = dot_halo_rows[side];
    const int level = dot_light_level;
    const int x0 = dots_dirty.x0;
    const int x1 = dots_dirty.x1;
    const int width = x1 - x0;
    for (int y = y_begin; y < y_end; ++y) {
        memset(field, 0, static_cast<size_t>(width) * sizeof(float));
        memset(halo_row, 0, static_cast<size_t>(width) * sizeof(float));
        const float py = y + 0.5f;
        for (int i = 0; i < kDotCount; ++i) {
            const DotShape &dot = dot_shapes[i];
            if (level == 0 || y < dot.y_first || y > dot.y_last) {
                continue;
            }
            const float dy = py - dot.cy;
            const float dy2 = dy * dy;
            const float half2 = dot.reach2 - dy2;
            if (half2 <= 0.0f) {
                continue;
            }
            const float half = sqrtf(half2);
            const float left = dot.cx - 0.5f - half;
            const float right = dot.cx - 0.5f + half;
            int x = static_cast<int>(left) + 1;
            int x_end = static_cast<int>(right);
            x = x < x0 ? x0 : x;
            x_end = x_end >= x1 ? x1 - 1 : x_end;
            if (x > x_end) {
                continue;
            }
            // u along the row by forward differences.
            const float dx = x + 0.5f - dot.cx;
            float u = dot.k * (dx * dx + dy2);
            float du = dot.k * (2.0f * dx + 1.0f);
            const float ddu = 2.0f * dot.k;
            float *f = field + (x - x0);
            float *h = halo_row + (x - x0);
            const float gain = dot.halo;
            if (gain > 0.0f) {
                for (int n = x_end - x; n >= 0; --n) {
                    const int index = static_cast<int>(u * kDotKernelScale);
                    if (index < kDotKernelSize) {
                        *f += dot_kernel[index];
                        *h += gain * dot_halo[index];
                    }
                    ++f;
                    ++h;
                    u += du;
                    du += ddu;
                }
            } else {
                for (int n = x_end - x; n >= 0; --n) {
                    const int index = static_cast<int>(u * kDotKernelScale);
                    if (index < kDotKernelSize) {
                        *f += dot_kernel[index];
                    }
                    ++f;
                    u += du;
                    du += ddu;
                }
            }
        }

        const uint8_t *bg = dotsBackgroundRow(y);
        const TurnedRow row = dotsRow(y);
        uint8_t *out = row.base;
        const ptrdiff_t step = kRotation == 0 ? kBpp : row.step;
        for (int x = 0; x < width; ++x, bg += kBpp, out += step) {
            int index = static_cast<int>(field[x] * kDotToneScale);
            index = index >= kDotToneSize ? kDotToneSize - 1 : index;
            // Core, then the halo over what the core leaves.
            const int core = dot_tone[index];
            int glow = static_cast<int>(halo_row[x] * 256.0f);
            glow = glow > 256 ? 256 : glow;
            const int light =
                ((core + (((256 - core) * glow) >> 8)) * level) >> 8;
            if (light == 0) {
                out[0] = bg[0];
                out[1] = bg[1];
                out[2] = bg[2];
                continue;
            }
            for (int c = 0; c < 3; ++c) {
                out[c] = static_cast<uint8_t>(
                    bg[c] + (((kDotColor[c] - bg[c]) * light) >> 8));
            }
        }
    }
}

void renderDotsHalf(int side) {
    const int mid = (dots_dirty.y0 + dots_dirty.y1) / 2;
    if (dots_dirty.empty()) {
        return;
    }
    if (side == 0) {
        renderDotRows(0, dots_dirty.y0, mid);
    } else {
        renderDotRows(1, mid, dots_dirty.y1);
    }
}

bool dots_job = false;  // the worker renders dots instead of wave columns

void buildDots() {
    buildDotLuts();
    const size_t top = static_cast<size_t>(kDotsTopRows) * kDotsW * kBpp;
    const size_t bottom = static_cast<size_t>(kDotsBottomRows) * kDotsW * kBpp;
    uint8_t **buffers[2] = {&dots_top, &dots_bottom};
    const size_t sizes[2] = {top, bottom};
    for (int i = 0; i < 2; ++i) {
        if (*buffers[i] == nullptr) {
            *buffers[i] = static_cast<uint8_t *>(heap_caps_malloc(
                sizes[i], MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
        }
        if (*buffers[i] == nullptr) {
            *buffers[i] = static_cast<uint8_t *>(heap_caps_malloc(
                sizes[i], MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        }
    }
    dots_patch_count = 0;
    dots_state = DotsState::Off;
    dots_lit_last = DotsRect{0, 0, 0, 0};
    dots_dirty = DotsRect{0, 0, 0, 0};
}

bool dotsAvailable() { return dots_top != nullptr && dots_bottom != nullptr; }

// One half of the band: its columns, then its side of the rim (the rim at
// band height lies well inside each half, so the halves never overlap).
// While the dots show, renders that half of the dots instead.
void renderHalf(int side) {
    if (dots_job) {
        renderDotsHalf(side);
        return;
    }
    const ColumnJob &job = column_job;
    if (side == 0) {
        renderColumns(accums[0], 0, kSplitX);
    } else {
        renderColumns(accums[1], kSplitX, W);
    }
    drawRimReflection(side, job.flare_strength, job.flare_extent);
    if (job.refresh_patches) {
        if (side == 0) {
            renderPatches(0, patch_split);
        } else {
            renderPatches(patch_split, patch_count);
        }
    }
}

#ifdef __XTENSA__
TaskHandle_t column_worker = nullptr;
TaskHandle_t column_waiter = nullptr;

void columnWorkerTask(void *) {
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        renderHalf(0);
        xTaskNotifyGive(column_waiter);
    }
}

void startColumnWorker() {
    if (column_worker == nullptr) {
        xTaskCreatePinnedToCore(columnWorkerTask, "siri_cols", 4096, nullptr,
                                configMAX_PRIORITIES - 2, &column_worker,
                                1 - xPortGetCoreID());
    }
    column_waiter = xTaskGetCurrentTaskHandle();
    xTaskNotifyGive(column_worker);
}

void waitColumnWorker() { ulTaskNotifyTake(pdTRUE, portMAX_DELAY); }
#else
// Host preview: no second core, run the left half inline.
void startColumnWorker() {}
void waitColumnWorker() { renderHalf(0); }
#endif

// Frames rendered since the waves and flash went to zero; after two full
// passes (the patches refresh only on even frames) the band and patches
// hold the plain glass again and rendering can stop.
int idle_frames = 0;

// run_time: seconds since the current run started (drives the opening,
// closing and flash); time: seconds driving the wave motion.
// Returns whether it drew anything.
bool renderFrame(float run_time, float time) {
    const float opened = easef((run_time - kOpenStart) / kOpenDuration);
    float closed = 0.0f;
    if (kRunSeconds > 0.0f) {
        const float close_start = kRunSeconds - kCloseSeconds;
        closed = kCloseSeconds > 0.0f
                     ? easef((run_time - close_start) / kCloseSeconds)
                     : (run_time >= kRunSeconds ? 1.0f : 0.0f);
    }
    const float opening = opened * (1.0f - closed);
    const float flash =
        kFlashLevel * easef(run_time / kFlashSeconds) * (1.0f - opened);

    if (opening <= 0.0f && flash <= 0.0f) {
        if (idle_frames >= 2) {
            return false;
        }
        ++idle_frames;
    } else {
        idle_frames = 0;
    }

    ColumnJob &job = column_job;
    updateBand(time, opening, job.state);
    job.opening = opening;
    job.flash = flash;
    // Speaking eases in at the end of the first idle and back out when it
    // ends (the blends sit inside the speaking time).
    float speaking = 0.0f;
    if (kSpeakingSeconds > 0.0f) {
        const float blend = minf(kSpeakingBlendSeconds, kSpeakingSeconds * 0.5f);
        const float since = run_time - kIdleSeconds;
        speaking = (kIdleSeconds > 0.0f ? easef(since / blend) : 1.0f)
                   * easef((kSpeakingSeconds - since) / blend);
        if (kIdleAfterSeconds <= 0.0f && since >= kSpeakingSeconds - blend) {
            speaking = 1.0f;  // no idle after: speak until the waves close
        }
    }
    job.ribbon = updateRibbon(time, speaking);
    job.haze_level = 85.0f * (0.35f + 0.65f * job.state.loudness) * opening;
    const BandState &state = job.state;

    float height = 0.0f;
    for (int i = 0; i < kWaveCount; ++i) {
        height = maxf(height, state.waves[i].amplitude);
    }
    const float height_norm = clampf(height / (kMaxWavePx * 0.8f), 0.0f, 1.0f);
    updateGlow(state, opening, height_norm);
    job.flare_strength = opening * (0.30f + 0.70f * height_norm);
    job.flare_extent = 16.0f * kOrbScale + 1.1f * height;

    // The lower-rim patches change slowly: refresh them at most every other
    // frame, and only when the glow colors moved noticeably.
    bool glow_moved = glow_active != patch_glow_active;
    if (glow_active && !glow_moved) {
        for (int i = 0; i < kGlowColors && !glow_moved; ++i) {
            glow_moved = iabs(glow_r[i] - patch_glow_r[i]) > 2
                         || iabs(glow_g[i] - patch_glow_g[i]) > 2
                         || iabs(glow_b[i] - patch_glow_b[i]) > 2;
        }
    }
    job.refresh_patches = (total_frames & 1) == 0 && glow_moved;
    if (job.refresh_patches) {
        memcpy(patch_glow_r, glow_r, sizeof(glow_r));
        memcpy(patch_glow_g, glow_g, sizeof(glow_g));
        memcpy(patch_glow_b, glow_b, sizeof(glow_b));
        patch_glow_active = glow_active;
        patches_changed = true;
    }

    // Left half on the helper core, right half here.
    startColumnWorker();
    renderHalf(1);
    waitColumnWorker();
    return true;
}

void buildScene(uint8_t *background, uint8_t *band, uint32_t seed) {
    background_buffer = background;
    band_buffer = band;
    random_seed = seed;
    total_frames = 0;
    // The band and patches start as the plain glass: no clean-up frames due.
    idle_frames = 2;
    buildLuts();
    buildBackground();
    buildRimWeights();
    if (patch_pool == nullptr) {
        const size_t bytes = static_cast<size_t>(kPatchPoolPx) * kBpp;
        patch_pool = static_cast<uint8_t *>(
            heap_caps_malloc(bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
        if (patch_pool == nullptr) {
            patch_pool = static_cast<uint8_t *>(
                heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        }
    }
    buildPatches();
    buildDots();
    patch_glow_active = false;
    memset(rim_row_touched, 0, sizeof(rim_row_touched));
    copyBackgroundTurned(band_buffer, 0, kBandTop, W, kBandHeight);
}

void renderScene(float time, uint32_t frame_count) {
    total_frames = frame_count;
    patches_changed = false;
    float run_time = time;
    if (kRunSeconds > 0.0f) {
        const float period = kRunSeconds + kDotsSeconds + kPauseSeconds;
        run_time = time - floorf(time / period) * period;
    }

    // Dots: drawn only while the waves are idle; when they end, one frame
    // puts the glass back (still pushed as dots patches) before the
    // lower-rim glow patches return.
    if (dots_state == DotsState::Cleaned) {
        dots_state = DotsState::Off;
    }
    const float dots_time = run_time - kRunSeconds;
    const float visibility = kRunSeconds > 0.0f && dotsAvailable()
                                 ? dotsVisibility(dots_time)
                                 : 0.0f;
    if (dots_state == DotsState::On && visibility <= 0.0f) {
        dot_light_level = 0;
        beginDotsFrame(false);
        dots_job = true;
        startColumnWorker();
        renderHalf(1);
        waitColumnWorker();
        dots_job = false;
        patches_changed = true;
        dots_state = DotsState::Cleaned;
        return;
    }

    const bool waves =
        renderFrame(run_time, kRepeatSameMotion ? run_time : time);
    if (!waves && visibility > 0.0f) {
        dots_state = DotsState::On;
        updateDots(dots_time, visibility);
        beginDotsFrame(true);
        dots_job = true;
        startColumnWorker();
        renderHalf(1);
        waitColumnWorker();
        dots_job = false;
        patches_changed = true;
    }
}

}  // namespace siri27

namespace siri {
namespace {
class Siri27Scene final : public Scene {
public:
    int bandTop() const override { return siri27::kBandTop; }
    int bandHeight() const override { return siri27::kBandHeight; }

    void build(uint16_t *background, uint16_t *band, uint32_t seed) override {
        // RGB888 byte buffers (see siri_scene.h).
        siri27::buildScene(reinterpret_cast<uint8_t *>(background),
                           reinterpret_cast<uint8_t *>(band), seed);
    }

    void render(float time, uint32_t frame_count) override {
        siri27::renderScene(time, frame_count);
    }

    int patches(const Patch *&list) const override {
        // While the fluid dots show, their two patches replace the
        // lower-rim glow patches (which then hold the plain glass).
        if (siri27::dots_state != siri27::DotsState::Off) {
            list = siri27::dots_patch_list;
            return siri27::dots_patch_count;
        }
        list = siri27::patch_list;
        return siri27::patch_count;
    }

    int brightness() const override { return siri27::kDisplayBrightness; }
    bool patchesChanged() const override { return siri27::patches_changed; }
};
}  // namespace

Scene &siri27Scene() {
    static Siri27Scene scene;
    return scene;
}

}  // namespace siri
