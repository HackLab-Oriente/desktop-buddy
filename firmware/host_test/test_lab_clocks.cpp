// The technical clocks, drawn into a frame of its exact size: with ASan, a pixel out of it
// ends the test. And the pieces that go to the panel leave it like the frame.
#include "lab_clocks.h"

#include <cstdio>
#include <memory>

using namespace buddy;
using namespace buddy::labclock;

#define CHECK(c) do { if (!(c)) { printf("line %d: %s\n", __LINE__, #c); return 1; } checks++; } while (0)
static int checks = 0;
constexpr int kPixels = facepaint::W * facepaint::H;

static Now at(int hour, int minute, int second, float part, bool twelve) {
  Now t;
  t.time = print("%d:%02d", twelve ? (hour % 12 ? hour % 12 : 12) : hour, minute);
  t.date = capitals("mié 28 dic");
  t.half = twelve ? (hour < 12 ? "AM" : "PM") : "";
  t.hour = hour, t.minute = minute, t.second = second, t.part = part;
  t.ms = static_cast<uint32_t>(hour * 3600 + minute * 60 + second) * 1000 + static_cast<uint32_t>(part * 1000);
  t.rssi = -58, t.free_kb = 84, t.up_s = t.ms;
  return t;
}

int main() {
  std::unique_ptr<uint16_t[]> fb(new uint16_t[kPixels]), panel(new uint16_t[kPixels]);
  CHECK(capitals("mié 3 sáb ñ ÷ x") == "MIÉ 3 SÁB Ñ ÷ X" && capitals("\xC3") == "\xC3");
  Style style;
  CHECK(!style_of("line", &style) && !style_of("", &style) && style_of("gauge", &style) && style == Style::kGauge);
  CHECK(left(0) == "0:00" && left(5999) == "99:59" && left(6000) == "1h40" && left(86400) == "24h00");

  Levels voice;
  CHECK(voice.ago(0) == 0 && voice.ago(-1) == 0 && voice.ago(Levels::kSize) == 0);
  for (int i = 0; i < 200; i++) voice.add(i % 7 / 3.f - 0.5f);   // also out of 0..1
  voice.add(0.25f);
  CHECK(voice.ago(0) == 0.25f && voice.ago(1) >= 0 && voice.ago(1) <= 1);

  // Every state, with the numbers that a clock can have and some that it cannot.
  Tiles tiles;
  std::unique_ptr<uint16_t[]> kept(new uint16_t[kPixels]), plain(new uint16_t[kPixels]);
  Backdrop still, none;
  int most = 0;
  still.use(kept.get());
  int sent = 0, frames = 0;
  uint32_t n = 1;
  for (int s = 0; s < kStyles; s++)
    for (int doing = 0; doing < 3; doing++)
      for (int timers = 0; timers <= 3; timers++)
        for (int i = 0; i < 12; i++, n++) {
          Now t = at(n * 7 % 24, n * 13 % 60, i == 11 ? 60 : n * 11 % 60, i / 11.f, i % 2);
          t.doing = static_cast<Doing>(doing);
          t.voice = i == 3 ? nullptr : &voice;
          t.timers = timers;
          static constexpr Now::Timer kSome[] = {{215, 300}, {0, 0}, {86400, 86400}, {500, 3}, {4294967295u, 1}, {59, 60}, {6000, 7000}};
          for (int j = 0; j < timers; j++) t.timer[j] = kSome[(n + j) % 7];
          if (i == 5) t.ms = 4294967295u, t.rssi = 0, t.up_s = 4294967295u;
          if (i == 6) t.time = "", t.date = "";
          if (i > 6) t.was = i == 7 ? "" : i == 8 ? "9:59" : "123:456:789", t.turn = (i - 6) / 5.f;
          paint(fb.get(), static_cast<Style>(s), t, still);
          // The same as with nothing kept, but for how a pulse goes under the pins.
          paint(plain.get(), static_cast<Style>(s), t, none);
          int other = 0;
          for (int p = 0; p < kPixels; p++) other += fb[p] != plain[p];
          most = std::max(most, other);
          CHECK(s == 0 ? other < 700 : other == 0);
          tiles.each_changed(fb.get(), [&](int x, int y, int w, int h) {
            for (int row = y; row < y + h; row++) std::copy_n(&fb[row * facepaint::W + x], w, &panel[row * facepaint::W + x]);
            sent += w * h;
          });
          frames++;
          CHECK(std::equal(fb.get(), fb.get() + kPixels, panel.get()));
        }
  printf("board: %d pixels of the pulses differ at most\n", most);
  // At rest little of it changes: that is what makes it cheap to leave on.
  for (int s = 0; s < kStyles; s++) {
    sent = 0;
    for (int i = 0; i < 40; i++) {
      paint(fb.get(), static_cast<Style>(s), at(10, 45, 20 + i / 20, i % 20 / 20.f, false), still);
      if (i == 0) tiles.forget();
      tiles.each_changed(fb.get(), [&](int, int, int w, int h) { sent += i ? w * h : 0; });
    }
    printf("style %d sends %.0f%% of the screen in each frame\n", s, 100.f * sent / 39 / kPixels);
    CHECK(sent / 39 < kPixels / 4);
  }
  // The hour is there while it listens, thinks and counts: other minutes are another picture.
  for (int s = 0; s < kStyles; s++)
    for (int doing = 0; doing < 3; doing++) {
      Now t = at(10, 45, 20, 0, false);
      t.doing = static_cast<Doing>(doing), t.voice = &voice, t.timers = 3;
      for (auto& timer : t.timer) timer = {100, 200};
      paint(fb.get(), static_cast<Style>(s), t, still);
      t.was = t.time, t.time = "10:46";
      paint(panel.get(), static_cast<Style>(s), t, still);
      CHECK(!std::equal(fb.get(), fb.get() + kPixels, panel.get()));
    }
  // A coin that is being turned over is the old digit first, and then the new one.
  {
    Now t = at(10, 0, 0, 0, false), before = at(9, 59, 0, 0, false);
    const auto differs = [&](const Now& a, const Now& b) {
      paint(fb.get(), Style::kIsland, a, still);
      paint(panel.get(), Style::kIsland, b, none);
      return !std::equal(fb.get(), fb.get() + kPixels, panel.get());
    };
    CHECK(!differs(t, t));
    t.was = before.time, t.turn = 0.3f;
    CHECK(differs(t, at(10, 0, 0, 0, false)));
    t.turn = 1;
    CHECK(!differs(t, at(10, 0, 0, 0, false)));
    CHECK(Coast().n == Coast::kMax);   // the road goes all the way around
  }
  // A minute of the island, frame after frame: what is added to the kept drawing is what is
  // drawn from nothing. And its clock can go back.
  for (const int from : {0, 30, 10}) {
    for (int i = 0; i < 600; i++) {
      Now t = at(11, 28, 0, i % 10 / 10.f, false);
      t.second = (from + i / 10) % 60;
      t.was = "11:27", t.turn = from || i > 5 ? 1.f : i / 6.f;
      paint(fb.get(), Style::kIsland, t, still);
      paint(plain.get(), Style::kIsland, t, none);
      CHECK(std::equal(fb.get(), fb.get() + kPixels, plain.get()));
    }
  }
  // The same for the ones of table_clocks.h, and also when what they do changes in between.
  for (const Style each : {Style::kCounty, Style::kMosaic, Style::kOutbreak})
    for (const int from : {0, 47, 20}) {
      for (int i = 0; i < 600; i++) {
        Now t = at(from == 20 ? 9 : 10, from == 0 ? 0 : 45 + from % 3, 0, i % 10 / 10.f, from == 47);
        t.second = (from + i / 10) % 60;
        t.was = from ? "10:44" : "9:59", t.turn = i > 5 ? 1.f : i / 6.f;
        t.voice = &voice;
        t.doing = i / 60 % 4 == 1 ? Doing::kHears : i / 60 % 4 == 2 ? Doing::kThinks : Doing::kNothing;
        t.timers = i / 100 % 4;
        for (auto& timer : t.timer) timer = {static_cast<uint32_t>(600 - i), 600};
        paint(fb.get(), each, t, still);
        paint(plain.get(), each, t, none);
        CHECK(std::equal(fb.get(), fb.get() + kPixels, plain.get()));
      }
    }
  // The county is whole at the end of the hour, whatever the day, and each of its tiles goes
  // next to another one with the same edge.
  for (uint32_t seed = 0; seed < 300; seed++) {
    County land;
    land.build(seed);
    CHECK(land.n == County::kTiles && County::by(59) == land.n && County::by(60) == land.n && County::by(-1) == 1);
    for (int i = 1; i < land.n; i++) {
      const County::Tile& a = land.tile[i];
      int beside = 0;
      for (int j = 0; j < i; j++) {
        const County::Tile& b = land.tile[j];
        const int dr = b.row - a.row, dq = b.col - a.col;
        CHECK(dr || dq);
        if (abs(dr) + abs(dq) != 1) continue;
        beside++;
        const int side = dr < 0 ? 0 : dq > 0 ? 1 : dr > 0 ? 2 : 3;
        CHECK(a.edge[side] == b.edge[(side + 2) % 4]);
      }
      CHECK(beside > 0);
    }
  }
  // Their letters are only the ones they need.
  for (const char* word : {"dom", "lun", "mar", "mié", "jue", "vie", "sáb", "ene", "feb", "mar", "abr", "may", "jun", "jul",
                           "ago", "sep", "oct", "nov", "dic", "0123456789 ampm"}) {
    const std::string all = capitals(word);
    for (const char *p = all.data(), *end = p + all.size(); p != end;) {
      const uint32_t c = facetext::next_char(p, end);
      for (const facetext::Face* face : {&facetext::kSlab, &facetext::kCinzel, &facetext::kJosefin, &facetext::kBarlow}) {
        const facetext::Glyph* g = facetext::glyph(*face, c);
        CHECK(g && g->advance > 0);
      }
    }
  }
  for (const char c : std::string("escuchandopensando0123456789:h"))
    for (const facetext::Face* face : {&facetext::kSlab, &facetext::kCinzel, &facetext::kJosefin, &facetext::kBarlow})
      CHECK(facetext::glyph(*face, c)->advance > 0);
  for (const char c : std::string("0123456789:h")) CHECK(facetext::glyph(facetext::kSlabTiny, c)->advance > 0);
  printf("lab clocks: %d frames, %d checks OK\n", frames, checks);
}
