#pragma once
// One timer that never fires by itself: the test calls the callback.
#include <cstdint>
#include "esp_err.h"
struct FakeTimer {
  void (*callback)(void*);
  bool armed;
};
extern FakeTimer g_timer;
typedef FakeTimer* esp_timer_handle_t;
struct esp_timer_create_args_t {
  void (*callback)(void*);
  void* arg;
  const char* name;
};
inline int esp_timer_create(const esp_timer_create_args_t* args, esp_timer_handle_t* out) {
  g_timer.callback = args->callback;
  *out = &g_timer;
  return ESP_OK;
}
inline int esp_timer_stop(esp_timer_handle_t t) { t->armed = false; return ESP_OK; }
inline int esp_timer_start_once(esp_timer_handle_t t, int64_t) { t->armed = true; return ESP_OK; }
inline int esp_timer_start_periodic(esp_timer_handle_t t, int64_t) { t->armed = true; return ESP_OK; }
int64_t esp_timer_get_time();
