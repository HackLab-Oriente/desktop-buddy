#pragma once
#include <cstdint>
// Done by the time it returns.
#define pdPASS 1
inline int xTaskCreate(void (*task)(void*), const char*, int, void* arg, int, void*) {
  task(arg);
  return pdPASS;
}
inline void vTaskDelete(void*) {}
uint8_t* pxTaskGetStackStart(void*);
