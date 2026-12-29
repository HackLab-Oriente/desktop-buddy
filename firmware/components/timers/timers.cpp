#include "timers.h"

#include <mutex>
#include <string>

#include "bus.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char* TAG = "timers";

namespace buddy {
namespace {

constexpr int64_t kIdleMs = 5 * 60 * 1000;
constexpr int64_t kTickUs = 500 * 1000;

std::mutex s_mu;
TimerSet s_set;
IdleWatch s_idle(kIdleMs);
void (*s_done)(uint32_t) = nullptr;
bool s_running = false;

int64_t now_ms() { return esp_timer_get_time() / 1000; }

// On esp_timer's task, which every other timer of the board waits for: count,
// publish and leave.
void tick(void*) {
  const int64_t now = now_ms();
  for (;;) {
    uint32_t total;
    {
      std::lock_guard<std::mutex> lock(s_mu);
      total = s_set.take_done(now);
    }
    if (!total) break;
    s_done(total);
    bus().publish("timer.done", std::to_string(total));
  }
  bool idle;
  {
    std::lock_guard<std::mutex> lock(s_mu);
    idle = s_idle.check(now);
  }
  if (idle) bus().publish("timer.idle");
}

}  // namespace

bool timers_start(void (*done)(uint32_t seconds)) {
  s_done = done;
  for (const char* here : {"touch.down", "nfc.tag", "voice.listening", "brain.owner"})
    bus().subscribe(here, [](const Event&) {
      bool back;
      {
        std::lock_guard<std::mutex> lock(s_mu);
        back = s_idle.touch(now_ms());
      }
      if (back) bus().publish("timer.active");
    });

  esp_timer_create_args_t args = {};
  args.callback = tick;
  args.name = "timers";
  esp_timer_handle_t timer = nullptr;
  esp_err_t err = esp_timer_create(&args, &timer);
  if (err == ESP_OK) err = esp_timer_start_periodic(timer, kTickUs);
  if (err != ESP_OK) ESP_LOGE(TAG, "no countdowns: %s", esp_err_to_name(err));
  std::lock_guard<std::mutex> lock(s_mu);
  return s_running = err == ESP_OK;
}

uint32_t timers_add(uint32_t seconds) {
  std::lock_guard<std::mutex> lock(s_mu);
  return s_running ? s_set.add(now_ms(), seconds) : 0;
}

bool timers_cancel(uint32_t id) {
  std::lock_guard<std::mutex> lock(s_mu);
  return s_set.cancel(id);
}

void timers_clear() {
  std::lock_guard<std::mutex> lock(s_mu);
  s_set.clear();
}

std::vector<TimerInfo> timers_list() {
  std::lock_guard<std::mutex> lock(s_mu);
  return s_set.list(now_ms());
}

}  // namespace buddy
