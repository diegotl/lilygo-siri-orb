#pragma once

// Minimal CO5300 AMOLED driver over QSPI (ESP-IDF spi_master), RGB888 only.
// Pins and panel geometry come from pin_config.h.

#include <cstdint>

namespace co5300 {

// Resets and initializes the panel in 24-bit colour, cleared to black, with
// brightness 0. Returns false if the SPI bus could not be set up.
bool begin(uint32_t clock_hz);

// Panel brightness, 0..255.
void setBrightness(uint8_t level);

// Writes a rectangle of raw R, G, B bytes. x, y, w and h must be even (the
// controller drops odd windows).
void push(int16_t x, int16_t y, int16_t w, int16_t h, const void *pixels);

// Like push(), but returns while the transfer runs, so the caller can work
// meanwhile. The pixels must be in DMA-capable internal RAM and stay
// untouched until finishPush() or the next call into the driver returns.
// Rectangles over 32 KB are sent before it returns, as by push().
void pushAsync(int16_t x, int16_t y, int16_t w, int16_t h, const void *pixels);

// Waits until the last pushAsync() is on the panel.
void finishPush();

}  // namespace co5300
