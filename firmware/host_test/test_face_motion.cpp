// How the face moves, a frame at a time: it has to get to where it goes, whatever comes
// in the middle, never leave its box (round_face.cpp clears no more than that) and rest
// when there is nothing to show, because the panel takes its time from the LED ring.
#include "face_font.h"
#include "face_motion.h"
#include "face_speech.h"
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
  return 0;
}

// A mild gesture under a question that comes with it, and then it thinks.
static int test_it_acts_and_then_thinks() {
  FaceMotion m(dice);
  m.face(face("{}"));
  m.face(face(R"({"gesture":"hop"})", "happy"));
  FaceMotion::Now in;
  in.thinks = true;
  float top = 0;
  FaceMotion::Frame f;
  for (int ms = 0; ms < 1500; ms += 25) top = std::min(top, (f = m.step(25, in)).look.at_y);
  CHECK(top < -17 && f.gaze_y < -15);
  return 0;
}

// Words without a voice do not move the mouth that the face has, nor ask for every frame.
static int test_words_without_a_voice() {
  FaceMotion m(dice);
  m.face(face(R"({"mouth":"teeth","blink_ms":60000})"));
  FaceMotion::Now in;
  in.talks = true;
  int fast = 0;
  for (int ms = 0; ms < 10000; ms += 100) {
    const auto f = m.step(100, in);
    CHECK(f.look.voice < 0);
    fast += f.fast;
  }
  CHECK(fast < 50);
  return 0;
}

// From one legal face to another and left alone: the springs go past the end. A tall eye
// that shut was drawn out of its box, and stayed on the panel.
static int test_springs_stay_in_the_box() {
  std::unique_ptr<uint16_t[]> fb(new uint16_t[W * H]);
  const auto number = [](int from, int to) { return std::to_string(from + static_cast<int>(dice() % (to - from + 1))); };
  for (int i = 0; i < 150; i++) {
    FaceMotion m(dice);
    std::string from = R"({"eye":{"height":120}})", to = R"({"eye":{"height":120,"openness":1}})";
    if (i) for (std::string* one : {&from, &to})
      *one = "{\"eye\":{\"count\":1,\"shape\":\"" + std::string(packparse::kShapes[i % 5]) + "\",\"width\":" + number(1, 120) +
             ",\"height\":" + number(1, 120) + ",\"openness\":" + number(1, 100) + ",\"corner\":" + number(0, 50) +
             ",\"tilt\":" + number(-45, 45) + ",\"lift\":" + number(0, 100) + ",\"y\":" + number(-60, 60) + "}}";
    m.face(face(from));
    m.step(25, {});
    m.face(face(to, "other"));
    for (int ms = 0; ms < 700; ms += 25) {
      const auto f = m.step(25, {});
      std::memset(fb.get(), 0, W * H * 2);
      paint_still(fb.get(), f.look, f.open, f.gaze_x, f.gaze_y);
      const Box b = face_box(f.look, f.gaze_x, f.gaze_y);
      int out = 0;
      for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) out += fb[y * W + x] && (x < b.x0 || x >= b.x1 || y < b.y0 || y >= b.y1);
      CHECK(out == 0);
    }
  }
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

static int test_speech() {
  const std::string text = "No me alcanza el crédito para escucharte.";
  int64_t now = 1000;
  const auto run = [&](Speech& s, int ms, uint32_t turn, float dbfs) {
    bool on = true;
    for (int i = 0; i < ms; i += 25) on = s.step(now += 25, 1, 25, turn, dbfs);
    return on;
  };
  {   // The voice is asked for and it never comes: all of it can be read after that.
    Speech s;
    s.begin(text, 110, now, 1);
    const std::string first = s.words.line();
    CHECK(s.words.pages() > 2 && run(s, 15000, 1, Speech::kNone) && s.words.line() == first && !s.sounds);
    const int reading = s.words.reading_ms();
    CHECK(run(s, reading - 100, 2, Speech::kNone) && s.words.line() != first);
    CHECK(!run(s, 300, 2, Speech::kNone));
  }
  {   // It comes late, and the words go with it to the end.
    Speech s;
    s.begin(text, 110, now, 0);
    run(s, 1500, 0, Speech::kNone);
    const std::string read = s.words.line();
    run(s, 2000, 1, Speech::kNone);
    CHECK(s.words.line() == read);
    run(s, 25, 1, -20);
    CHECK(s.words.line().rfind("No", 0) == 0 && s.sounds);
    CHECK(run(s, 60000, 1, -20) && s.open > 0.8f);   // as long as it sounds
    CHECK(run(s, 300, 2, Speech::kNone) && !s.sounds && !run(s, 400, 2, Speech::kNone));
  }
  {   // Words that come while another sentence sounds: that voice is not theirs.
    Speech s;
    s.begin(text, 110, now, 1);
    run(s, 1000, 1, -20);
    s.begin("Uno dos tres cuatro cinco seis siete ocho", 110, now, 1);
    const std::string first = s.words.line();
    CHECK(run(s, 600, 1, -20) && s.words.line() == first && s.sounds);
    CHECK(run(s, 100, 2, Speech::kNone) && run(s, 500, 3, Speech::kNone));
    run(s, 25, 3, -20);
    CHECK(s.words.line() == first && run(s, 5000, 3, -20) && s.words.line() != first);
  }
  {   // Only the voice: the words stay hidden while there is one, also between two sentences.
    Speech s;
    s.begin(text, 110, now, 1, true);
    CHECK(run(s, 3000, 1, -20) && s.hidden);   // another one is still talking
    CHECK(run(s, 100, 2, Speech::kNone) && s.hidden && run(s, 2000, 3, Speech::kNone) && s.hidden);
    CHECK(run(s, 5000, 3, -20) && s.hidden && s.sounds);
    CHECK(!run(s, 700, 4, Speech::kNone) && s.hidden);
  }
  {   // And it fails, before it is asked for or after: they can be read from the first one.
    Speech s;
    s.begin(text, 110, now, 0, true);
    const std::string first = s.words.line();
    CHECK(run(s, 300, 0, Speech::kNone) && s.hidden && run(s, 200, 0, Speech::kNone) && !s.hidden);
    CHECK(s.words.line() == first);
    CHECK(run(s, s.words.reading_ms() - 300, 0, Speech::kNone) && !run(s, 400, 0, Speech::kNone));
    s.begin(text, 110, now, 2, true);
    run(s, 9000, 3, Speech::kNone);
    CHECK(s.hidden && run(s, 500, 4, Speech::kNone) && !s.hidden && s.words.line() == first);
    s.begin(text, 110, now, 4);
    CHECK(!s.hidden);
  }
  return 0;
}

// A voice with no words on the screen: the mouth, and the face as big as ever.
static int test_only_voice() {
  FaceMotion motion(dice);
  motion.face(face("{}"));
  FaceMotion::Now in;
  in.sounds = true;
  in.voice = 0.5f;
  for (int i = 0; i < 100; i++) {
    const FaceMotion::Frame f = motion.step(25, in);
    CHECK(f.look.size == 1 && f.look.voice == 0.5f && !motion.up());
  }
  return 0;
}

int main() {
  if (test_it_gets_there() || test_a_slow_face_blinks() || test_it_rests() || test_it_stays_in_its_box() ||
      test_words() || test_lips() || test_it_acts_and_then_thinks() ||
      test_words_without_a_voice() || test_springs_stay_in_the_box() || test_speech() || test_only_voice())
    return 1;
  std::printf("face motion: %d checks OK\n", checks);
  return 0;
}
