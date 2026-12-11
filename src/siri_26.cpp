// Siri 26 renderer, matching the Siri orb (iOS 14 to iOS 26, after Apple's
// own orb film): translucent coloured petals of light that spin and fold
// around a bright white core, inside a dark, barely visible glass sphere.
// Pure RGB888 rendering: build() fills the static frame, renderStreamed()
// renders the orb in strips and hands each to the panel (see siri_scene.h).
// No Arduino/display calls live in this file.
//
// Each petal is a flat shape (a broad lobe or a thin blade) lying in its own
// plane across the core, spun and tilted in 3D. As its plane turns, it
// narrows, folds into a thin line edge-on, then swings over to its other
// side. Lobes keep their colour; blades are white near the core and take
// their colour further out; both glow along their edges. Where lobes
// overlap, their light turns whiter rather than mixing to a new hue.

// The Arduino core builds with -Os; the float loops run much faster at O3
// with fast-math.
#ifdef __XTENSA__
#pragma GCC optimize("O3,fast-math")
#endif

#include <cstdint>
#include <cstddef>
#include <math.h>
#include <string.h>

#ifdef __XTENSA__
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_timer.h>
#endif

#include <esp_heap_caps.h>

#include "pin_config.h"
#include "siri_scene.h"

// The per-pixel render path runs from internal RAM: from flash, it shares the
// 16 KB instruction cache with everything else, and its speed swung with
// code layout.
#ifdef __XTENSA__
#define SIRI26_HOT IRAM_ATTR
#else
#define SIRI26_HOT
#endif

