// Host test for the words on the face: they fit the round panel, all of them.
//   c++ -std=c++17 -I../components/expressions -I../components/expressions/include test_face_text.cpp
#include "face_font.h"

#include <cstdio>
#include <cstring>

using namespace buddy;
using namespace buddy::facetext;

#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)

static uint16_t fb[facepaint::W * facepaint::H];

// Whether there is ink, and none of it is off the panel or under the bezel.
static bool on_panel() {
  bool any = false;
  for (int y = 0; y < 240; y++)
    for (int x = 0; x < 240; x++)
      if (fb[y * 240 + x]) {
        any = true;
        if ((x - 120) * (x - 120) + (y - 120) * (y - 120) > 118 * 118) return false;
      }
  return any;
}

static bool inside(const Face& face, const std::vector<std::string>& lines) {
  memset(fb, 0, sizeof fb);
  for (size_t i = 0; i < lines.size(); i++)
    draw(fb, face, lines[i], 120, static_cast<int>(120 + (i - (lines.size() - 1) / 2.f) * face.pitch), 0xFFFF);
  return on_panel();
}

static std::string joined(const std::vector<std::string>& lines) {
  std::string all;
  for (const std::string& l : lines) if (!l.empty()) all += (all.empty() ? "" : " ") + l;
  return all;
}

int main() {
  const std::vector<const Face*> faces = {&kLarge, &kMedium, &kSmall};
  std::vector<std::string> lines;

  CHECK(fit("¡Tiempo! Pasaron 20 segundos.", faces, &lines) == &kLarge);
  CHECK(joined(lines) == "¡Tiempo! Pasaron 20 segundos." && inside(kLarge, lines));
  // 127 bytes, the most face.say keeps
  const std::string longest =
      "¡Claro que sí! Te muestro la hora en mi pantalla ahora mismo, y dentro de diez minutos te aviso para que apagues el horno, ¿va?";
  const Face* face = fit(longest, faces, &lines);
  CHECK(joined(lines) == longest && inside(*face, lines));
  // all of them wide, and a single word: cut, but on the panel
  for (const std::string& hard : {std::string(127, 'W'), std::string("Ñ") + std::string(125, 'M'),
                                  std::string("WWWWWWWWWWWWWWWWWWWW WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW WWWWWWWW")})
    CHECK(inside(*fit(hard, faces, &lines), lines));
  // an address does not fit in a line: it goes on in the next, and only it is cut
  CHECK(fit("Mira https://www.youtube.com/watch?v=dQw4w9WgXcQ", faces, &lines) == &kSmall);
  CHECK(lines.size() <= 4 && !lines.back().empty() && inside(kSmall, lines));
  fit("Configúralo desde http://192.168.0.122/personality.html cuando quieras, yo te espero aquí", faces, &lines);
  CHECK(joined(lines).find("Configúralo desde") == 0 && joined(lines).find("espero aquí") != std::string::npos);
  // not UTF-8, cut in half, empty, only spaces, controls
  for (const char* bad : {"\xC3", "a\xC3", "\xFF\xFE", "", "   ", "\x01\x02", "\xE2\x82\xAC"}) {
    const Face* f = fit(bad, faces, &lines);
    inside(*f, lines);
  }
  CHECK(width(kSmall, "año") > width(kSmall, "ao"));
  // the widest hours and dates of the clock, where round_face.cpp puts them
  for (const char* time : {"0:00", "20:00", "20:08", "23:38", "10:44"}) {
    memset(fb, 0, sizeof fb);
    draw(fb, kTime, time, 120, 108, 0xFFFF);
    draw(fb, kMedium, "mié 28 may p. m.", 120, 168, 0xFFFF);
    CHECK(on_panel());
  }
  for (const char* two : {"00", "20", "23", "08", "38", "44", "59"}) {
    memset(fb, 0, sizeof fb);
    draw(fb, kDigits, two, 120, 58, 0xFFFF);
    draw(fb, kDigits, two, 120, 149, 0xFFFF);
    draw(fb, kSmall, "p. m.", 210, 104, 0xFFFF);
    draw(fb, kSmall, "mié 28 may", 120, 211, 0xFFFF);
    CHECK(on_panel());
  }
  printf("face text: all tests passed\n");
}
