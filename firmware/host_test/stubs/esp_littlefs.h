#pragma once
#include <cstddef>

#include "esp_err.h"

// The storage partition, as full as a test wants it.
inline size_t stub_flash_used = 0;
inline esp_err_t esp_littlefs_info(const char*, size_t* total, size_t* used) {
  *total = 4u << 20;
  *used = stub_flash_used;
  return ESP_OK;
}
