#pragma once

// Host stand-in for src/co5300.cpp: pushes land in g_capture, which is what
// the panel would show, as RGB888 (R, G, B bytes per pixel). Defines the
// driver functions, so include it from host_main.cpp only.

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "co5300.h"

constexpr int kCaptureWidth = 466;
constexpr int kCaptureHeight = 466;
inline uint8_t g_capture[kCaptureWidth * kCaptureHeight * 3];

namespace co5300 {

bool begin(uint32_t) {
    std::memset(g_capture, 0, sizeof(g_capture));
    return true;
}

void setBrightness(uint8_t) {}

void push(int16_t x, int16_t y, int16_t w, int16_t h, const void *pixels) {
    const uint8_t *src = static_cast<const uint8_t *>(pixels);
    for (int row = 0; row < h; ++row) {
        const int ty = y + row;
        if (ty < 0 || ty >= kCaptureHeight || x < 0 || x + w > kCaptureWidth) {
            continue;
        }
        const size_t offset = static_cast<size_t>(ty) * kCaptureWidth + x;
        std::memcpy(g_capture + offset * 3,
                    src + static_cast<size_t>(row) * w * 3,
                    static_cast<size_t>(w) * 3);
    }
}

void pushAsync(int16_t x, int16_t y, int16_t w, int16_t h, const void *pixels) {
    push(x, y, w, h, pixels);
}

void finishPush() {}

}  // namespace co5300
