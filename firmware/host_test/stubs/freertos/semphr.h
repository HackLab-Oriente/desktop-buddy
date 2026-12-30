#pragma once
#include <chrono>
#include <condition_variable>
#include <mutex>
struct FakeSemaphore {
  std::mutex mu;
  std::condition_variable cv;
  bool given = false;
};
typedef FakeSemaphore* SemaphoreHandle_t;
inline SemaphoreHandle_t xSemaphoreCreateBinary() {
  static FakeSemaphore one;
  return &one;
}
inline void vSemaphoreDelete(SemaphoreHandle_t) {}
inline void xSemaphoreGive(SemaphoreHandle_t s) {
  std::lock_guard<std::mutex> lock(s->mu);
  s->given = true;
  s->cv.notify_all();
}
extern int g_wait_divisor;   // so that a test of a timeout does not take 8 s
inline int xSemaphoreTake(SemaphoreHandle_t s, TickType_t ms) {
  std::unique_lock<std::mutex> lock(s->mu);
  auto given = [s] { return s->given; };
  if (ms == portMAX_DELAY) s->cv.wait(lock, given);
  else if (!s->cv.wait_for(lock, std::chrono::milliseconds(ms / g_wait_divisor), given)) return pdFALSE;
  s->given = false;
  return pdTRUE;
}
