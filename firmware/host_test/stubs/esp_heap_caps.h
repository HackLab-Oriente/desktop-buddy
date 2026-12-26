#pragma once
#include <cstddef>
#define MALLOC_CAP_SPIRAM 1
inline size_t stub_psram = 8 << 20;
inline size_t heap_caps_get_total_size(int) { return stub_psram; }
