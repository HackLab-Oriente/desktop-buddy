// GC9A01 240x240 round color face — the buddy's face.
//
// Two layers, which is the arrangement the LovyanGFX spike settled on:
//   * the EYES are ours (face_paint.h) — a signed-distance-field renderer,
//     because the brow slant and the happy squint are carved out of the shape as
//     coverage, not drawn as shapes, and no library primitive can express that;
//   * the LETTERS are ours too (face_text.h), because none of its fonts has an á;
//   * everything ELSE is LovyanGFX — panel driver, sprites, blitting.
//
// The eyes are drawn again in every frame, at any opening and at fractions of a pixel,
// and only their box goes to the panel: sending the whole screen takes 23 ms. They used
// to be kept ready at three openings in PSRAM, which is why a blink had three steps.
#include "sdkconfig.h"

#include "lgfx_buddy.h"
#include "logo_hacklab.h"

#include "access.h"
#include "bus.h"
#include "clock.h"
#include "clock_show.h"
#include "config.h"
#include "expressions.h"
#include "face_font.h"
#include "latin1.h"
#include "face_model.h"
#include "face_motion.h"
#include "face_speech.h"
#include "face_paint.h"
#include "hearing_show.h"
#include "lab_clocks.h"
#include "net.h"
#include "notices.h"
#include "timer_rings.h"
#include "timers.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char* TAG = "face";

