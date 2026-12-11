#pragma once

// Host stand-in for ESP-IDF's heap allocator: every capability is plain
// malloc.

#include <cstddef>
#include <cstdint>
#include <cstdlib>

#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define MALLOC_CAP_INTERNAL 4
#define MALLOC_CAP_DMA 8

inline void *heap_caps_malloc(size_t size, uint32_t) {
    return std::malloc(size);
}

inline void heap_caps_free(void *pointer) { std::free(pointer); }
