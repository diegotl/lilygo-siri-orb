#pragma once

#include <cstddef>
#include <cstdint>

#include "pin_config.h"

// Clockwise turn of the picture on the panel, in degrees, set in
// platformio.ini. 0 is the animations' own orientation.
#ifndef SIRI_ROTATION
#define SIRI_ROTATION 0
#endif
static_assert(SIRI_ROTATION == 0 || SIRI_ROTATION == 90 || SIRI_ROTATION == 180
                  || SIRI_ROTATION == 270,
              "SIRI_ROTATION must be 0, 90, 180 or 270");

namespace siri {

constexpr int kRotation = SIRI_ROTATION;
// Side of the square panel and scene, in pixels.
constexpr int kTurnSide = LCD_WIDTH;
static_assert(LCD_WIDTH == LCD_HEIGHT, "Rotation needs a square panel");

// Scenes draw in their own (upright) coordinates, but every buffer they hand
// to the launcher for the panel (band, patches, streamed strips) holds its
// rectangle already turned: the pixels are in the order the panel takes
// them, so nothing is copied or turned on the way. The background passed to
// build() stays upright (the launcher turns it once, at startup).

// The panel rectangle that shows scene rectangle (x, y, w, h).
struct TurnRect {
    int x;
    int y;
    int w;
    int h;
};
constexpr TurnRect panelRect(int x, int y, int w, int h) {
    return kRotation == 90    ? TurnRect{kTurnSide - y - h, x, h, w}
           : kRotation == 180 ? TurnRect{kTurnSide - x - w, kTurnSide - y - h, w, h}
           : kRotation == 270 ? TurnRect{y, kTurnSide - x - w, h, w}
                              : TurnRect{x, y, w, h};
}

// The scene pixel shown at panel pixel (x, y).
struct TurnPoint {
    int x;
    int y;
};
constexpr TurnPoint scenePoint(int x, int y) {
    return kRotation == 90    ? TurnPoint{y, kTurnSide - 1 - x}
           : kRotation == 180 ? TurnPoint{kTurnSide - 1 - x, kTurnSide - 1 - y}
           : kRotation == 270 ? TurnPoint{kTurnSide - 1 - y, x}
                              : TurnPoint{x, y};
}

// Where the pixels of a w x h scene rectangle lie in its turned buffer, in
// bytes (3 per pixel): pixel (c, r) of the rectangle (column c, row r, from
// its top-left corner) is at origin + c * pixel + r * row.
struct TurnLayout {
    ptrdiff_t origin;
    ptrdiff_t pixel;
    ptrdiff_t row;

    constexpr ptrdiff_t at(int c, int r) const { return origin + c * pixel + r * row; }
};
constexpr TurnLayout turnLayout(int w, int h) {
    return kRotation == 90    ? TurnLayout{static_cast<ptrdiff_t>(h - 1) * 3,
                                        static_cast<ptrdiff_t>(h) * 3, -3}
           : kRotation == 180 ? TurnLayout{(static_cast<ptrdiff_t>(h) * w - 1) * 3, -3,
                                           -static_cast<ptrdiff_t>(w) * 3}
           : kRotation == 270 ? TurnLayout{static_cast<ptrdiff_t>(w - 1) * h * 3,
                                           -static_cast<ptrdiff_t>(h) * 3, 3}
                              : TurnLayout{0, 3, static_cast<ptrdiff_t>(w) * 3};
}

// Extra screen rectangle a scene animates outside its band, in scene
// coordinates; its pixels are turned (see turnLayout). x, y, w and h are
// even (the CO5300 address window is set in pixel pairs).
struct Patch {
    int16_t x;
    int16_t y;
    int16_t w;
    int16_t h;
    const uint16_t *pixels;
};

// Where a streaming scene sends its strips (see Scene::streams()).
class Panel {
public:
    virtual ~Panel() = default;
    // Sends a scene rectangle of RGB888 pixels, turned (see turnLayout);
    // x, y, w and h are even. The transfer may run on after push()
    // returns: keep the pixels untouched until the next push() or finish()
    // returns.
    virtual void push(int16_t x, int16_t y, int16_t w, int16_t h,
                      const uint8_t *pixels) = 0;
    // Waits until the last push is on the panel.
    virtual void finish() = 0;
};

// The background, band and patch buffers hold RGB888 (R, G, B bytes per
// pixel), which the launcher pushes with the panel in 24-bit mode; the
// uint16_t pointers passed to build() and held by Patch are byte buffers.
// The band covers full scene rows bandTop() onward and, like the patches,
// is turned (see turnLayout); the background is upright.
class Scene {
public:
    virtual ~Scene() = default;

    virtual int bandTop() const = 0;
    virtual int bandHeight() const = 0;
    virtual void build(uint16_t *background, uint16_t *band, uint32_t seed) = 0;
    virtual bool ready() const { return true; }
    virtual void render(float time, uint32_t frame_count) = 0;

    // Optional patches; the launcher pushes them after the band whenever
    // patchesChanged() reports that the last render() updated them.
    virtual int patches(const Patch *&list) const {
        list = nullptr;
        return 0;
    }
    virtual bool patchesChanged() const { return false; }

    // Panel brightness (0..255, hardware dimming of the whole panel) the
    // launcher ramps up to at startup.
    virtual int brightness() const { return 255; }

    // Optional streaming mode, for scenes that animate most of the screen:
    // the scene renders each frame in strips and sends them itself, so the
    // transfer of one strip overlaps the rendering of the next. Such a scene
    // has no band (build() gets a null band, render() and patches() are not
    // used); the launcher calls renderStreamed() once per frame instead.
    virtual bool streams() const { return false; }
    virtual void renderStreamed(float /*time*/, uint32_t /*frame_count*/,
                                Panel & /*panel*/) {}
};

// One renderer is linked per build (see platformio.ini), chosen with
// SIRI_VERSION.
Scene &siri6Scene();
#if !defined(__XTENSA__)
struct Siri6Timing {
    int64_t startMs;
    int durationMs;
    int listeningStartMs;
    int listeningMs;
    int thinkingStartMs;
    int completionStartMs;
};
Siri6Timing siri6Timing();
void setSiri6Atlas(const uint8_t *bytes, std::size_t size);  // host loader
#endif
Scene &siri26Scene();  // siri_26.cpp
Scene &siri27Scene();  // siri_27.cpp

}  // namespace siri
