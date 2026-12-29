#pragma once
#include <cstddef>
#include <cstdlib>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
inline size_t stub_psram = 8 << 20;
inline size_t heap_caps_get_total_size(int) { return stub_psram; }
inline void* heap_caps_malloc(size_t n, int) { return stub_psram ? malloc(n) : nullptr; }
inline void heap_caps_free(void* p) { free(p); }
