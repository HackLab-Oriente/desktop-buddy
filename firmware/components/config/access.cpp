#include "access.h"

#include <mutex>

#include "bus.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"

static const char* TAG = "access";

namespace buddy {
namespace {

std::mutex s_mu;
AccessGate s_gate;

int64_t now_ms() { return esp_timer_get_time() / 1000; }

// 128 bits. The radio is on whenever somebody can ask, and with it
// esp_random() is a true random number.
std::string new_token() {
  std::string out;
  for (int i = 0; i < 4; i++) {
    uint32_t word = esp_random();
    for (int d = 0; d < 8; d++, word >>= 4) out += "0123456789abcdef"[word & 15];
  }
  return out;
}

}  // namespace

AccessMode access_mode(const Config& config) {
  if (config.auth_mode == "none") return AccessMode::kNone;
  if (config.auth_mode == "password" && !config.auth_password.empty()) return AccessMode::kPassword;
  return AccessMode::kPin;
}

bool access_granted(const std::string& token) {
  if (access_mode(config_get()) == AccessMode::kNone) return true;
  std::lock_guard<std::mutex> lock(s_mu);
  return s_gate.session(now_ms(), token);
}

bool access_show_pin() {
  std::string pin;
  {
    std::lock_guard<std::mutex> lock(s_mu);
    if (!s_gate.show_pin(now_ms(), esp_random())) return false;
    pin = s_gate.pin(now_ms());
  }
  // Whoever reads this has the cable in, and could erase the flash just as well.
  ESP_LOGI(TAG, "web PIN: %s", pin.c_str());
  bus().publish("config.pin");
  return true;
}

ScreenPin access_pin() {
  std::lock_guard<std::mutex> lock(s_mu);
  const int64_t now = now_ms();
  return {s_gate.pin(now), s_gate.pin_ms_left(now)};
}

LoginAnswer access_login(const std::string& typed, std::string* token) {
  const Config config = config_get();
  const std::string fresh = new_token();
  LoginAnswer answer;
  bool pin_gone = false;
  {
    std::lock_guard<std::mutex> lock(s_mu);
    const int64_t now = now_ms();
    if (access_mode(config) == AccessMode::kPassword) {
      answer = s_gate.login_password(now, typed, config.auth_password, fresh);
    } else {
      const bool had_pin = !s_gate.pin(now).empty();
      answer = s_gate.login_pin(now, typed, fresh);
      pin_gone = had_pin && s_gate.pin(now).empty();
    }
  }
  if (pin_gone) bus().publish("config.pin");
  if (answer == LoginAnswer::kIn) *token = fresh;
  else ESP_LOGW(TAG, "web login refused");
  return answer;
}

void access_revoke() {
  {
    std::lock_guard<std::mutex> lock(s_mu);
    s_gate.revoke();
  }
  bus().publish("config.pin");
}

}  // namespace buddy
