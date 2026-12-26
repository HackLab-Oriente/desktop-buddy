// The face on the panel, drawn for real. A pack chooses every number in it, so
// what matters is that no choice writes outside the frame (ASan) or overflows an
// int (UBSan), that the face is always there, and that nothing takes for ever.
#include "face_paint.h"
#include "pack_parse.h"

#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

using namespace buddy;
using namespace buddy::facepaint;

static int checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { \
  std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)

struct Frame {
  // On the heap and of the exact size, so that ASan sees one pixel too many.
  std::unique_ptr<uint16_t[]> px{new uint16_t[W * H]()};
  Frame() = default;
  Frame(const Emotion& e, int open = 100, int gx = 0, int gy = 0, float turn = 0.f) {
    paint_still(px.get(), e, open, gx, gy);
    paint_live(px.get(), e, open, gx, gy, turn);
  }
  uint16_t at(int x, int y) const { return from_store(px[y * W + x]); }
  int lit(int x0 = 0, int y0 = 0, int x1 = W, int y1 = H) const {
    int n = 0;
    for (int y = y0; y < y1; y++)
      for (int x = x0; x < x1; x++) n += at(x, y) != 0;
    return n;
  }
  bool operator==(const Frame& o) const { return !std::memcmp(px.get(), o.px.get(), W * H * 2); }
};

static Emotion parsed(const std::string& json) {
  std::vector<Emotion> v;
  packparse::parse_expressions(("{\"neutral\":" + json + "}").c_str(), v);
  return v.empty() ? Emotion() : v[0];
}

static int test_every_word() {
  for (const char* shape : packparse::kShapes)
    for (const char* mouth : packparse::kMouths)
      for (const char* pupil : packparse::kPupils) {
        const Emotion e = parsed(std::string("{\"eye\":{\"shape\":\"") + shape + "\"},\"mouth\":\"" +
                                 mouth + "\",\"pupil\":\"" + pupil + "\"}");
        for (const int open : {100, 45, 12}) {
          const Frame f(e, open, 8, -5);
          CHECK(f.lit(30, 60, 210, 180) > 100);
          CHECK((f.lit(90, 165, 150, 200) > 20) == (e.mouth != Mouth::None));
        }
      }
  return 0;
}

// Both ends of each range, alone and all together.
static int test_extremes() {
  const char* fields[][3] = {
      {"width", "1", "120"}, {"height", "1", "120"}, {"openness", "1", "100"}, {"lift", "0", "60"},
      {"brow", "-1", "1"}, {"corner", "0", "50"}, {"count", "1", "2"}, {"gap", "0", "90"},
      {"y", "-60", "60"}, {"tilt", "-45", "45"}, {"second", "20", "200"}};
  for (const char* shape : packparse::kShapes) {
    std::string low = "{\"shape\":\"" + std::string(shape) + "\"", high = low;
    for (const auto& f : fields) {
      for (int end : {1, 2}) {
        const std::string one = std::string("\"") + f[0] + "\":" + f[end];
        (end == 1 ? low : high) += "," + one;
        const Emotion e = parsed("{\"eye\":{\"shape\":\"" + std::string(shape) + "\"," + one +
                                 "},\"pupil\":\"shine\",\"cheeks\":true,\"mouth\":\"teeth\"}");
        for (const int gaze : {-30, 0, 30}) CHECK(Frame(e, 100, gaze, gaze).lit() > 0);
      }
    }
    for (const std::string& eye : {low + "}", high + "}"})
      for (const char* size : {"10", "90"})
        for (const int open : {100, 45, 12})
          CHECK(Frame(parsed("{\"eye\":" + eye + ",\"pupil\":\"slit\",\"pupil_size\":" + size +
                             ",\"fill\":\"rainbow\",\"flow\":true}"), open, 30, -30, 0.99f).lit() > 0);
  }
  return 0;
}

static int test_what_it_looks_like() {
  const Frame plain(parsed("{}"));
  CHECK(plain.at(78, 120) && plain.at(162, 120) && !plain.at(120, 120));
  const Frame cyclops(parsed(R"({"eye":{"count":1}})"));
  CHECK(cyclops.at(120, 120) && !cyclops.at(60, 120) && !cyclops.at(180, 120));

  // The pupil goes where the eyes look, and stays in them.
  const Emotion pupil = parsed(R"({"pupil":"round"})");
  const Frame left(pupil, 100, -10), right(pupil, 100, 10);
  CHECK((left.at(68, 120) >> 5 & 0x3F) < 6 && (right.at(88, 120) >> 5 & 0x3F) < 6);
  CHECK(left.lit() == Frame(parsed("{}"), 100, -10).lit());

  // A rainbow that moves is another picture later, and one that does not is not.
  const Emotion moving = parsed(R"({"fill":"rainbow","flow":true})"), still = parsed(R"({"fill":"rainbow"})");
  CHECK(moves(moving) && !moves(still) && !moves(parsed(R"({"flow":true})")));
  CHECK(!(Frame(moving, 100, 0, 0, 0.f) == Frame(moving, 100, 0, 0, 0.3f)));
  CHECK(Frame(still, 100, 0, 0, 0.f) == Frame(still, 100, 0, 0, 0.3f));
  CHECK(Frame(moving).at(78, 120) && !Frame(moving).at(120, 120));

  // Nothing of all this touches a pack from before.
  CHECK(Frame(parsed(R"({"color2":"#ff0000","corner":3,"fill":"??","pupil":7})")) == plain);
  return 0;
}

int main() {
  if (test_every_word() || test_extremes() || test_what_it_looks_like()) return 1;
  std::printf("face: %d checks OK\n", checks);
  return 0;
}