namespace buddy {
namespace {

using namespace facepaint;

// The frame is the whole 240x240 screen at once: 115 KB of internal RAM,
// which is both the fastest place to draw and the tightest allocation the
// firmware makes.
LGFX_Buddy lcd;
LGFX_Sprite spr(&lcd);                 // the working frame, full screen
uint16_t* fb = nullptr;                // spr's buffer: fb[y * W + x]

// What face.emotion asked for last, by name: the table can change under it.
std::mutex s_wanted_mu;
std::string s_wanted = "neutral";
volatile bool s_dirty = true;

// The expression on the screen. It belongs to the render task. Holding it is what keeps
// its table alive.
std::shared_ptr<const Emotion> s_face;

// Once per loop. A new table is a new expression, even with the same name.
void follow_face() {
  static Emotions table;
  static std::string name;
  const Emotions now = emotions();
  {
    std::lock_guard<std::mutex> lock(s_wanted_mu);
    if (now == table && name == s_wanted) return;
    name = s_wanted;
  }
  table = now;
  const int i = emotion_index(now, name.c_str());   // it may have been deleted
  s_face = std::shared_ptr<const Emotion>(now, &(*now)[i < 0 ? 0 : i]);
  s_dirty = true;
}

// Not esp_log_timestamp(): that one starts again after 49 days, and a clock on the
// screen would stay at that minute.
int64_t now_ms() { return esp_timer_get_time() / 1000; }

inline uint16_t* row_ptr(int y) { return &fb[y * W]; }

// Where the eyes are on the panel. Empty when there is anything else on it, and then the
// next ones need a whole frame.
Box s_eyes = {};

labclock::Tiles s_tiles;   // what the technical clocks left on the panel

// Paint one whole screen and push it.
template <typename F>
void render_frame(F&& paint) {
  spr.fillScreen(TFT_BLACK);
  paint();
  s_eyes = {};
  s_tiles.forget();
  spr.pushSprite(0, 0);
}

// ===== the eyes =====
// How long a frame of eyes costs, averaged over a window. Cheap enough to leave in (two
// timer reads per frame) and it is what catches a regression.
#if CONFIG_BUDDY_DEBUG
void report_frame(int64_t us) {
  static int64_t sum = 0;
  static int n = 0;
  sum += us;
  if (++n < 40) return;
  const float ms = sum / 1000.0f / n;
  ESP_LOGI(TAG, "render %.1f ms/frame", ms);
  sum = 0;
  n = 0;
}
#endif

// Around the eyes while the buddy listens. Only the render task uses them.
VoiceRing s_ring;
bool s_hearing = false;
TimerRings s_timers;   // on the rim, over the face and the clock

// The expression's colour, for what is not an eye. A pack can make it black, and a face
// with a rainbow in it would still look fine.
uint16_t ink() {
  const Emotion& em = *s_face;
  return em.r < 80 && em.g < 80 && em.b < 80 ? 0xFFFF : rgb(em.r, em.g, em.b);
}

void paint_rings() {
  s_timers.paint(fb);
  if (s_hearing) s_ring.paint(fb, ink());
}

// Only its boxes go to the panel, about 7 ms instead of 23.
void send_ring() {
  s_ring.each_box([](int x, int y, int w, int h) {
    lcd.setClipRect(x, y, w, h);
    spr.pushSprite(0, 0);
  });
}

void draw_ring() {
  s_ring.paint(fb, ink());
  lcd.startWrite();
  send_ring();
  lcd.clearClipRect();
  lcd.endWrite();
}

// How wide the words under the face can be: inside of the rings, at the lowest row.
int words_width() {
  const float in = TimerRings::kOuter - s_timers.count() * TimerRings::kPitch;
  const float down = Subtitles::kY + Subtitles::kHalfH - CY;
  return static_cast<int>(2 * sqrtf(in * in - down * down)) - 6;
}
// Around these, which can be from before a ring came.
Box words_box(const std::string& words) {
  if (words.empty()) return {};
  const int half = facetext::width(Subtitles::kFace, words) / 2 + 4;
  return {CX - half, Subtitles::kY - Subtitles::kHalfH, CX + half, Subtitles::kY + Subtitles::kHalfH};
}
std::string s_words;   // the ones on the panel, under the eyes of s_eyes

void clear(const Box& b) {
  for (int y = b.y0; y < b.y1; y++) memset(row_ptr(y) + b.x0, 0, (b.x1 - b.x0) * 2);
}
void send(Box b) {
  b.x0 &= ~1;   // DMA wants four bytes
  b.x1 = std::min((b.x1 + 1) & ~1, W);
  lcd.setClipRect(b.x0, b.y0, b.x1 - b.x0, b.y1 - b.y0);
  spr.pushSprite(0, 0);
}

void draw_face_inner(const FaceMotion::Frame& f, const std::string& words) {
  const Box now = face_box(f.look, f.gaze_x, f.gaze_y), under = words_box(s_words).with(words_box(words));
  const auto paint = [&] {
    paint_still(fb, f.look, f.open, f.gaze_x, f.gaze_y);
    paint_live(fb, f.look, f.open, f.gaze_x, f.gaze_y, rainbow_turn(esp_timer_get_time()));
    if (!words.empty()) facetext::draw(fb, Subtitles::kFace, words, CX, Subtitles::kY, 0xFFFF);
  };
  if (s_eyes.empty()) {
    render_frame([&] {
      paint();
      paint_rings();
    });
  } else {
    clear(s_eyes);
    clear(under);
    paint();
    const Box eyes = now.with(s_eyes);
    const int rim = TimerRings::kOuter - s_timers.count() * TimerRings::kPitch;
    if (eyes.reaches(rim) || under.reaches(rim)) s_timers.paint(fb);
    if (s_hearing) s_ring.paint(fb, ink());
    // With the ring, which is a quarter of the screen, a big box is more than all of it.
    const bool whole = s_hearing && (eyes.x1 - eyes.x0) * (eyes.y1 - eyes.y0) > W * H * 3 / 4;
    lcd.startWrite();
    send(whole ? Box{0, 0, W, H} : eyes);
    if (words != s_words && !whole) send(under);
    if (s_hearing && !whole) send_ring();
    lcd.clearClipRect();
    lcd.endWrite();
  }
  s_eyes = now;
  s_words = words;
}

void draw_face(const FaceMotion::Frame& f, const std::string& words) {
#if CONFIG_BUDDY_DEBUG
  const int64_t t0 = esp_timer_get_time();
  draw_face_inner(f, words);
  report_frame(esp_timer_get_time() - t0);
#else
  draw_face_inner(f, words);
#endif
}

// ===== speech =====
void draw_text(const char* text) {
  std::vector<std::string> lines;
  const facetext::Face* face =
      facetext::fit(text, {&facetext::kLarge, &facetext::kMedium, &facetext::kSmall}, &lines);
  render_frame([&] {
    for (size_t i = 0; i < lines.size(); i++)
      facetext::draw(fb, *face, lines[i], CX,
                     static_cast<int>(CY + (i - (lines.size() - 1) / 2.f) * face->pitch), 0xFFFF);
  });
}

// Whoever changes the buddy from a browser types this there.
void draw_pin(const std::string& pin) {
  render_frame([&] {
    facetext::draw(fb, facetext::kSmall, "PIN", CX, 66, 0xFFFF);
    // Digits only, 32 px each: two groups of three fit the width of the panel.
    spr.setTextColor(TFT_WHITE);
    spr.setFont(&fonts::Font7);
    spr.setTextDatum(middle_right);
    spr.drawString(pin.substr(0, 3).c_str(), CX - 8, H / 2);
    spr.setTextDatum(middle_left);
    spr.drawString(pin.substr(3).c_str(), CX + 8, H / 2);
  });
}

// ===== clock =====
// What is under the time. The bars move without the rest: see draw_bars().
enum class UnderTime { kDate, kDots, kBars };

// The big digits only leave room for one.
bool inside_rings() { return s_timers.count() > 1; }

int date_y(const ClockText& text) {
  return text.stacked ? clock_y::kStackedDate : inside_rings() ? clock_y::kInsideLineDate : clock_y::kLineDate;
}

// `lit`: which of the three dots.
void draw_clock(const ClockText& text, UnderTime under, int lit, const HearingBars& bars) {
  render_frame([&] {
    const int y = date_y(text);
    s_timers.paint(fb);
    if (text.stacked) {
      const size_t colon = text.time.find(':');
      facetext::draw(fb, facetext::kDigits, text.time.substr(0, colon), CX, clock_y::kHour, 0xFFFF);
      facetext::draw(fb, facetext::kDigits, text.time.substr(colon + 1), CX, clock_y::kMinutes, ink());
      facetext::draw(fb, facetext::kSmall, text.half, 210, clock_y::kHalf, 0xFFFF);
    } else {
      facetext::draw(fb, facetext::kTime, text.time, CX, inside_rings() ? clock_y::kInsideLine : clock_y::kLine, 0xFFFF);
    }
    if (under == UnderTime::kBars) return bars.paint(fb, CX, y, ink());
    if (under == UnderTime::kDots) {
      for (int i = 0; i < 3; i++)
        spr.fillCircle(CX + (i - 1) * 24, y, i == lit ? 6 : 4, i == lit ? spr.color565(255, 255, 255) : spr.color565(80, 88, 92));
    } else if (text.stacked) {
      facetext::draw(fb, facetext::kSmall, text.date, CX, y, 0xFFFF);
    } else {
      facetext::draw(fb, inside_rings() ? facetext::kSmall : facetext::kMedium, text.half.empty() ? text.date : text.date + ' ' + text.half, CX, y, ink());
    }
  });
}

// Only that piece goes to the panel: 2 ms instead of 23, so they can move with the voice.
void draw_bars(const HearingBars& bars, int y) {
  bars.paint(fb, CX, y, ink());
  lcd.setClipRect(CX - bars.kHalfW, y - bars.kHalfH, 2 * bars.kHalfW, 2 * bars.kHalfH);
  spr.pushSprite(0, 0);
  lcd.clearClipRect();
}

// ===== boot splash =====
// The buddy is not idle during boot: wifi_start can block for 15 s. Showing
// the logo plus what it is actually doing turns that wait into a diagnosis.
char s_status[32] = "starting";
volatile bool s_boot_ready = false;
std::mutex s_status_mu;

void draw_logo(int ox, int oy) {
  // Same clip as draw_eye: skip whole rows rather than testing every pixel.
  int y0 = 0, y1 = kLogoH - 1;
  if (oy + y0 < 0) y0 = -oy;
  if (oy + y1 > H - 1) y1 = H - 1 - oy;
  for (int y = y0; y <= y1; y++)
    for (int x = 0; x < kLogoW; x++) {
      const uint8_t a = kLogoA[y * kLogoW + x];
      if (a) blend_at(fb, ox + x, oy + y, kLogoRGB[y * kLogoW + x], a / 255.f);
    }
}

inline uint16_t scale_rgb(uint16_t c, float k) {
  int r = ((c >> 11) & 0x1F), g = ((c >> 5) & 0x3F), b = (c & 0x1F);
  r = static_cast<int>(r * k);
  g = static_cast<int>(g * k);
  b = static_cast<int>(b * k);
  if (r > 31) r = 31;
  if (g > 63) g = 63;
  if (b > 31) b = 31;
  return static_cast<uint16_t>((r << 11) | (g << 5) | b);
}

// CRT / VHS damage, applied to the finished frame. amt 1 is barely a signal,
// 0 is clean. Effects in the order a real bad signal applies them.
// Every effect below is ROW-LOCAL: none of them reads a row other than the one
// being written. The seed comes from the caller rather than esp_random() here
// so that one frame's damage is one reproducible sequence — it is what made
// the effect survive being drawn in horizontal bands, back when the classic
// ESP32 had to, and it is still what makes a frame replayable when debugging.
// xorshift32, not an LCG: the snow reads bits 20-24 for brightness and 0-8 for
// position, and an LCG's low bits are too regular for that (and a shifted-down
// LCG loses the high bits entirely, which silently turned every fleck grey).
// Seeds are forced odd by the caller, so the state can never reach 0.
uint32_t g_glitch_seed = 1;
inline uint32_t grnd() {
  g_glitch_seed ^= g_glitch_seed << 13;
  g_glitch_seed ^= g_glitch_seed >> 17;
  g_glitch_seed ^= g_glitch_seed << 5;
  return g_glitch_seed;
}

void glitch_frame(float amt, int roll, uint32_t seed) {
  if (amt <= 0.f) return;
  static uint16_t row[W];
  g_glitch_seed = seed;

  const float dim = 1.0f - 0.28f * amt;                 // scanlines
  for (int y = 1; y < H; y += 2) {
    uint16_t* r = row_ptr(y);
    for (int x = 0; x < W; x++) r[x] = to_store(scale_rgb(from_store(r[x]), dim));
  }

  const int bands = 2 + grnd() % 5 + static_cast<int>(amt * 4);
  for (int i = 0; i < bands; i++) {                     // sync loss: band tearing
    const int y0 = grnd() % H, hgt = 2 + grnd() % 14;
    const int dx = static_cast<int>((static_cast<int>(grnd() % 41) - 20) * amt);
    if (!dx) continue;
    for (int y = y0; y < y0 + hgt && y < H; y++) {
      uint16_t* r = row_ptr(y);
      memcpy(row, r, sizeof row);
      for (int x = 0; x < W; x++) {
        const int sx = x - dx;
        r[x] = (sx >= 0 && sx < W) ? row[sx] : 0;
      }
    }
  }

  for (int i = 0; i < 2; i++) {                         // colour carrier mistrack
    const int y0 = grnd() % H, hgt = 6 + grnd() % 26;
    const int dx = 1 + static_cast<int>(amt * 7);
    for (int y = y0; y < y0 + hgt && y < H; y++) {
      uint16_t* r = row_ptr(y);
      memcpy(row, r, sizeof row);
      for (int x = 0; x < W; x++) {
        const int xr = x - dx < 0 ? 0 : x - dx;
        const int xb = x + dx >= W ? W - 1 : x + dx;
        r[x] = to_store((from_store(row[xr]) & 0xF800) |
                        (from_store(row[x]) & 0x07E0) |
                        (from_store(row[xb]) & 0x001F));
      }
    }
  }

  for (int y = roll; y < roll + 22 && y < H; y++) {     // vertical hold slipping
    if (y < 0) continue;
    uint16_t* r = row_ptr(y);
    for (int x = 0; x < W; x++)
      r[x] = to_store(scale_rgb(from_store(r[x]), 1.0f + 0.9f * amt));
  }

  const int flecks = static_cast<int>(amt * 900);       // snow
  for (int i = 0; i < flecks; i++) {
    const uint32_t r = grnd();
    const uint8_t v = (r >> 20) & 0x1F;
    put_at(fb, r % W, (r >> 9) % H,
           to_store(v > 20 ? 0xFFFF : rgb(v * 6, v * 6, v * 6)));
  }
}

void draw_splash(float amt, int roll, bool with_logo) {
  const uint32_t seed = esp_random() | 1u;  // one draw of the damage per frame
  render_frame([&] {
    if (with_logo) draw_logo((W - kLogoW) / 2, (H - kLogoH) / 2 - 12);
    {
      std::lock_guard<std::mutex> lock(s_status_mu);
      facetext::draw(fb, facetext::kSmall, s_status, CX, 206, rgb(163, 173, 176));
    }
    glitch_frame(amt, roll, seed);
  });
}

void splash_boot() {
  // Tune in: heavy damage decaying to a clean picture.
  const int64_t t0 = esp_timer_get_time();
  int roll = -30;
  for (;;) {
    const float t = (esp_timer_get_time() - t0) / 1600000.f;
    if (t >= 1.f) break;
    draw_splash(t < 0.22f ? 1.0f : clampf((1.f - t) / 0.78f, 0.f, 1.f), roll, t > 0.12f);
    roll += 11;
    if (roll > H) roll = -30;
  }
  // Then hold, updating the status line, until the rest of the system says go.
  while (!s_boot_ready) {
    draw_splash(0.f, 0, true);
    vTaskDelay(pdMS_TO_TICKS(120));
  }
  // Glitch back out into the face, so the visual language is consistent.
  const int64_t t1 = esp_timer_get_time();
  while (esp_timer_get_time() - t1 < 420000) {
    const float t = (esp_timer_get_time() - t1) / 420000.f;
    const uint32_t seed = esp_random() | 1u;
    render_frame([&] {
      if (t < 0.5f) draw_logo((W - kLogoW) / 2, (H - kLogoH) / 2 - 12);
      else paint_still(fb, *s_face, 100, 0, 0), paint_live(fb, *s_face, 100, 0, 0, 0.f);
      glitch_frame(0.85f, static_cast<int>(t * H), seed);
    });
  }
}

// ===== the technical clocks =====
constexpr int kGlitchMs = 550;   // when the minute changes
labclock::Levels s_levels;

void draw_lab(labclock::Style style, const labclock::Now& now, float glitch) {
  static labclock::Backdrop still;
  static bool asked = false;
  if (!asked) {   // the first time somebody wants one of these
    asked = true;
    still.use(static_cast<uint16_t*>(heap_caps_malloc(W * H * sizeof(uint16_t), MALLOC_CAP_SPIRAM)));
  }
  labclock::paint(fb, style, now, still);
  if (glitch > 0) glitch_frame(0.8f * glitch * sqrtf(glitch), static_cast<int>((1 - glitch) * H), esp_random() | 1u);
  s_eyes = {};
  lcd.startWrite();
  s_tiles.each_changed(fb, [](int x, int y, int w, int h) {
    lcd.setClipRect(x, y, w, h);
    spr.pushSprite(0, 0);
  });
  lcd.clearClipRect();
  lcd.endWrite();
}

labclock::Now lab_now(const ClockText& text, const std::vector<TimerInfo>& timers, labclock::Doing doing, int64_t now) {
  static int rssi = 0, free_kb = 0;
  static int64_t asked = -10000;
  if (now - asked > 2000) {
    asked = now;
    rssi = wifi_rssi();
    free_kb = static_cast<int>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024);
  }
  labclock::Now is;
  is.time = text.time;
  is.date = labclock::capitals(text.date);
  is.half = text.half.empty() ? "" : text.hour < 12 ? "AM" : "PM";
  is.hour = text.hour, is.minute = text.minute, is.second = text.second;
  is.part = text.ms / 1000.f;
  is.ms = static_cast<uint32_t>(now);
  is.doing = doing;
  is.voice = &s_levels;
  is.timers = static_cast<int>(std::min<size_t>(timers.size(), 3));
  for (int i = 0; i < is.timers; i++) is.timer[i] = {timers[i].left_s, timers[i].total_s};
  is.rssi = rssi;
  is.free_kb = free_kb;
  is.up_s = static_cast<uint32_t>(now / 1000);
  return is;
}

// ===== speech / gaze state =====
std::mutex s_say_mu;
char s_say_text[256];   // the voice reads all of it, and these are its words
volatile int64_t s_say_until = 0;
volatile bool s_say_dirty = false;
std::string s_aloud;        // the last words that asked for a voice
bool s_only_voice = false;  // these are for the screen only if they have none

// What must not go by unseen: it stays until somebody touches the buddy, and comes
// back after anything it says meanwhile.
constexpr int64_t kNoticeMs = 60 * 1000;   // when it does not wait for them
std::mutex s_notice_mu;                // short: face_notice() cannot wait for a frame
Notices s_notices;

// Of only an emoji nothing can be drawn, and it is there all the same.
std::string notice_text(const std::string& text) {
  char shown[128];
  latin1::copy_display_text(shown, sizeof shown, text.c_str());
  return *shown ? shown : "...";
}

// The one there is now, or "".
std::string notice_now(int64_t now, bool covered) {
  std::lock_guard<std::mutex> lock(s_notice_mu);
  return s_notices.now(now, covered) ? s_notices.text() : std::string();
}

// Somebody saw it. Not with the lock: whoever hears of it may write to flash.
void notice_seen(const Notice& notice) {
  if (notice.seen) notice.seen(notice.id);
}

std::mutex s_clock_mu;
ClockShow s_clock;
// The loudest since the last frame.
constexpr float kNoSound = -100;
std::atomic<float> s_level{kNoSound};

// ===== ap mode =====
volatile bool s_ap_mode = false;
char s_ap_qr[128] = {0};
std::mutex s_qr_mu;

// face.look sets a target; while active the eyes follow it instead of doing
// idle saccades. Any Sense or reflex can drive it. The target expires so the
// buddy always drifts back to being itself.
volatile int s_look_tx = 0, s_look_ty = 0;
volatile int64_t s_look_until = 0;

// The voice that says the words: whether it is on it, from asking for the sound to the end
// of it, and how loud it is.
std::atomic<uint32_t> s_voice_turn{0};   // odd while it is
std::atomic<float> s_voice{kNoSound};

// While something moves. It never asks for the panel without a pause: see the end of the loop.
constexpr int kFrameMs = 25, kRestMs = 8;
constexpr int kBreathMs = 100;   // between two frames of a face that only breathes
constexpr int kHearMs = 400;     // and of one that listens: the ring goes with the voice, and comes first

void face_task(void*) {
  follow_face();
  splash_boot();
  s_dirty = true;

  FaceMotion motion(esp_random);
  motion.face(s_face);
  Speech speech;
  bool fast = false, drew_text = false, drew_qr = false;
  int64_t drawn = 0, spoke = 0;   // when the last frame of the face and the last step of speech were
  FaceMotion::Now drew;
  std::string drew_notice;
  std::string drew_clock;   // "" while the eyes are there
  int64_t next_clock = 0;
  HearingBars bars;
  int64_t stepped = 0;
  int bars_y = 0;
  std::string drew_pin;
  int64_t next_timers = 0;
  std::vector<TimerInfo> timers;
  std::string drew_lab;   // the style and the minute of the technical clock on the panel, or ""
  std::string drew_time, time_before;   // on it, and what it said before the last change
  int64_t glitch_from = -kGlitchMs;
  UnderTime was_under = UnderTime::kDate;
  for (;;) {
    const int64_t now = now_ms();
    follow_face();
    motion.face(s_face);

    // Before speech: somebody is waiting to type it, and a pack that talks all
    // the time would hide it. After the portal, where there is nothing to unlock.
    // Asked for here and not announced on the bus: see access.h.
    const std::string pin = s_ap_mode ? std::string() : access_pin();
    if (pin != drew_pin) {
      drew_pin = pin;
      if (pin.empty()) {   // whatever it was covering
        s_dirty = true;
        s_say_dirty = true;
      } else {
        draw_pin(pin);
      }
    }
    if (!pin.empty()) {
      notice_now(now, true);
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }

    if (s_say_dirty) {
      char text[sizeof s_say_text];
      bool only_voice;
      {
        std::lock_guard<std::mutex> lock(s_say_mu);
        s_say_dirty = false;
        memcpy(text, s_say_text, sizeof text);
        only_voice = s_only_voice;
      }
      if (now < s_say_until) speech.begin(text, words_width(), now, s_voice_turn, only_voice);
      if (drew_text) {   // the new ones can be hidden, and then nothing goes over these
        drew_text = false;
        s_dirty = true;
      }
    }
    const bool saying = speech.step(now, s_say_until, static_cast<int>(std::clamp<int64_t>(now - spoke, 1, 200)),
                                    s_voice_turn, s_voice.exchange(kNoSound));
    spoke = now;
    // It talks with its face. With no face there, the words take the screen.
    bool faceless = s_ap_mode;
    {
      std::lock_guard<std::mutex> lock(s_clock_mu);
      faceless |= s_clock.visible();
    }
    if (saying && faceless && !speech.hidden) {
      notice_now(now, true);
      if (!drew_text) draw_text(speech.text.c_str());
      drew_text = true;
      vTaskDelay(pdMS_TO_TICKS(40));
      continue;
    }
    if (drew_text) { drew_text = false; s_dirty = true; }

    // Not over the QR, nor while somebody talks: there can be another one under the one
    // that they saw.
    bool covered = s_ap_mode || saying;
    {
      std::lock_guard<std::mutex> lock(s_clock_mu);
      covered |= s_clock.hearing(now);
    }
    std::string notice = notice_now(now, covered);
    if (covered) notice.clear();
    if (notice != drew_notice) { drew_notice = notice; s_dirty = true; }
    if (!notice.empty()) {
      if (s_dirty) {
        s_dirty = false;
        draw_text(notice.c_str());
      }
      vTaskDelay(pdMS_TO_TICKS(40));
      continue;
    }

    // After speech, not before it: the portal can now open on a living buddy,
    // and the QR stands in for the eyes, not for the whole creature.
    //
    // Compared with what was last drawn: s_dirty alone can be cleared by a frame
    // of eyes that was already on its way when the portal opened.
    const bool ap_mode = s_ap_mode;
    if (ap_mode != drew_qr) { drew_qr = ap_mode; s_dirty = true; }
    if (ap_mode) {
      if (s_dirty) {
        s_dirty = false;
        std::lock_guard<std::mutex> lock(s_qr_mu);
        render_frame([&] {
          spr.fillScreen(TFT_WHITE);
          // 148px QR code centered
          spr.qrcode(s_ap_qr, (W - 148)/2, (H - 148)/2, 148, 3, false);

          facetext::draw(fb, facetext::kSmall, "Escanea el QR", CX, 30, 0);
        });
      }
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }

    // Asked for and not announced, as the PIN. They count in seconds.
    if (now >= next_timers) {
      next_timers = now + 250;
      timers = timers_list();
      if (s_timers.update(timers)) {
        s_ring.make_room(s_timers.count());
        s_eyes = {};
        s_dirty = true;
      }
    }

    // No eyes: only the hour, big enough to read from across the room. If it is
    // not known, the face stays.
    bool clock;
    bool hearing;
    UnderTime under;
    const int lit = static_cast<int>(now / 400 % 3);
    {
      std::lock_guard<std::mutex> lock(s_clock_mu);
      clock = s_clock.visible();
      hearing = s_clock.hearing(now) && (!saying || speech.hidden);   // the words go where the ring is
      under = hearing ? UnderTime::kBars : s_clock.busy(now) ? UnderTime::kDots : UnderTime::kDate;
    }
    if (under != was_under) next_clock = 0;
    was_under = under;
    if (hearing != s_hearing) {   // at once: somebody is looking
      s_hearing = hearing;
      s_eyes = {};
      bars.rest();
      s_ring.rest();
      s_levels.clear();
      stepped = now;
      s_dirty = true;
      s_level = kNoSound;   // what a turn with a sentence over it left there
      next_clock = 0;
    }
    labclock::Style style;
    if (ClockText text; clock && now >= next_clock && clock_face(&text) && labclock::style_of(text.style, &style)) {
      const labclock::Doing doing = hearing ? labclock::Doing::kHears
                                    : under == UnderTime::kDots ? labclock::Doing::kThinks : labclock::Doing::kNothing;
      if (hearing) {
        s_ring.step(s_level.exchange(kNoSound), static_cast<int>(now - stepped));
        s_levels.add(s_ring.level());
        stepped = now;
      }
      const std::string minute = text.style + ' ' + text.time;
      if (drew_lab.empty()) s_tiles.forget();
      else if (drew_lab != minute) glitch_from = now, time_before = drew_time;
      drew_time = text.time;
      s_dirty = false;
      drew_clock = drew_lab = minute;
      labclock::Now is = lab_now(text, timers, doing, now);
      is.was = time_before;
      is.turn = clampf(static_cast<float>(now - glitch_from) / kGlitchMs, 0.f, 1.f);
      // The island turns its coins instead.
      draw_lab(style, is, style == labclock::Style::kIsland ? 0 : 1 - is.turn);
      const int64_t took = now_ms() - now;
      const bool moves = now < glitch_from + kGlitchMs;
      next_clock = now + (moves ? 40 : labclock::frame_ms(style, doing, text.ms));
      vTaskDelay(pdMS_TO_TICKS(std::max({int64_t{kRestMs}, took / 4, std::min<int64_t>(next_clock - now, 40) - took})));
      continue;
    }
    if (!drew_lab.empty()) {
      if (clock && now < next_clock) {
        vTaskDelay(pdMS_TO_TICKS(std::clamp<int64_t>(next_clock - now, 1, 40)));
        continue;
      }
      drew_lab.clear();   // another style, or the face
      s_dirty = true;
    }
    if (clock ? now >= next_clock || (s_dirty && !drew_clock.empty()) : !drew_clock.empty()) {
      ClockText text;
      if (!clock || !clock_face(&text)) {
        if (!drew_clock.empty()) s_dirty = true;
        drew_clock.clear();
      } else {
        if (inside_rings()) text.stacked = false;
        const std::string all = text.time + text.date + text.half + (text.stacked ? '|' : ' ') +
                                std::to_string(static_cast<int>(under)) + (under == UnderTime::kDots ? std::to_string(lit) : "");
        if (s_dirty || drew_clock != all) {
          s_dirty = false;
          drew_clock = all;
          draw_clock(text, under, lit, bars);
          bars_y = date_y(text);
        }
      }
      next_clock = now + (under == UnderTime::kDots ? 200 : 500);
    }
    if (!drew_clock.empty()) {
      if (hearing) {
        s_ring.step(s_level.exchange(kNoSound), static_cast<int>(now - stepped));
        stepped = now;
        bars.step(s_ring.level());
        draw_bars(bars, bars_y);
      }
      vTaskDelay(pdMS_TO_TICKS(40));
      continue;
    }

    if (hearing) {
      s_ring.step(s_level.exchange(kNoSound), static_cast<int>(now - stepped));
      stepped = now;
    }
    FaceMotion::Now is;
    is.listens = hearing;
    is.talks = saying && !speech.hidden;   // only the words need the room
    is.thinks = under == UnderTime::kDots && !saying;
    is.sounds = saying && speech.sounds;
    is.voice = speech.open;
    is.looks = now < s_look_until;
    is.look_x = s_look_tx;
    is.look_y = s_look_ty;
    is.sway = hearing ? s_ring.sway() : VoiceRing::kSway;
    const bool other = is.listens != drew.listens || is.talks != drew.talks || is.sounds != drew.sounds || is.thinks != drew.thinks ||
                       is.looks != drew.looks || is.look_x != drew.look_x || is.look_y != drew.look_y;
    if (s_dirty || other || fast || now >= drawn + (hearing ? kHearMs : kBreathMs)) {
      s_dirty = false;
      const FaceMotion::Frame frame = motion.step(static_cast<int>(std::min<int64_t>(now - drawn, 1000)), is);
      drawn = now;
      drew = is;
      fast = frame.fast;
      draw_face(frame, saying && !speech.hidden && motion.up() ? speech.words.line() : std::string());
    } else if (hearing) {
      draw_ring();
    }
    // The LED ring is under this task and needs what it leaves. A face that never stops
    // drawing does it less often, and rests as long as it took: a pack can ask for one that
    // takes more than a tenth of a second.
    const int64_t took = now_ms() - now;
    vTaskDelay(pdMS_TO_TICKS(std::max({int64_t{kRestMs}, took / 4, (fast ? kFrameMs : 40) - took, fast ? 0 : took})));
  }
}

}  // namespace