namespace siri26 {

constexpr int W = LCD_WIDTH;
constexpr int H = LCD_HEIGHT;
constexpr float kPi = 3.14159265358979f;
constexpr float kTau = kPi * 2.0f;

// ---------------------------------------------------------------------------
// Look
// ---------------------------------------------------------------------------

// The Arc's domed glass hides everything beyond ~195 px from the centre and
// squeezes the zone from ~170 px outward (see siri_27.cpp). Set the rim at
// 190 px so the glow has room before the visible edge.
constexpr float kOrbScale = 190.0f / 180.0f;
// Panel brightness, 0..255 (hardware dimming of the whole panel, set once
// by the launcher's startup ramp).
constexpr int kDisplayBrightness = 255;

constexpr float kOrbRadius = 180.0f * kOrbScale;
// Leave space between the petal tips and the dome's compressed outer zone.
constexpr float kPetalRadius = 0.88f * kOrbRadius;
// Interpolating lobe rows can extend their light two pixels vertically.
constexpr float kPetalBlendRadius = kPetalRadius + 2.0f;
constexpr float kOrbCx = W * 0.5f;
constexpr float kOrbCy = H * 0.5f;
// Pixel sizes below are for an orb 180 px in radius.
constexpr float kPx = kOrbRadius / 180.0f;

// Background and glass (RGB, 0..255), matched to a screen recording of the
// real orb: black, with a dim teal sphere (the petals tint it further, see
// the rim tint below), a light rim line just inside its edge and a teal
// glow around it.
constexpr float kBackground[3] = {0, 0, 0};
constexpr float kHalo[3] = {4, 13, 15};  // glow just outside the rim
constexpr float kHaloPx = 22.0f * kPx;
constexpr float kGlassTop[3] = {8, 17, 23};  // sphere interior
constexpr float kGlassBottom[3] = {8, 20, 21};
constexpr float kInnerRing[3] = {12, 24, 28};  // soft light inside the rim
constexpr float kInnerRingPx = 10.0f * kPx;
constexpr float kRimTop[3] = {34, 42, 52};  // rim line
constexpr float kRimSide[3] = {28, 38, 44};
constexpr float kRimBottom[3] = {30, 44, 48};
constexpr float kRimPx = 2.0f * kPx;
constexpr float kRimInsetPx = 4.0f * kPx;  // the line's centre, inside the edge

// Petals.
enum class Shape { Blade, Lobe };
struct PetalStyle {
    uint8_t color[3];  // colour away from the core (white near it)
    float gain;        // overall strength
    Shape shape;
    float width;  // half-width at the widest point, fraction of the length
    float bend;   // sideways bend at the tip, fraction of the length
    float reach;  // length, fraction of the orb radius
    float fill;     // brightness inside, relative to the glowing edge
    float glow_px;  // the edge glows within this distance
    float edge_px;  // softness of the outline
    float skew;     // shifts the shape to one side of its axis (0..1): at 1
                    // one edge runs straight out from the core, a swept fan
};
constexpr int kPetalCount = 6;
constexpr PetalStyle kPetalStyles[kPetalCount] = {
    // Broad sheets with directional light and a brighter folded edge.
    // Red, blue, green, teal.
    {{252, 42, 68}, 0.71f, Shape::Lobe, 1.04f, 0.30f, 0.95f, 0.67f, 34.0f, 6.0f,
     0.62f},
    {{36, 119, 255}, 0.81f, Shape::Lobe, 1.08f, -0.30f, 0.96f, 0.67f, 34.0f, 6.0f,
     -0.62f},
    {{34, 226, 146}, 0.66f, Shape::Lobe, 0.99f, 0.35f, 0.93f, 0.67f, 32.0f, 6.0f,
     0.55f},
    {{46, 209, 250}, 0.58f, Shape::Lobe, 0.93f, -0.35f, 0.91f, 0.67f, 32.0f, 6.0f,
     -0.55f},
    // Two bright curved blades with wide shoulders and tapered tips.
    // Cyan, pink-red.
    {{64, 218, 255}, 0.87f, Shape::Blade, 0.25f, 0.52f, 0.96f, 0.77f, 8.0f, 2.5f,
     0.38f},
    {{255, 76, 134}, 0.75f, Shape::Blade, 0.23f, -0.49f, 0.94f, 0.77f, 8.0f, 2.5f,
     -0.38f},
};
// Edge-on, a blade narrows to this tilt factor (a bright line) rather than
// vanishing (see updatePetal).
constexpr float kMinTilt = 0.035f;
// Lobes and blades cross the core: how far they reach past it on the
// far side, as a fraction of their length (0: they start at the core).
constexpr float kPetalTails[kPetalCount] = {0.42f, 0.38f, 0.43f, 0.33f, 0.85f, 0.85f};
// Lobes fold down to a narrow strip and turn over more slowly than blades.
constexpr float kLobeMinTilt = 0.15f;
constexpr float kLobeFlipScale = 0.60f;

// Where lobes overlap, this share of the weaker lobes' light is added as
// grey rather than in their own colour, so overlaps turn whiter instead of
// mixing to a new hue (see computeLobes).
constexpr float kOverlapGrey = 0.3f;

// White core.
constexpr float kCorePx = 18.0f * kPx;      // hot centre
constexpr float kCoreGlowPx = 115.0f * kPx;  // soft glow around it
constexpr float kCoreLevel = 255.0f;
constexpr float kCoreGlowLevel = 140.0f;
// The glow fades out over this range of distances from the centre, so the
// glass near the rim stays dark.
constexpr float kCoreGlowFadePx = 90.0f * kPx;
constexpr float kCoreGlowFadeWidthPx = 70.0f * kPx;
// The core breathes: its light swings between kCoreLow and 1 of the levels
// above, at this speed (rad/s, before kMotionSpeed).
constexpr float kCoreLow = 0.7f;
constexpr float kCoreBreathSpeed = 1.3f;

// Refraction: the glass, and just outside its rim, take the colour of the
// petals that point toward each direction, as a haze over the whole sphere
// that is strongest near the rim (kHazeCentre of that at the centre).
constexpr int kRimBins = 64;              // directions around the rim
constexpr float kRimOutPx = 10.0f * kPx;  // tinted zone outside the rim
constexpr float kHazeCentre = 0.35f;
constexpr float kRimTintGain = 0.55f;
// A petal tints the glass even when its tip is far from the rim (this share
// of its full tint), over its angular spread widened by kTintSpread (rad).
constexpr float kTintFloor = 0.4f;
constexpr float kTintSpread = 0.8f;
// The real glass leans to magenta: the tint's colour balance.
constexpr float kTintBalance[3] = {1.3f, 0.85f, 0.95f};
// Outside the rim, this share of the tint.
constexpr float kTintOutside = 0.35f;

// Motion: each petal spins on screen, tilts and flips, and breathes in
// width, length, bend and brightness, all at its own speeds; the speeds are
// picked from the seed at boot, so the motion never repeats exactly.
constexpr float kSpinSpeed = 0.9f;  // rad/s, on screen
constexpr float kFlipSpeed = 1.1f;  // rad/s, petal plane tilt
// Overall pace: scales every speed above and below (0.78 matches the amount
// of motion in Apple's orb film, averaged over several seeds).
constexpr float kMotionSpeed = 0.78f;

// ---------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------

// The animated area covers the orb; the rest of the screen is static. It is
// rendered in strips of kStripRows rows, each cropped to the orb's width,
// and sent to the panel while the next strip renders (streaming mode, see
// siri_scene.h).
constexpr int kAreaTop =
    (static_cast<int>(kOrbCy - kOrbRadius - kRimOutPx) - 2) & ~1;
constexpr int kAreaBottom =
    (static_cast<int>(kOrbCy + kOrbRadius + kRimOutPx) + 4) & ~1;
constexpr int kAreaHeight = kAreaBottom - kAreaTop;
constexpr int kStripRows = 24;  // even
constexpr int kStripCount = (kAreaHeight + kStripRows - 1) / kStripRows;

// RGB888, 3 bytes (R, G, B) per pixel.
constexpr int kBpp = 3;
uint8_t *background_buffer = nullptr;

struct Strip {
    int16_t row_begin, row_end;  // area rows
    int16_t x_begin, x_end;      // screen columns (even)
    int16_t x_split;             // left part: worker core; right: main core
};
Strip strips[kStripCount];
// Column split between the cores, per strip: the orb's centre plus
// split_offset[n] (even), retuned every frame from how long each side took
// on that strip, so neither core waits long for the other.
constexpr int kCentreSplit = static_cast<int>(kOrbCx + 1.0f) & ~1;
constexpr int kSplitMargin = 32;  // columns each side keeps at least
int split_offset[kStripCount];
// Two strip buffers in DMA-capable internal RAM: one is sent while the
// other renders.
uint8_t *strip_buffers[2] = {nullptr, nullptr};
uint32_t strip_parity = 0;

// Petal tables along the petal's length (a = 0 at the core, 1 at the tip).
constexpr int kLengthSteps = 64;
float petal_profile[kPetalCount][kLengthSteps + 1];  // width, 0..1 (+guard)
float petal_slope[kPetalCount][kLengthSteps];    // its slope along a
float petal_light[kPetalCount][kLengthSteps][3];  // colour and brightness

struct PetalMotion {
    float spin_speed, spin_phase, spin_wobble, spin_wobble_speed;
    float flip_speed, flip_phase;
    float width_speed, width_phase;
    float reach_speed, reach_phase;
    float bend_speed, bend_phase;
    float level_speed, level_phase;
};
PetalMotion petal_motion[kPetalCount];

// Per frame: linear maps from a screen offset (dx, dy) to the petal's own
// coordinates: a along its length (0..1), b across it (in lengths).
struct PetalFrame {
    float ax, ay, bx, by;
    float width;  // half-width at the widest point, in b units
    float bend;   // b offset at the tip, in b units
    float end_scale;  // a distance -> fraction of edge_px (soft ends)
    float strength;   // at the glowing edge
    float skew;       // centre-line offset, in widths
    // Per step along the petal (this frame): b distance -> fraction of the
    // edge softness and of the glow width, with the outline's slope.
    float edge_k[kLengthSteps];
    float glow_k[kLengthSteps];
    // Brightness: (inner + edge_gain * rim^2) at full edge.
    float inner;
    float edge_gain;
    float light_across;  // brightness gradient across the lobe
    // Bounds of b (incl. bend and skew), in widths at the widest point.
    float b_low, b_high;
    // Lobes and some blades also reach back through the core: a runs from
    // a_low (<= 0). For a lobe, tail_scale maps a to the position along its
    // outline; for a blade, the back part is the front mirrored, shortened
    // by tail_scale.
    float a_low;
    float tail_scale;  // 1 / the tail's length, in petal lengths
    float rim_angle;   // screen angle of the outer part of the petal
    float rim_spread;  // angular width of its reflection
    float rim_reach;   // approximate distance of the tip from the core
    float reach_r2;
    const float *profile;
    const float (*light)[3];
};
PetalFrame petal_frame[kPetalCount];

// Light is fixed point through the pipeline: kLightScale units per level
// of the 0..255 screen range, in 16 bits, saturating.
using Light = uint16_t;
constexpr int kLightShift = 4;
constexpr float kLightScale = 1 << kLightShift;

inline Light toLight(float value) {
    const float scaled = value * kLightScale;
    return scaled >= 65535.0f ? 65535 : (scaled <= 0.0f ? 0 : static_cast<Light>(scaled));
}

inline Light satLight(uint32_t value) { return value > 65535 ? 65535 : static_cast<Light>(value); }

// Rim colour per direction, this frame (one guard entry repeats the first).
Light rim_tint_light[kRimBins + 1][3];

// The light (core, petals, rim tint) is smooth, so it is computed on a grid
// of every second pixel and row and interpolated at full resolution; the
// sharp details (glass, rim line) come from the static background. The
// lobes, softer still, are computed on every fourth row only (lobe rows) and
// interpolated between them.
// Low-resolution sample i sits at pixel x = 2 i, row j at area row 2 j;
// lobe row q at area row 4 q.
constexpr int kLowW = W / 2 + 2;

// Everything that depends only on the distance from the orb centre, by
// squared distance in steps of kRadialDiv px^2.
constexpr float kOuterRadius = kOrbRadius + kRimOutPx;
constexpr float kOuterR2 = kOuterRadius * kOuterRadius;
constexpr float kRadialDiv = 16.0f;
constexpr int kRadialSize = static_cast<int>(kOuterR2 / kRadialDiv) + 2;
struct Radial {
    Light core;      // white core light
    uint8_t rim;     // rim tint weight, 0..255
};
Radial radial_lut[kRadialSize];
// Twice the orb centre's coordinates, minus one: a low-resolution sample's
// doubled offset from the centre is 4 i - kCentre2 (likewise for rows), so
// the radial index is computed in integers.
constexpr int kCentre2 = static_cast<int>(2.0f * kOrbCx) - 1;
static_assert(kOrbCx == kOrbCy, "the integer radial index assumes a centred orb");

// Direction of each low-resolution sample from the orb centre, in 256ths of
// a turn, offset so that angle / 4 is the rim tint position.
constexpr int kLowRows = kAreaHeight / 2 + 2;
uint8_t low_angle[kLowRows][kLowW];
struct SampleSpan {
    uint16_t begin, end;
};
SampleSpan light_spans[kLowRows];
SampleSpan petal_spans[kLowRows];

// Each core keeps its last two low-resolution and lobe rows (keyed by row
// index, reset every frame), so rows shared by neighbouring output rows or
// strips are computed once. Each entry holds samples [lo, hi): when the
// split moves between strips, a shared row is extended rather than redone
// (a sample's light does not depend on the range it was computed in).
template <int kWidth>
struct RowCache {
    int index[2];
    int lo[2], hi[2];
    Light rows[2][kWidth * 3];
};
RowCache<kLowW> low_cache[2];
RowCache<kLowW> lobe_cache[2];

// Per-core scratch (kept off the worker task's small stack).
float blade_rows[2][kLowW * 3];
float lobe_scratch[2][kLowW * 3];
float lobe_peak[2][kLowW * 3];
Light blend_rows[2][kLowW * 3];

// The core's light this frame, in 256ths.
uint32_t core_gain = 256;

uint32_t random_state = 1;

float randomUnit() {
    random_state ^= random_state << 13;
    random_state ^= random_state >> 17;
    random_state ^= random_state << 5;
    return static_cast<float>(random_state & 0xFFFFFF) / 16777216.0f;
}

float randomRange(float low, float high) {
    return low + (high - low) * randomUnit();
}

inline float clamp01(float value) {
    return value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
}

inline float smooth(float value) {
    value = clamp01(value);
    return value * value * (3.0f - 2.0f * value);
}

inline float mixf(float a, float b, float t) { return a + (b - a) * t; }

inline uint8_t toByte(float value) {
    return value <= 0.0f ? 0 : (value >= 255.0f ? 255 : static_cast<uint8_t>(value + 0.5f));
}

// Fast 1 / x for x > 0, about 0.01% off.
inline float recip(float x) {
    union {
        float f;
        uint32_t u;
    } v = {x};
    v.u = 0x7EF311C7 - v.u;
    float r = v.f;
    r = r * (2.0f - x * r);
    r = r * (2.0f - x * r);
    return r;
}

// Fast atan2 in turns (0..1), within ~0.001 turn.
inline float turns(float y, float x) {
    const float ax = fabsf(x);
    const float ay = fabsf(y);
    const float lo = ax < ay ? ax : ay;
    const float hi = ax < ay ? ay : ax;
    const float q = lo * recip(hi + 1e-6f);
    const float q2 = q * q;
    // atan(q) / tau for q in [0, 1].
    float t = q * (0.159154f + q2 * (-0.0517f + q2 * 0.0175f));
    if (ay > ax) t = 0.25f - t;
    if (x < 0.0f) t = 0.5f - t;
    if (y < 0.0f) t = 1.0f - t;
    return t;
}

// ---------------------------------------------------------------------------
// Static frame: background, halo and glass
// ---------------------------------------------------------------------------

void glassPixel(float x, float y, float out[3]) {
    const float dx = x - kOrbCx;
    const float dy = y - kOrbCy;
    const float r = sqrtf(dx * dx + dy * dy);
    const float inside = r - kOrbRadius;  // < 0 inside the sphere

    if (inside > 0.0f) {
        const float halo = expf(-inside / kHaloPx);
        for (int c = 0; c < 3; ++c) {
            out[c] = mixf(kBackground[c], kHalo[c], halo);
        }
    } else {
        const float t = clamp01((dy / kOrbRadius + 1.0f) * 0.5f);
        const float ring = expf(inside / kInnerRingPx);
        for (int c = 0; c < 3; ++c) {
            const float glass = mixf(kGlassTop[c], kGlassBottom[c], smooth(t));
            out[c] = mixf(glass, kInnerRing[c], ring);
        }
    }

    // Thin rim line, its colour drifting around the circle.
    const float line_at = inside + kRimInsetPx;
    const float line = expf(-(line_at * line_at) / (kRimPx * kRimPx));
    if (line > 0.002f) {
        const float angle = atan2f(dy, dx);  // 0 = right, pi/2 = bottom
        const float top_left = 0.5f + 0.5f * cosf(angle + 2.2f);
        const float bottom = clamp01(sinf(angle)) * (1.0f - top_left);
        for (int c = 0; c < 3; ++c) {
            float rim = mixf(kRimSide[c], kRimTop[c], top_left);
            rim = mixf(rim, kRimBottom[c], bottom);
            out[c] = mixf(out[c], rim, line);
        }
    }
}

void buildPetals() {
    for (int k = 0; k < kPetalCount; ++k) {
        const PetalStyle &style = kPetalStyles[k];
        float peak = 0.0f;
        // Entry i is at a = i / (kLengthSteps - 1); the last is a guard.
        petal_profile[k][kLengthSteps] = 0.0f;
        for (int i = 0; i < kLengthSteps; ++i) {
            const float a = static_cast<float>(i) / (kLengthSteps - 1);
            // Blades: narrow at the core, widest a third of the way out, a
            // long sharp tip. Lobes: rounded, wide most of their length.
            const float g = style.shape == Shape::Blade
                                ? powf(a, 0.45f) * powf(1.0f - a, 1.05f)
                                : powf(a, 0.55f) * powf(1.0f - a, 0.48f);
            petal_profile[k][i] = g;
            peak = g > peak ? g : peak;
        }
        for (int i = 0; i < kLengthSteps; ++i) {
            petal_profile[k][i] /= peak;
        }
        for (int i = 0; i < kLengthSteps; ++i) {
            const int prev = i > 0 ? i - 1 : 0;
            const int next = i < kLengthSteps - 1 ? i + 1 : kLengthSteps - 1;
            // Ends: the shape closes there, so the slope is steep.
            const float rise = (i == 0 || i == kLengthSteps - 1)
                                   ? petal_profile[k][i] * kLengthSteps
                                   : (petal_profile[k][next] - petal_profile[k][prev])
                                         * kLengthSteps / (next - prev);
            petal_slope[k][i] = fabsf(rise);
        }

        for (int i = 0; i < kLengthSteps; ++i) {
            const float a = (i + 0.5f) / kLengthSteps;
            // Blades turn from white to their tint away from the core; lobes
            // keep their colour throughout (the core's glow whitens them).
            const float colour = style.shape == Shape::Blade
                                     ? smooth((a - 0.04f) / 0.34f)
                                     : 1.0f;
            const float body = 0.8f + 0.4f * (1.0f - a);
            for (int c = 0; c < 3; ++c) {
                petal_light[k][i][c] =
                    body * mixf(240.0f, static_cast<float>(style.color[c]), colour);
            }
        }
    }
}

SampleSpan circleSpan(float dy, float radius_squared) {
    const float dy2 = dy * dy;
    if (dy2 >= radius_squared) {
        return {0, 0};
    }
    const float span = sqrtf(radius_squared - dy2);
    const int end = static_cast<int>((kOrbCx + span) * 0.5f) + 2;
    return {static_cast<uint16_t>((kOrbCx - span) * 0.5f),
            static_cast<uint16_t>(end)};
}

void buildScene(uint8_t *background, uint32_t seed) {
    background_buffer = background;
    random_state = seed == 0 ? 1 : seed;

    // Supersample 2x2 so the thin rim line stays smooth.
    for (int y = 0; y < H; ++y) {
        uint8_t *out = background + static_cast<size_t>(y) * W * kBpp;
        for (int x = 0; x < W; ++x, out += kBpp) {
            float sum[3] = {0, 0, 0};
            for (int s = 0; s < 4; ++s) {
                float pixel[3];
                glassPixel(x + 0.25f + 0.5f * (s & 1), y + 0.25f + 0.5f * (s >> 1), pixel);
                for (int c = 0; c < 3; ++c) {
                    sum[c] += pixel[c];
                }
            }
            for (int c = 0; c < 3; ++c) {
                out[c] = toByte(sum[c] * 0.25f);
            }
        }
    }
    // Strips: each cropped to the widest row of the orb it crosses.
    size_t strip_bytes = 0;
    for (int n = 0; n < kStripCount; ++n) {
        Strip &strip = strips[n];
        strip.row_begin = n * kStripRows;
        strip.row_end = strip.row_begin + kStripRows < kAreaHeight
                            ? strip.row_begin + kStripRows
                            : kAreaHeight;
        float nearest = 1e9f;  // |dy| of the strip row nearest the centre
        for (int row = strip.row_begin; row < strip.row_end; ++row) {
            const float dy = fabsf(kAreaTop + row + 0.5f - kOrbCy);
            nearest = dy < nearest ? dy : nearest;
        }
        const float half =
            nearest < kOuterRadius ? sqrtf(kOuterR2 - nearest * nearest) : 0.0f;
        int x0 = (static_cast<int>(kOrbCx - half) - 2) & ~1;
        int x1 = (static_cast<int>(kOrbCx + half) + 4) & ~1;
        x0 = x0 < 0 ? 0 : x0;
        x1 = x1 > W ? W : x1;
        strip.x_begin = x0;
        strip.x_end = x1;
        strip.x_split = kCentreSplit < x0 ? x0 : (kCentreSplit > x1 ? x1 : kCentreSplit);
        const size_t bytes =
            static_cast<size_t>(strip.row_end - strip.row_begin) * (x1 - x0) * kBpp;
        strip_bytes = bytes > strip_bytes ? bytes : strip_bytes;
    }
    for (int i = 0; i < 2; ++i) {
        strip_buffers[i] = static_cast<uint8_t *>(
            heap_caps_malloc(strip_bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
    }

    for (int i = 0; i < kRadialSize; ++i) {
        const float r = sqrtf((i + 0.5f) * kRadialDiv);
        Radial &e = radial_lut[i];
        e.core = toLight(kCoreLevel * expf(-(r * r) / (kCorePx * kCorePx))
                         + kCoreGlowLevel * expf(-r / (kCoreGlowPx * 0.45f))
                               * (1.0f - smooth((r - kCoreGlowFadePx) / kCoreGlowFadeWidthPx)));
        const float inside = r - kOrbRadius;
        float rim = inside < 0.0f
                        ? kHazeCentre
                              + (1.0f - kHazeCentre)
                                    * smooth((r - 0.25f * kOrbRadius) / (0.72f * kOrbRadius))
                        : kTintOutside * expf(-inside / (kRimOutPx * 0.4f));
        // Taper the outer end of the tinted zone to zero.
        rim *= smooth((kOuterRadius - r) / (4.0f * kPx));
        e.rim = static_cast<uint8_t>(255.0f * clamp01(rim) + 0.5f);
    }

    for (int j = 0; j < kLowRows; ++j) {
        const float dy = kAreaTop + 2 * j + 0.5f - kOrbCy;
        light_spans[j] = circleSpan(dy, kOuterR2);
        petal_spans[j] = circleSpan(dy, kPetalBlendRadius * kPetalBlendRadius);
        for (int i = 0; i < kLowW; ++i) {
            const float dx = 2.0f * i + 0.5f - kOrbCx;
            const int angle = static_cast<int>(floorf(turns(dy, dx) * 256.0f - 2.0f + 0.5f));
            low_angle[j][i] = static_cast<uint8_t>(angle & 255);
        }
    }

    buildPetals();
    for (int k = 0; k < kPetalCount; ++k) {
        PetalMotion &m = petal_motion[k];
        const float direction = (k & 1) ? -1.0f : 1.0f;
        m.spin_speed = direction * kSpinSpeed * randomRange(0.45f, 1.0f);
        m.spin_phase = randomRange(0.0f, kTau);
        m.spin_wobble = randomRange(0.3f, 0.9f);
        m.spin_wobble_speed = randomRange(0.4f, 0.9f);
        if (k == 1) {
            // The blue lobe follows the red one half a turn behind, at
            // nearly its speed, so the two seldom overlap (where they do,
            // their light adds up to violet).
            const PetalMotion &red = petal_motion[0];
            m.spin_speed = red.spin_speed * randomRange(0.9f, 1.1f);
            m.spin_phase = red.spin_phase + kPi;
            m.spin_wobble_speed = red.spin_wobble_speed;
            m.spin_wobble = red.spin_wobble;
        }
        m.flip_speed = kFlipSpeed * randomRange(0.5f, 1.0f) * (k % 3 == 1 ? -1.0f : 1.0f);
        m.flip_phase = randomRange(0.0f, kTau);
        m.width_speed = randomRange(0.5f, 1.1f);
        m.width_phase = randomRange(0.0f, kTau);
        m.reach_speed = randomRange(0.3f, 0.8f);
        m.reach_phase = randomRange(0.0f, kTau);
        m.bend_speed = randomRange(0.4f, 1.0f);
        m.bend_phase = randomRange(0.0f, kTau);
        m.level_speed = randomRange(0.3f, 0.7f);
        m.level_phase = randomRange(0.0f, kTau);
    }
}

// ---------------------------------------------------------------------------
// Animation
// ---------------------------------------------------------------------------

void updatePetal(int k, float time) {
    const PetalStyle &style = kPetalStyles[k];
    const PetalMotion &m = petal_motion[k];
    PetalFrame &f = petal_frame[k];

    const float spin = m.spin_phase + m.spin_speed * time
                       + m.spin_wobble * sinf(m.spin_wobble_speed * time);
    // The petal's plane turns over: `turn` passes smoothly through zero when
    // it is edge-on. Its width follows |turn| down to a floor (a thin line
    // for blades, a narrow lobe for lobes), and its bend and skew lean with
    // the sign of `turn` (side), so a turning petal swings across smoothly.
    const bool lobe = style.shape == Shape::Lobe;
    const float turn =
        cosf(m.flip_phase + m.flip_speed * (lobe ? kLobeFlipScale : 1.0f) * time);
    const float floor_tilt = lobe ? kLobeMinTilt : kMinTilt;
    const float tilt = sqrtf(turn * turn + floor_tilt * floor_tilt);  // > 0
    const float side = turn / tilt;                                    // -1..1
    float reach = kOrbRadius * style.reach
                  * (0.88f + 0.12f * sinf(m.reach_phase + m.reach_speed * time));
    const float width =
        style.width * (0.8f + 0.25f * sinf(m.width_phase + m.width_speed * time));
    const float bend = side * style.bend * sinf(m.bend_phase + m.bend_speed * time) * 1.4f;
    const float skew = side * style.skew;
    const float level =
        style.gain * (0.8f + 0.2f * sinf(m.level_phase + m.level_speed * time));

    f.profile = petal_profile[k];
    f.a_low = -kPetalTails[k];
    const float start = lobe ? f.a_low : 0.0f;
    const float da = (1.0f - start) / (kLengthSteps - 1);
    // Fit the projected outline inside the glass before rasterizing it.
    // A mirrored blade tail is shorter than its front, so the front bounds both.
    float outline_r2 = 0.0f;
    for (int i = 0; i < kLengthSteps; ++i) {
        const float a = start + i * da;
        const float half = width * f.profile[i];
        const float b = (fabsf(bend * a * a + skew * half) + half) * tilt;
        const float r2 = a * a + b * b;
        outline_r2 = r2 > outline_r2 ? r2 : outline_r2;
    }
    // Width is interpolated linearly. Allow for the quadratic bend between samples.
    const float outline_radius = sqrtf(outline_r2) + 0.25f * fabsf(bend) * tilt * da * da;
    if (reach * outline_radius > kPetalRadius) {
        reach = kPetalRadius / outline_radius;
    }

    // Screen offset -> petal coordinates: rotate by -spin, undo the tilt
    // (which squashes the b axis), normalise by the petal's length.
    const float cs = cosf(spin);
    const float sn = sinf(spin);
    f.ax = cs / reach;
    f.ay = sn / reach;
    f.bx = -sn / (reach * tilt);
    f.by = cs / (reach * tilt);
    f.width = width;
    f.bend = bend;
    f.skew = skew;

    // Edge-on petals gather their light into a thin line.
    f.strength = level / (0.55f + 0.45f * tilt);

    // b changes by |grad b| per px across the petal, so a b distance over it
    // is a distance in px.
    const float grad_b = 1.0f / (reach * tilt);
    const float edge_scale = 1.0f / (grad_b * style.edge_px * kPx);
    // a changes by 1 / reach per px along the petal.
    f.end_scale = reach / (style.edge_px * kPx);
    const float glow_scale = 1.0f / (grad_b * style.glow_px * kPx);
    // Across the outline, distance grows with b (|grad b| per px) and,
    // where the width changes, with a (|grad a| = tilt |grad b|).
    // The outline is b = bend a^2 + (skew +- 1) width profile(a); its slope
    // along a, weighted by |grad a| / |grad b| = tilt.
    float slope_scale = width * (1.0f + fabsf(skew)) * tilt;
    if (lobe) {
        // The lobe's outline is stretched over 1 + tail lengths.
        slope_scale /= 1.0f + kPetalTails[k];
    }
    const float bend_slope = 2.0f * fabsf(bend) * tilt;
    const float *slope = petal_slope[k];
    for (int i = 0; i < kLengthSteps; ++i) {
        const float a = static_cast<float>(i) / (kLengthSteps - 1);
        const float q = slope_scale * slope[i] + bend_slope * a;
        const float e = 1.0f / sqrtf(1.0f + q * q);
        f.edge_k[i] = e * edge_scale;
        f.glow_k[i] = e * glow_scale;
    }
    f.inner = f.strength * style.fill;
    f.edge_gain = f.strength * (1.0f - style.fill);
    // The bright side follows the fold as the sheet turns over.
    f.light_across =
        lobe ? 0.52f * side * copysignf(1.0f, style.skew) / width : 0.0f;
    // The shape spans b in [(skew - 1), (skew + 1)] x width x profile, plus
    // the bend (0 at the core, bend at the tip).
    const float skew_low = skew - 1.0f < 0.0f ? skew - 1.0f : 0.0f;
    const float skew_high = skew + 1.0f > 0.0f ? skew + 1.0f : 0.0f;
    f.b_low = (bend < 0.0f ? bend : 0.0f) + skew_low * width;
    f.b_high = (bend > 0.0f ? bend : 0.0f) + skew_high * width;

    const float tip_bend = bend * tilt;
    f.rim_angle = spin + atanf(0.75f * tip_bend + 0.55f * skew * width * tilt);
    f.rim_spread = 0.22f + 0.85f * width * tilt;
    f.rim_reach = reach * sqrtf(1.0f + tip_bend * tip_bend);
    const float reach_px = reach * outline_radius;
    f.reach_r2 = reach_px * reach_px;
    f.light = petal_light[k];
    if (lobe) {
        // The outline spans [a_low, 1]: position along it per a.
        f.tail_scale = 1.0f / (1.0f - f.a_low);
    } else {
        f.tail_scale = kPetalTails[k] > 0.0f ? 1.0f / kPetalTails[k] : 1.0f;
    }
}

// Rim colour: for each direction around the rim, the light of the petals
// that point that way, stronger the closer their tips come to the glass.
void updateRimTint() {
    float raw[kRimBins][3];
    memset(raw, 0, sizeof(raw));
    for (int k = 0; k < kPetalCount; ++k) {
        const PetalFrame &f = petal_frame[k];
        const float near =
            (kTintFloor + (1.0f - kTintFloor) * smooth((f.rim_reach / kOrbRadius - 0.59f) / 0.35f))
            * f.strength;
        const float *light = f.light[kLengthSteps * 3 / 4];
        for (int j = 0; j < kRimBins; ++j) {
            const float angle = (j + 0.5f) * kTau / kRimBins;
            float delta = fmodf(angle - f.rim_angle, kTau);
            delta = delta < 0.0f ? delta + kTau : delta;
            delta = delta > kPi ? kTau - delta : delta;
            const float weight =
                near * smooth(1.0f - delta / (f.rim_spread * 1.6f + kTintSpread));
            if (weight > 0.0f) {
                for (int c = 0; c < 3; ++c) {
                    raw[j][c] += light[c] * weight;
                }
            }
        }
    }
    // Soften across neighbouring directions.
    for (int j = 0; j < kRimBins; ++j) {
        const float *prev = raw[(j + kRimBins - 1) % kRimBins];
        const float *next = raw[(j + 1) % kRimBins];
        for (int c = 0; c < 3; ++c) {
            rim_tint_light[j][c] = toLight(
                kRimTintGain * kTintBalance[c]
                * (0.25f * prev[c] + 0.5f * raw[j][c] + 0.25f * next[c]));
        }
    }
    for (int c = 0; c < 3; ++c) {
        rim_tint_light[kRimBins][c] = rim_tint_light[0][c];
    }
}

// Narrows [lo, hi] (screen dx) to where slope * dx + offset > 0.
inline void clipHalfPlane(float slope, float offset, float &lo, float &hi) {
    if (slope > 1e-9f) {
        const float x = -offset / slope;
        lo = x > lo ? x : lo;
    } else if (slope < -1e-9f) {
        const float x = -offset / slope;
        hi = x < hi ? x : hi;
    } else if (offset <= 0.0f) {
        hi = lo - 1.0f;
    }
}

// Adds petal f's light to acc over samples [n0, n1) of the row at offset dy
// from the core, sample n at pixel x = step n, visiting only the part of the
// row between the petal's four bounding lines (a_low < a < 1 and |b| within
// its width, skew and bend).
// Widens [lo, hi) to the samples it visited.
// Lobes (kLobe) span the core: their outline runs from a_low to 1 without a
// pinch at the core. They also keep each channel's strongest single lobe
// in peak. Blades mirror their front behind the core.
template <bool kLobe>
SIRI26_HOT void addPetal(const PetalFrame &f, float dy, int step, int n0, int n1, float *acc,
              float *peak, int &touched_lo, int &touched_hi) {
    const float ca = f.ay * dy;
    const float cb = f.by * dy;
    const float fstep = static_cast<float>(step);
    float lo = fstep * n0 + 0.5f - kOrbCx;
    float hi = fstep * (n1 - 1) + 0.5f - kOrbCx;
    clipHalfPlane(f.ax, ca - f.a_low, lo, hi);
    clipHalfPlane(-f.ax, 1.0f - ca, lo, hi);
    clipHalfPlane(f.bx, cb - f.b_low, lo, hi);
    clipHalfPlane(-f.bx, f.b_high - cb, lo, hi);
    if (hi < lo) {
        return;
    }
    const float inv_step = 1.0f / fstep;
    int first = static_cast<int>(ceilf((lo + kOrbCx - 0.5f) * inv_step));
    int last = static_cast<int>(floorf((hi + kOrbCx - 0.5f) * inv_step)) + 1;
    first = first < n0 ? n0 : first;
    last = last > n1 ? n1 : last;
    if (last <= first) {
        return;
    }
    touched_lo = first < touched_lo ? first : touched_lo;
    touched_hi = last > touched_hi ? last : touched_hi;

    // a and b come straight from the sample's offset (exact in float), so
    // a sample's light does not depend on where the run started (the
    // strip's edge or the cores' split).
    float dx = fstep * first + 0.5f - kOrbCx;
    const float ax = f.ax;
    const float bx = f.bx;
    const float width = f.width;
    const float bend = f.bend;
    const float skew = f.skew;
    const float inner = f.inner;
    const float edge_gain = f.edge_gain;
    const float a_low = f.a_low;
    const float tail_scale = f.tail_scale;
    const float end_scale = f.end_scale;
    const float *edge_k = f.edge_k;
    const float *glow_k = f.glow_k;
    const float *profile = f.profile;
    const float(*light)[3] = f.light;
    float *out = acc + first * 3;

    for (int n = first; n < last; ++n, dx += fstep, out += 3) {
        const float a = ax * dx + ca;
        const float b = bx * dx + cb;
        if (a <= a_low || a >= 1.0f) {
            continue;
        }
        // Position along the outline: lobes, from the tail end (a_low) to
        // the tip; blades, behind the core, the front mirrored and
        // shortened.
        const float a_pos = kLobe ? (a - a_low) * tail_scale
                                  : (a < 0.0f ? -a * tail_scale : a);
        const float a_bend = kLobe ? a : a_pos;
        // Width along the petal, interpolated between table steps.
        const float pos = a_pos * (kLengthSteps - 1);
        const int at = static_cast<int>(pos);
        const float g = profile[at] + (profile[at + 1] - profile[at]) * (pos - at);
        const float half = width * g;
        const float off = b - bend * a_bend * a_bend - skew * half;
        const float d = half - fabsf(off);
        if (d <= 0.0f) {
            continue;
        }
        // Distance to the outline, as fractions of the edge softness and of
        // the glow width (tables include the outline's slope).
        // Soft outline: across it, and at the petal's two ends.
        const float to_end = a - a_low < 1.0f - a ? a - a_low : 1.0f - a;
        const float side_edge = d * edge_k[at];
        const float end_edge = to_end * end_scale;
        const float edge = side_edge < end_edge ? side_edge : end_edge;
        const float glow = d * glow_k[at];
        // From the edge's full strength down to the fill further inside.
        const float rim = glow < 1.0f ? 1.0f - glow : 0.0f;
        const float fill = kLobe ? inner * (0.78f + off * f.light_across) : inner;
        const float alpha = (edge < 1.0f ? edge : 1.0f) * (fill + edge_gain * rim * rim);
        // Colour by the distance from the core (white near it).
        const float *l = kLobe ? light[static_cast<int>((a < 0.0f ? -a : a) * (kLengthSteps - 1))]
                               : light[at];
        const float v0 = l[0] * alpha, v1 = l[1] * alpha, v2 = l[2] * alpha;
        out[0] += v0;
        out[1] += v1;
        out[2] += v2;
        if (kLobe) {
            float *p = peak + (out - acc);
            p[0] = v0 > p[0] ? v0 : p[0];
            p[1] = v1 > p[1] ? v1 : p[1];
            p[2] = v2 > p[2] ? v2 : p[2];
        }
    }
}

// The lobes over samples [n0, n1) of the row at offset dy, on a grid of the
// given step, into dst (zero where no lobe reaches).
SIRI26_HOT void computeLobes(int side, float dy, int step, int n0, int n1, Light *dst) {
    float *scratch = lobe_scratch[side];
    memset(scratch + n0 * 3, 0, sizeof(float) * (n1 - n0) * 3);
    float *peak = lobe_peak[side];
    memset(peak + n0 * 3, 0, sizeof(float) * (n1 - n0) * 3);
    int lo = n1, hi = n0;
    for (int k = 0; k < kPetalCount; ++k) {
        const PetalFrame &f = petal_frame[k];
        if (kPetalStyles[k].shape == Shape::Lobe && dy * dy < f.reach_r2) {
            addPetal<true>(f, dy, step, n0, n1, scratch, peak, lo, hi);
        }
    }
    // Where lobes overlap, each channel keeps its strongest lobe, and the
    // rest of their light is added mostly as grey (kOverlapGrey): overlaps
    // turn whiter instead of mixing to a new hue (pink over blue reads as
    // pale pink, not violet).
    for (int n = lo; n < hi; ++n) {
        const float *sum = scratch + n * 3;
        const float *top = peak + n * 3;
        const float grey = ((sum[0] - top[0]) + (sum[1] - top[1]) + (sum[2] - top[2]))
                           * (1.0f / 3.0f);
        Light *out = dst + n * 3;
        for (int c = 0; c < 3; ++c) {
            out[c] = toLight(top[c] + kOverlapGrey * grey
                             + (1.0f - kOverlapGrey) * (sum[c] - top[c]));
        }
    }
}

// Lobe row q (area row 4 q) on the low-resolution columns [i0, i1).
// Not inlined: cachedRow calls it from several places, and copies of it
// would crowd the instruction cache.
__attribute__((noinline)) SIRI26_HOT void computeLobeRow(int side, int q, int i0, int i1, Light *dst) {
    memset(dst + i0 * 3, 0, sizeof(Light) * (i1 - i0) * 3);
    const float dy = kAreaTop + 4 * q + 0.5f - kOrbCy;
    const SampleSpan span = light_spans[2 * q];
    const int n0 = span.begin > i0 ? span.begin : i0;
    const int n1 = span.end < i1 ? span.end : i1;
    if (n0 < n1) {
        computeLobes(side, dy, 2, n0, n1, dst);
    }
}

// Cached row lookup over samples [i0, i1): computes what the entry for row
// `index` lacks, or the whole range into the entry not holding `keep`.
// compute(row, a, b) fills samples [a, b) of row.
template <int kWidth, typename Compute>
const Light *cachedRow(RowCache<kWidth> &cache, int index, int keep, int i0, int i1,
                       Compute compute) {
    for (int e = 0; e < 2; ++e) {
        if (cache.index[e] == index) {
            if (i0 < cache.lo[e]) {
                compute(cache.rows[e], i0, cache.lo[e]);
                cache.lo[e] = i0;
            }
            if (i1 > cache.hi[e]) {
                compute(cache.rows[e], cache.hi[e], i1);
                cache.hi[e] = i1;
            }
            return cache.rows[e];
        }
    }
    const int e = cache.index[0] == keep ? 1 : 0;
    cache.index[e] = index;
    cache.lo[e] = i0;
    cache.hi[e] = i1;
    compute(cache.rows[e], i0, i1);
    return cache.rows[e];
}

// Low-resolution light of row j over samples [i0, i1): core, rim tint,
// blades, and the lobes interpolated from the lobe rows. Not inlined, like
// computeLobeRow.
__attribute__((noinline)) SIRI26_HOT void computeLowRow(int side, int j, int i0, int i1, Light *dst) {
    memset(dst + i0 * 3, 0, sizeof(Light) * (i1 - i0) * 3);
    const float dy = kAreaTop + 2 * j + 0.5f - kOrbCy;
    const SampleSpan span = light_spans[j];
    const int n0 = span.begin > i0 ? span.begin : i0;
    const int n1 = span.end < i1 ? span.end : i1;
    if (n0 >= n1) {
        return;
    }

    // Core and rim tint, from the distance (integer index) and direction.
    const int y2 = 2 * kAreaTop + 4 * j - kCentre2;
    const int yy = y2 * y2;
    const uint8_t *angles = low_angle[j];
    for (int i = n0; i < n1; ++i) {
        const int x2 = 4 * i - kCentre2;
        const int index = (x2 * x2 + yy) >> 6;  // d^2 / kRadialDiv
        Light *out = dst + i * 3;
        if (index >= kRadialSize) {
            continue;
        }
        const Radial &e = radial_lut[index];
        const uint32_t core = (e.core * core_gain) >> 8;
        uint32_t r = core, g = core, b = core;
        if (e.rim != 0) {
            const int angle = angles[i];
            const Light *t0 = rim_tint_light[angle >> 2];
            const Light *t1 = t0 + 3;
            const int frac = angle & 3;
            const int w = e.rim;
            r += ((t0[0] * 4 + (t1[0] - t0[0]) * frac) * w) >> 10;
            g += ((t0[1] * 4 + (t1[1] - t0[1]) * frac) * w) >> 10;
            b += ((t0[2] * 4 + (t1[2] - t0[2]) * frac) * w) >> 10;
        }
        out[0] = satLight(r);
        out[1] = satLight(g);
        out[2] = satLight(b);
    }
    const SampleSpan petals = petal_spans[j];
    const int p0 = petals.begin > n0 ? petals.begin : n0;
    const int p1 = petals.end < n1 ? petals.end : n1;
    if (p0 >= p1) {
        return;
    }

    // Lobes, from the lobe rows above and below (q and, on odd rows, q + 1).
    const int q = j >> 1;
    RowCache<kLowW> &cache = lobe_cache[side];
    const Light *upper = cachedRow(cache, q, q + 1, i0, i1, [&](Light *row, int a, int b) {
        computeLobeRow(side, q, a, b, row);
    });
    const Light *lower = upper;
    if (j & 1) {
        lower = cachedRow(cache, q + 1, q, i0, i1, [&](Light *row, int a, int b) {
            computeLobeRow(side, q + 1, a, b, row);
        });
    }
    // Petals fit inside the glass, where their visibility was 255/256.
    for (int i = p0; i < p1; ++i) {
        Light *out = dst + i * 3;
        const Light *u = upper + i * 3;
        const Light *l = lower + i * 3;
        for (int c = 0; c < 3; ++c) {
            const uint32_t light = (u[c] + l[c]) >> 1;
            out[c] = satLight(out[c] + ((light * 255) >> 8));
        }
    }

    // Blades, only over the samples they touched.
    float *acc = blade_rows[side];
    memset(acc + n0 * 3, 0, sizeof(float) * (n1 - n0) * 3);
    int lo = n1, hi = n0;
    for (int k = 0; k < kPetalCount; ++k) {
        const PetalFrame &f = petal_frame[k];
        if (kPetalStyles[k].shape == Shape::Blade && dy * dy < f.reach_r2) {
            addPetal<false>(f, dy, 2, n0, n1, acc, nullptr, lo, hi);
        }
    }
    for (int i = lo; i < hi; ++i) {
        Light *out = dst + i * 3;
        const float *a = acc + i * 3;
        for (int c = 0; c < 3; ++c) {
            out[c] = satLight(out[c] + ((toLight(a[c]) * 255) >> 8));
        }
    }
}

inline uint8_t addClamp(int base, int light) {
    const int value = base + light;
    return value > 255 ? 255 : static_cast<uint8_t>(value);
}

// Bytes from one pixel of a turned strip row to the next (siri_scene.h),
// per side; set by renderStripSide() and only read at 90 and 270 degrees,
// where it depends on the strip's height.
ptrdiff_t turn_pixel_step[2] = {kBpp, kBpp};

// Pixels [x0, x1) of area row `row`: glass plus the light interpolated from
// the low-resolution rows above (upper) and below (lower, null on even
// rows), written to out (pixel x0 first, then on by the turned strip's pixel
// step). Not inlined: inside the strip loop it cost about 3 fps.
__attribute__((noinline)) SIRI26_HOT void composeRow(int side, int row, int x0, int x1, const Light *upper,
                const Light *lower, uint8_t *out) {
    // A constant except at 90 and 270 degrees, so the upright loop is as
    // before; turned, only where the pixels are stored changes.
    const ptrdiff_t step = siri::kRotation == 0     ? kBpp
                           : siri::kRotation == 180 ? -kBpp
                                                    : turn_pixel_step[side];
    const Light *light = upper;
    if (lower != nullptr) {
        Light *blend = blend_rows[side];
        const int i1 = x1 / 2 + 1;
        for (int n = (x0 / 2) * 3; n < i1 * 3; ++n) {
            blend[n] = static_cast<Light>((upper[n] + lower[n]) >> 1);
        }
        light = blend;
    }
    const uint8_t *glass =
        background_buffer + (static_cast<size_t>(kAreaTop + row) * W + x0) * kBpp;
    const Light *l = light + (x0 >> 1) * 3;
    for (int x = x0; x < x1; x += 2, glass += 2 * kBpp, out += 2 * step, l += 3) {
        uint8_t *next = out + step;
        out[0] = addClamp(glass[0], l[0] >> kLightShift);
        out[1] = addClamp(glass[1], l[1] >> kLightShift);
        out[2] = addClamp(glass[2], l[2] >> kLightShift);
        next[0] = addClamp(glass[3], (l[0] + l[3]) >> (kLightShift + 1));
        next[1] = addClamp(glass[4], (l[1] + l[4]) >> (kLightShift + 1));
        next[2] = addClamp(glass[5], (l[2] + l[5]) >> (kLightShift + 1));
    }
}

// One core's columns of a strip: the worker core takes the left part, the
// main core the right part.
struct StripJob {
    const Strip *strip;
    uint8_t *buffer;
};
StripJob strip_job;

SIRI26_HOT void renderStripSide(int side) {
    const Strip &strip = *strip_job.strip;
    const int x0 = side == 0 ? strip.x_begin : strip.x_split;
    const int x1 = side == 0 ? strip.x_split : strip.x_end;
    if (x1 <= x0) {
        return;
    }
    const int width = strip.x_end - strip.x_begin;
    // The strip buffer holds the strip turned (siri_scene.h).
    const siri::TurnLayout layout = siri::turnLayout(width, strip.row_end - strip.row_begin);
    turn_pixel_step[side] = layout.pixel;
    // Low-resolution samples this side reads (odd pixels read one more).
    const int i0 = x0 / 2;
    const int i1 = x1 / 2 + 1;
    RowCache<kLowW> &cache = low_cache[side];
    for (int row = strip.row_begin; row < strip.row_end; ++row) {
        const int j = row >> 1;
        const Light *upper = cachedRow(cache, j, j + 1, i0, i1, [&](Light *dst, int a, int b) {
            computeLowRow(side, j, a, b, dst);
        });
        const Light *lower = nullptr;
        if (row & 1) {
            lower = cachedRow(cache, j + 1, j, i0, i1, [&](Light *dst, int a, int b) {
                computeLowRow(side, j + 1, a, b, dst);
            });
        }
        uint8_t *out =
            strip_job.buffer + layout.at(x0 - strip.x_begin, row - strip.row_begin);
        composeRow(side, row, x0, x1, upper, lower, out);
    }
}

// Places strip n's split at the centre plus its offset.
void applySplit(int n) {
    Strip &strip = strips[n];
    const int split = kCentreSplit + split_offset[n];
    strip.x_split = static_cast<int16_t>(
        split < strip.x_begin ? strip.x_begin : (split > strip.x_end ? strip.x_end : split));
}

#ifdef __XTENSA__
// Time each side spent on the current strip, in microseconds.
int64_t side_time_us[2] = {0, 0};

void renderStripSideTimed(int side) {
    const int64_t start = esp_timer_get_time();
    renderStripSide(side);
    side_time_us[side] = esp_timer_get_time() - start;
}

// Moves strip n's split toward the side that finished first: the time
// difference, as a share of both sides' time, is that share of the strip's
// width, halved to settle without overshooting.
void retuneSplit(int n) {
    const Strip &strip = strips[n];
    const int64_t total = side_time_us[0] + side_time_us[1];
    if (total <= 0) {
        return;
    }
    const float share =
        static_cast<float>(side_time_us[1] - side_time_us[0]) / static_cast<float>(total);
    const int width = strip.x_end - strip.x_begin;
    const int step = static_cast<int>(share * width * 0.5f) & ~1;
    int split = kCentreSplit + split_offset[n] + step;
    const int low = (strip.x_begin + kSplitMargin + 1) & ~1;
    const int high = (strip.x_end - kSplitMargin) & ~1;
    if (low <= high) {
        split = split < low ? low : (split > high ? high : split);
        split_offset[n] = split - kCentreSplit;
    }
}

TaskHandle_t side_worker = nullptr;
TaskHandle_t side_waiter = nullptr;

void sideWorkerTask(void *) {
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        renderStripSideTimed(0);
        xTaskNotifyGive(side_waiter);
    }
}

void startSideWorker() {
    if (side_worker == nullptr) {
        xTaskCreatePinnedToCore(sideWorkerTask, "siri26", 4096, nullptr,
                                configMAX_PRIORITIES - 2, &side_worker,
                                1 - xPortGetCoreID());
    }
    side_waiter = xTaskGetCurrentTaskHandle();
    xTaskNotifyGive(side_worker);
}

void waitSideWorker() { ulTaskNotifyTake(pdTRUE, portMAX_DELAY); }
void renderStripSideMain() { renderStripSideTimed(1); }
#else
// Host preview: no second core, run its share inline; the split stays put.
void startSideWorker() {}
void waitSideWorker() { renderStripSide(0); }
void renderStripSideMain() { renderStripSide(1); }
void retuneSplit(int) {}
#endif

void renderFrame(float time, siri::Panel &panel) {
    for (int k = 0; k < kPetalCount; ++k) {
        updatePetal(k, time * kMotionSpeed);
    }
    updateRimTint();
    const float breath = 0.5f + 0.5f * sinf(kCoreBreathSpeed * kMotionSpeed * time);
    core_gain = static_cast<uint32_t>(256.0f * (kCoreLow + (1.0f - kCoreLow) * breath));
    for (int side = 0; side < 2; ++side) {
        low_cache[side].index[0] = low_cache[side].index[1] = -1;
        lobe_cache[side].index[0] = lobe_cache[side].index[1] = -1;
    }

    for (int n = 0; n < kStripCount; ++n) {
        const Strip &strip = strips[n];
        // Alternate buffers across frames too: the last strip of a frame
        // may still be on its way when the next frame starts.
        uint8_t *buffer = strip_buffers[strip_parity++ & 1];
        applySplit(n);
        strip_job.strip = &strip;
        strip_job.buffer = buffer;
        startSideWorker();
        renderStripSideMain();
        waitSideWorker();
        retuneSplit(n);
        panel.push(strip.x_begin, kAreaTop + strip.row_begin, strip.x_end - strip.x_begin,
                   strip.row_end - strip.row_begin, buffer);
    }
}

}  // namespace siri26

namespace siri {
namespace {
class Siri26Scene final : public Scene {
public:
    // Streaming scene: no band.
    int bandTop() const override { return 0; }
    int bandHeight() const override { return 0; }

    void build(uint16_t *background, uint16_t * /*band*/, uint32_t seed) override {
        // RGB888 byte buffer (see siri_scene.h).
        siri26::buildScene(reinterpret_cast<uint8_t *>(background), seed);
    }

    void render(float, uint32_t) override {}

    bool streams() const override { return true; }

    void renderStreamed(float time, uint32_t /*frame_count*/, Panel &panel) override {
        siri26::renderFrame(time, panel);
    }

    int brightness() const override { return siri26::kDisplayBrightness; }
};
}  // namespace

Scene &siri26Scene() {
    static Siri26Scene scene;
    return scene;
}

}  // namespace siri
