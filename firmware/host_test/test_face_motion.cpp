// How the face moves, a frame at a time: it has to get to where it goes, whatever comes
// in the middle, never leave its box (round_face.cpp clears no more than that) and rest
// when there is nothing to show, because the panel takes its time from the LED ring.
#include "face_font.h"
#include "face_motion.h"
#include "pack_parse.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace buddy;
using namespace buddy::facepaint;

static int checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { \
  std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)

static uint32_t s_seed = 1;
static uint32_t dice() { return s_seed = s_seed * 1664525u + 1013904223u, s_seed >> 8; }

static std::shared_ptr<const Emotion> face(const std::string& json, const char* name = "neutral") {
  std::vector<Emotion> v;
  packparse::parse_expressions(("{\"" + std::string(name) + "\":" + json + "}").c_str(), v);
  return std::make_shared<const Emotion>(v.at(0));
}

static int test_it_gets_there() {
  FaceMotion m(dice);
  m.face(face("{}"));
  const auto to = face(R"({"eye":{"shape":"heart","count":1,"width":60,"brow":1},"color":"#ff0000","mouth":"cat","pupil":"slit","cheeks":true})", "happy");
  m.face(to);
  bool shut = false, before = true;
  FaceMotion::Frame f;
  for (int ms = 0; ms < 3000; ms += 25) {
    f = m.step(25, {});
    shut |= f.open < 1;
    // What cannot be half of each changes behind the lids.
    if (!shut) before &= f.look.shape == EyeShape::Round && f.look.count == 2 && f.look.pupil == Pupil::None;
    CHECK(f.open >= 0 && f.open <= 100);
  }
  CHECK(shut && before);
  CHECK(f.look.shape == EyeShape::Heart && f.look.count == 1 && f.look.width == 60 && f.look.brow == 1);
  CHECK(f.look.mouth == Mouth::Cat && f.look.mouth_size == 1 && f.look.pupil == Pupil::Slit && f.look.cheeks);
  CHECK(f.look.r == 255 && f.look.g == 0);
  return 0;
}

// One frame at a time, as slow as a face can be, it is still seen shut.
static int test_a_slow_face_blinks() {
  FaceMotion m(dice);
  m.face(face(R"({"blink_ms":200})"));
  int shut = 0;
  for (int i = 0; i < 100; i++) shut += m.step(140, {}).open < 1;
  CHECK(shut > 5);
  return 0;
}

static int test_it_rests() {
  for (const char* gesture : packparse::kGestures) {
    FaceMotion m(dice);
    m.face(face("{}"));
    m.face(face("{\"blink_ms\":60000,\"gesture\":\"" + std::string(gesture) + "\"}", "other"));
    int fast = 0;
    for (int ms = 0; ms < 20000; ms += 25) fast += m.step(25, {}).fast && ms > 8000;
    CHECK(fast < 480 / 3);
  }
  CHECK(gesture_of(*face("{}", "happy")) == Gesture::Hop);
  CHECK(gesture_of(*face(R"({"gesture":"none"})", "happy")) == Gesture::None);
  CHECK(gesture_of(*face("{}", "irónica")) == Gesture::None);
  CHECK(gesture_of(*face(R"({"gesture":"??"})", "huraño")) == Gesture::Away);
  return 0;
}

// Any pack, any gesture, and everything changing all the time.
static int test_it_stays_in_its_box() {
  static const char* kFaces[] = {
      "{}", R"({"eye":{"height":120,"width":120,"second":200,"tilt":45,"gap":90},"mouth":"teeth","cheeks":true,"pupil":"shine")",
      R"({"eye":{"height":1,"width":1,"openness":1},"mouth":"smile")", R"({"eye":{"count":1,"y":60,"shape":"star","height":80},"mouth":"open")",
      R"({"eye":{"shape":"cross","y":-60},"fill":"rainbow","flow":true)", R"({"eye":{"shape":"arc","tilt":-45,"height":60},"cheeks":true)"};
  std::unique_ptr<uint16_t[]> fb(new uint16_t[W * H]);
  FaceMotion m(dice);
  FaceMotion::Now in;
  m.face(face("{}"));
  for (int i = 0; i < 4000; i++) {
    if (dice() % 12 == 0) {
      std::string json = kFaces[dice() % 6];
      if (json == "{}") json = "{\"x\":0";
      m.face(face(json + ",\"gesture\":\"" + packparse::kGestures[dice() % std::size(packparse::kGestures)] + "\"}"));
    }
    if (dice() % 20 == 0) in.talks = !in.talks;
    if (dice() % 30 == 0) in.listens = !in.listens;
    if (dice() % 30 == 0) in.thinks = !in.thinks;
    if (dice() % 30 == 0) in.looks = !in.looks, in.look_x = 30, in.look_y = -22;
    in.voice = dice() % 101 / 100.f;
    const auto f = m.step(1 + dice() % 160, in);
    std::memset(fb.get(), 0, W * H * 2);
    paint_still(fb.get(), f.look, f.open, f.gaze_x, f.gaze_y);
    paint_live(fb.get(), f.look, f.open, f.gaze_x, f.gaze_y, 0.3f);
    const Box b = face_box(f.look, f.gaze_x, f.gaze_y);
    int out = 0;
    for (int y = 0; y < H; y++)
      for (int x = 0; x < W; x++) out += fb[y * W + x] && (x < b.x0 || x >= b.x1 || y < b.y0 || y >= b.y1);
    CHECK(out == 0);
  }
  return 0;
}

static int test_words() {
  Subtitles s;
  const std::string text = "Hoy soldé un cable y nadie me aplaudió, otorrinolaringólogamente.";
  s.set(text, 140);
  std::string all;
  int turned = 0;
  for (std::string last; turned < 100;) {
    if (s.line() != last) all += last = s.line(), turned++;
    CHECK(facetext::width(Subtitles::kFace, s.line()) <= 140);
    const std::string before = s.line();
    for (int ms = 0; ms < 5000 && s.line() == before; ms += 25) s.step(25, true);
    if (s.line() == before) break;
  }
  std::string letters, wanted;
  for (char c : all) if (c != ' ') letters += c;
  for (char c : text) if (c != ' ') wanted += c;
  CHECK(letters == wanted && turned == static_cast<int>(s.pages()));
  s.again();
  CHECK(s.line().rfind("Hoy", 0) == 0);
  s.set("   ", 140);
  CHECK(s.line().empty());
  s.step(100, false);
  s.set("ñandú", 1);   // a letter in each, and it ends
  CHECK(s.pages() == 5);
  return 0;
}

static int test_lips() {
  // As much with a quiet voice as with a loud one, and shut between words.
  for (const float loud : {-6.f, -30.f}) {
    Lips lips;
    float open = 0;
    for (int i = 0; i < 20; i++) open = lips.step(loud, 25);
    CHECK(open > 0.8f);
    for (int i = 0; i < 12; i++) open = lips.step(-100, 25);
    CHECK(open < 0.05f);
  }
  return 0;
}

int main() {
  if (test_it_gets_there() || test_a_slow_face_blinks() || test_it_rests() || test_it_stays_in_its_box() ||
      test_words() || test_lips())
    return 1;
  std::printf("face motion: %d checks OK\n", checks);
  return 0;
}
