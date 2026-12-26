// WS2812 RGB ring mood backend. The ring animates per led.mood; the mood's
// name is resolved against the pack's table (mood_model.h), not a compiled
// enum, so a pack invents as many moods as it likes out of six fixed
// primitives.
//
// Colour: a mood with no `colors` follows the current expression, which is
// what keeps the eyes and the halo agreeing. A mood that declares colours is
// deliberately breaking that tie, so it wins.
//
// Brightness is hard-capped here — the power governor's citizen for the ring.
#include "sdkconfig.h"

#include "bus.h"
#include "expressions.h"
#include "face_model.h"
#include "face_paint.h"
#include "mood_model.h"

#include <cmath>
#include <mutex>
#include <string>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "led_strip.h"

static const char* TAG = "ring";

namespace buddy {
namespace {

// 12 LEDs of white would pull ~700 mA; cap brightness so the ring is a mood
// glow, not a flashlight. Raise only if the ring has its own 5 V supply.
constexpr float kMaxBright = 0.35f;
// Shared with the parser's period floor so the two cannot drift apart: below
// two frames per cycle the phase snaps back to zero every frame and the ring
// stops instead of going fast.
constexpr int kFrameMs = kRingFrameMs;

led_strip_handle_t s_strip = nullptr;
int s_count = 12;

// By name, because the tables can change under them. An empty mood is the first.
std::mutex s_mu;
std::string s_face_name = "neutral", s_mood_name;
// The mood is whatever the face asks for now, until a led.mood says otherwise:
// saving the lights of the face on screen has to show without a face.emotion.
bool s_mood_from_face = true;

// Where the mood is in its cycle, 0..1. Kept across frames so changing mood
// does not restart the phase and make the ring stutter.
float s_phase = 0.0f;

Rgb mix(Rgb a, Rgb b, float f) {
  a.r = static_cast<uint8_t>(a.r + (b.r - a.r) * f);
  a.g = static_cast<uint8_t>(a.g + (b.g - a.g) * f);
  a.b = static_cast<uint8_t>(a.b + (b.b - a.b) * f);
  return a;
}

// The colours one after another, back to the first. `at` is 0..1 and beyond.
Rgb walk(const std::vector<Rgb>& colors, float at) {
  const size_t n = colors.size();
  const float x = (at - std::floor(at)) * static_cast<float>(n);
  const size_t i = static_cast<size_t>(x) % n;
  return mix(colors[i], colors[(i + 1) % n], x - std::floor(x));
}

// With no colours of its own the ring has the eyes', all the way around.
Rgb face_color(const Emotion& e, float at) {
  const Rgb first{e.r, e.g, e.b};
  if (e.fill == Fill::Two) {
    at -= std::floor(at);
    return mix(first, Rgb{e.r2, e.g2, e.b2}, 1.0f - std::fabs(2 * at - 1));
  }
  if (e.fill != Fill::Rainbow) return first;
  const facepaint::Tint t = facepaint::rainbow(at);
  return Rgb{t.r, t.g, t.b};
}

// How bright an LED is in this instant, 0..1.
float level_at(const Mood& m, int led) {
  switch (m.anim) {
    case Anim::Off: return 0.0f;
    case Anim::Solid:
    case Anim::Flow: return 1.0f;
    case Anim::Spin: {   // comet with a fading tail
      const float pos = (m.dir >= 0 ? s_phase : 1.0f - s_phase) * static_cast<float>(s_count);
      float d = std::fabs(static_cast<float>(led) - pos);
      if (d > s_count - d) d = s_count - d;  // wrap distance
      return std::fmax(0.0f, 1.0f - d * 0.55f);
    }
    case Anim::Pulse: {
      // Fast attack, exponential decay — a heartbeat rather than a sigh.
      // This is what makes Pulse read differently from Breathe at the same
      // period; a second sine would just be Breathe with another name.
      const float k = s_phase < 0.12f ? s_phase / 0.12f
                                      : std::exp(-(s_phase - 0.12f) * 4.5f);
      return m.floor + k * (1.0f - m.floor);
    }
    case Anim::Breathe: break;
  }
  const float s = (std::sin(s_phase * 2 * 3.14159265f) + 1) / 2;  // 0..1
  return m.floor + s * (1.0f - m.floor);
}

void ring_task(void*) {
  int64_t before = esp_timer_get_time();
  for (;;) {
    // The face goes first and can hold a frame back, so a frame is not kFrameMs.
    const int64_t now = esp_timer_get_time();
    const float ms = static_cast<float>(now - before) / 1000.0f;
    before = now;
    // Both tables are kept for the whole frame.
    const Emotions faces = emotions();
    const Moods all = moods();
    int fi, mi;
    {
      std::lock_guard<std::mutex> lock(s_mu);
      fi = emotion_index(faces, s_face_name.c_str());
      if (fi < 0) fi = 0;
      const std::string& wanted = (*faces)[fi].mood;
      mi = s_mood_from_face ? mood_index(all, wanted.c_str()) : -1;
      if (mi < 0) mi = mood_index(all, s_mood_name.c_str());
      else if (s_mood_name != wanted) s_mood_name = wanted;
    }
    const Emotion& face = (*faces)[fi];
    const Mood& m = (*all)[mi < 0 ? 0 : mi];

    if (m.period_ms > 0) {
      // Never more than half a turn: a whole one would look like standing still.
      s_phase += std::fmin(0.5f, ms / static_cast<float>(m.period_ms));
      s_phase -= std::floor(s_phase);
    }
    const float drift = facepaint::moves(face) ? facepaint::rainbow_turn(now) : 0.0f;
    const float moved = m.anim != Anim::Flow ? 0.0f : m.dir >= 0 ? -s_phase : s_phase;
    const bool around = m.spread || m.anim == Anim::Flow;
    for (int i = 0; i < s_count; i++) {
      const float at = static_cast<float>(i) / s_count + moved;
      const Rgb c = m.colors.empty() ? face_color(face, at + drift)
                                     : walk(m.colors, around ? at : s_phase);
      const float k = level_at(m, i) * kMaxBright;
      led_strip_set_pixel(s_strip, i, static_cast<uint8_t>(c.r * k),
                          static_cast<uint8_t>(c.g * k), static_cast<uint8_t>(c.b * k));
    }
    led_strip_refresh(s_strip);
    vTaskDelay(pdMS_TO_TICKS(kFrameMs));
  }
}

void select_mood(const char* name, bool from_face) {
  if (mood_index(name) < 0) {
    ESP_LOGW(TAG, "no mood \"%s\" in this pack — leaving the one there is", name);
    return;
  }
  std::lock_guard<std::mutex> lock(s_mu);
  s_mood_name = name;
  s_mood_from_face = from_face;
}

}  // namespace

void led_start() {
  s_count = CONFIG_BUDDY_WS2812_COUNT;

  led_strip_config_t cfg = {};
  cfg.strip_gpio_num = CONFIG_BUDDY_WS2812_PIN;
  cfg.max_leds = s_count;
  cfg.color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB;
  cfg.led_model = LED_MODEL_WS2812;
  cfg.flags.invert_out = false;

  led_strip_rmt_config_t rmt = {};
  rmt.clk_src = RMT_CLK_SRC_DEFAULT;
  rmt.resolution_hz = 10 * 1000 * 1000;
  rmt.flags.with_dma = false;
  ESP_ERROR_CHECK(led_strip_new_rmt_device(&cfg, &rmt, &s_strip));
  led_strip_clear(s_strip);

  // The expression carries the ring colour, and may also name a mood. That
  // name is a DEFAULT: a led.mood published afterwards still wins, which is
  // why the existing reflexes keep behaving exactly as they did.
  const auto follow = [](const char* name) {
    const Emotions faces = emotions();
    const int i = emotion_index(faces, name);
    if (i < 0) return;
    {
      std::lock_guard<std::mutex> lock(s_mu);
      s_face_name = name;
      s_mood_from_face = true;   // if it asks for none, the one there is stays
    }
    const std::string& mood = (*faces)[i].mood;
    if (!mood.empty()) select_mood(mood.c_str(), true);
  };
  // The first face.emotion does not arrive until after the network is up (up to 15 s);
  // until then the ring is the pack's "neutral" too.
  follow("neutral");
  bus().subscribe("face.emotion", [follow](const Event& ev) { follow(ev.payload.c_str()); });
  bus().subscribe("led.mood", [](const Event& ev) { select_mood(ev.payload.c_str(), false); });

  ESP_LOGI(TAG, "WS2812 ring: %d LEDs on GPIO %d, %d moods", s_count,
           CONFIG_BUDDY_WS2812_PIN, static_cast<int>(moods()->size()));
  xTaskCreatePinnedToCore(ring_task, "ring", 3072, nullptr, 3, nullptr, 1);
}

}  // namespace buddy