void face_notice(const std::string& text) {
  std::lock_guard<std::mutex> lock(s_notice_mu);
  s_notices.add({notice_text(text), kNoticeMs}, now_ms());
}

void face_notice_until_seen(const std::string& text, uint32_t id, void (*seen)(uint32_t id)) {
  std::lock_guard<std::mutex> lock(s_notice_mu);
  s_notices.add({notice_text(text), 0, id, seen}, now_ms());
}

void face_notice_drop(uint32_t id) {
  std::lock_guard<std::mutex> lock(s_notice_mu);
  s_notices.drop(id);
}

void face_hearing(float dbfs) {
  if (dbfs > s_level) s_level = dbfs;   // one writer; a frame in between loses 32 ms
}

void face_voice(bool on) {
  uint32_t turn = s_voice_turn;
  while (turn % 2 != on && !s_voice_turn.compare_exchange_weak(turn, turn + 1)) {}
}

void face_voice_level(float dbfs) {
  if (dbfs > s_voice) s_voice = dbfs;   // as in face_hearing()
}

void face_unsaid(const std::string& text) {
  std::lock_guard<std::mutex> lock(s_say_mu);
  if (!s_only_voice || text != s_aloud) return;   // they are on the screen, or others came after
  s_only_voice = false;
  s_say_until = now_ms() + 1500;   // and as long as it takes to read them
  s_say_dirty = true;
}

