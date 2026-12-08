#pragma once

#include <cstddef>
#include <cstdint>

namespace siri {

// Extra screen rectangle a scene animates outside its band. x, y, w and h
// are even (the CO5300 address window is set in pixel pairs).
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
    // Sends a rectangle of RGB888 pixels; x, y, w and h are even. The
    // transfer may run on after push() returns: keep the pixels untouched
    // until the next push() or finish() returns.
    virtual void push(int16_t x, int16_t y, int16_t w, int16_t h,
                      const uint8_t *pixels) = 0;
    // Waits until the last push is on the panel.
    virtual void finish() = 0;
};

// The background, band and patch buffers hold RGB888 (R, G, B bytes per
// pixel), which the launcher pushes with the panel in 24-bit mode; the
// uint16_t pointers passed to build() and held by Patch are byte buffers.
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
