#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdarg>

#include "esp_heap_caps.h"

#define HIGH 1
#define LOW 0
#define OUTPUT 1

inline uint32_t g_fake_millis = 0;

inline uint32_t millis() { return g_fake_millis; }
inline uint32_t micros() { return g_fake_millis * 1000U; }
inline void delay(uint32_t) {}
inline void pinMode(int, int) {}
inline void digitalWrite(int, int) {}

// Fixed seed, so previews repeat; SIRI_SEED overrides it.
inline uint32_t esp_random() {
    const char *seed = std::getenv("SIRI_SEED");
    return seed != nullptr ? static_cast<uint32_t>(std::strtoul(seed, nullptr, 0)) : 0x12345678U;
}

class FakeSerial {
public:
    void begin(unsigned long) {}
    int available() { return 0; }
    int availableForWrite() { return 4096; }
    int read() { return -1; }
    size_t write(uint8_t) { return 1; }
    size_t write(const uint8_t *, size_t count) { return count; }

    void printf(const char *format, ...) {
        va_list args;
        va_start(args, format);
        vfprintf(stderr, format, args);
        va_end(args);
    }

    void println(const char *text) { fprintf(stderr, "%s\n", text); }
    void println() { fputc('\n', stderr); }
};

inline FakeSerial Serial;

class FakeEsp {
public:
    uint32_t getFreeHeap() { return 300000U; }
    uint32_t getFreePsram() { return 7000000U; }
    uint32_t getCpuFreqMHz() { return 240U; }
};

inline FakeEsp ESP;