void face_start() {
  lcd.claim_bus();  // before init(); see the comment on the method
  lcd.init();
  // Dark until there is something to show. This has to come AFTER init():
  // LGFX_Device starts at _brightness = 127 and init_impl() replays that
  // value at the very end, so a setBrightness(0) beforehand is both undone
  // and, since the PWM light is not up yet, good for two LEDC errors in the
  // log. Afterwards it costs nothing and actually holds.
  lcd.setBrightness(0);

  spr.setColorDepth(16);
  spr.setPsram(false);  // internal RAM is ~2x faster to draw into, and it fits
  if (!spr.createSprite(W, H)) {
    spr.setPsram(true);
    if (!spr.createSprite(W, H)) { ESP_LOGE(TAG, "no memory for the frame"); return; }
  }
  fb = static_cast<uint16_t*>(spr.getBuffer());
  ESP_LOGI(TAG, "frame %dx%d (%u B)", W, H, static_cast<unsigned>(W) * H * 2);

  bus().subscribe("face.emotion", [](const Event& ev) {
    if (emotion_index(ev.payload.c_str()) < 0) {
      ESP_LOGW(TAG, "unknown emotion '%s'", ev.payload.c_str());
      return;
    }
    std::lock_guard<std::mutex> lock(s_wanted_mu);
    s_wanted = ev.payload;
  });
  // It comes back as face.say, and that one can also be only for the screen. Of two that
  // are published together the first one can be taken for one of those: it shows, which is
  // the side to be wrong on.
  bus().subscribe("speech.say", [](const Event& ev) {
    std::lock_guard<std::mutex> lock(s_say_mu);
    s_aloud = ev.payload;
  });
  bus().subscribe("face.say", [](const Event& ev) {
    const bool voice = config_get().voice_answers == "voice";
    std::lock_guard<std::mutex> lock(s_say_mu);
    s_only_voice = voice && ev.payload == s_aloud;
    latin1::copy_display_text(s_say_text, sizeof s_say_text, ev.payload.c_str());
    const int64_t hold = 1500 + 60 * static_cast<int64_t>(ev.payload.size());
    s_say_until = now_ms() + (hold > 8000 ? 8000 : hold);
    s_say_dirty = true;
  });
  bus().subscribe("face.clock", [](const Event& ev) {
    std::lock_guard<std::mutex> lock(s_clock_mu);
    if (!s_clock.event(ev.payload)) ESP_LOGW(TAG, "unknown face.clock '%s'", ev.payload.c_str());
  });
  // A finger is somebody who saw it, and who wants the face back.
  bus().subscribe("touch.down", [](const Event&) {
    Notice notice;
    bool saw, waiting;
    {
      std::lock_guard<std::mutex> lock(s_notice_mu);
      waiting = s_notices.any();
      saw = s_notices.touched(now_ms(), &notice);
    }
    if (saw) notice_seen(notice);
    // Under a sentence: this finger brings it up, and the next one takes it. A pack that
    // never stops talking would keep it there for good.
    if (waiting) {
      s_say_until = 0;
      return;
    }
    std::lock_guard<std::mutex> lock(s_clock_mu);
    s_clock.touched();
  });
  // So is whoever talks to it, but "Hey, Buddy" can be a television, and after an answer
  // the microphone opens by itself: only when there were words, in brain.owner.
  bus().subscribe("voice.listening", [](const Event&) {
    {
      std::lock_guard<std::mutex> lock(s_notice_mu);
      s_notices.listening(now_ms());
    }
    s_say_until = 0;   // the sentence that they cut would hide that it listens
    std::lock_guard<std::mutex> lock(s_clock_mu);
    s_clock.somebody();
    s_clock.answered();   // the dots of a turn that this one replaces
    s_clock.listening(now_ms());
  });
  bus().subscribe("voice.thinking", [](const Event&) {
    std::lock_guard<std::mutex> lock(s_clock_mu);
    s_clock.heard();
    s_clock.thinking(now_ms());
  });
  bus().subscribe("voice.idle", [](const Event&) {
    {
      std::lock_guard<std::mutex> lock(s_notice_mu);
      s_notices.nobody();
    }
    std::lock_guard<std::mutex> lock(s_clock_mu);
    s_clock.heard();
    s_clock.answered();
  });
  // What was heard had words in it. voice.thinking comes before that is known.
  bus().subscribe("brain.owner", [](const Event&) {
    Notice notice;
    bool saw;
    {
      std::lock_guard<std::mutex> lock(s_notice_mu);
      saw = s_notices.talked(&notice);
    }
    if (saw) notice_seen(notice);
  });
  for (const char* here : {"brain.owner", "nfc.tag"})
    bus().subscribe(here, [](const Event&) {
      std::lock_guard<std::mutex> lock(s_clock_mu);
      s_clock.somebody();
    });
  bus().subscribe("brain.thinking", [](const Event&) {
    std::lock_guard<std::mutex> lock(s_clock_mu);
    s_clock.thinking(now_ms());
  });
  // Without a key or a network a question has an error and no brain.idle. "busy" is
  // about one that was turned away while this one goes on.
  bus().subscribe("brain.error", [](const Event& ev) {
    if (ev.payload == "busy") return;
    std::lock_guard<std::mutex> lock(s_clock_mu);
    s_clock.answered();
  });
  // main's own brain.idle can land after the next queued question began, and then its
  // dots are missing. The ring has the same gap.
  for (const char* over : {"brain.reply", "brain.idle"})
    bus().subscribe(over, [](const Event&) {
      std::lock_guard<std::mutex> lock(s_clock_mu);
      s_clock.answered();
    });
  // face.look "x,y" (each -100..100) points the eyes at a spot on the screen.
  bus().subscribe("face.look", [](const Event& ev) {
    int x = 0, y = 0;
    sscanf(ev.payload.c_str(), "%d,%d", &x, &y);
    if (x < -100) x = -100; else if (x > 100) x = 100;
    if (y < -100) y = -100; else if (y > 100) y = 100;
    s_look_tx = x * 30 / 100;
    s_look_ty = y * 22 / 100;
    s_look_until = now_ms() + 1500;
  });
  // The boot splash's status line is driven by whatever app_main is actually
  // doing — a real step, not a timer.
  bus().subscribe("boot.status", [](const Event& ev) {
    std::lock_guard<std::mutex> lock(s_status_mu);
    strncpy(s_status, ev.payload.c_str(), sizeof s_status - 1);
    s_status[sizeof s_status - 1] = '\0';
  });
  bus().subscribe("boot.ready", [](const Event&) { s_boot_ready = true; });
  
  bus().subscribe("config.setup", [](const Event& ev) {
    std::lock_guard<std::mutex> lock(s_qr_mu);
    snprintf(s_ap_qr, sizeof(s_ap_qr), "WIFI:T:WPA;S:%s;P:%s;;", ev.payload.c_str(),
             wifi_portal_password().c_str());
    s_say_until = 0;   // the QR is the cue to let go of BOOT; it cannot wait 8 s
    s_ap_mode = true;
    s_dirty = true;
  });

  // The QR leaves when the AP is really down, not when someone asks for it:
  // hiding it on the gesture left an open network with nothing on screen.
  bus().subscribe("config.closed", [](const Event&) {
    s_ap_mode = false;
    s_dirty = true;
  });

  // First frame is pure noise, so the backlight can come straight up: the
  // static IS the fade-in, and the uninitialised panel is never seen.
  render_frame([seed = esp_random() | 1u] { glitch_frame(1.f, 40, seed); });
  lcd.setBrightness(160);

  xTaskCreatePinnedToCore(face_task, "face", 6144, nullptr, 4, nullptr, 1);
}

}  // namespace buddy
