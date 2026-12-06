#pragma once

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

// The background, band and patch buffers hold RGB888 (R, G, B bytes per
// pixel), which the launcher pushes with the panel in 24-bit mode; the
// uint16_t pointers passed to build() and held by Patch are byte buffers.
class Scene {
public:
    virtual ~Scene() = default;

    virtual int bandTop() const = 0;
    virtual int bandHeight() const = 0;
    virtual void build(uint16_t *background, uint16_t *band, uint32_t seed) = 0;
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
};

Scene &siri27Scene();

}  // namespace siri
