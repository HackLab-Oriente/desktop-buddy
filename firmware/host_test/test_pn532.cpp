// Host test for the PN532 frame code. Runs on a laptop, no board required:
//   c++ -std=c++17 -Wall -I../components/senses test_pn532.cpp -o test_pn532
#include "pn532_frame.h"

#include <cstdio>
#include <vector>

using namespace buddy::pn532;
using Bytes = std::vector<uint8_t>;

static int failures = 0;

static void check(const char* what, bool ok) {
  printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
  if (!ok) failures++;
}

// A frame as the chip sends it, checksums right.
static Bytes answer(uint8_t code, const Bytes& data) {
  Bytes f{0x00, 0x00, 0xFF};
  const uint8_t len = static_cast<uint8_t>(data.size() + 2);
  f.push_back(len);
  f.push_back(static_cast<uint8_t>(-len));
  uint8_t sum = static_cast<uint8_t>(0xD5 + code);
  f.push_back(0xD5);
  f.push_back(code);
  for (uint8_t b : data) { f.push_back(b); sum = static_cast<uint8_t>(sum + b); }
  f.push_back(static_cast<uint8_t>(-sum));
  f.push_back(0x00);
  return f;
}

// The vector's heap block is exactly the frame's size, so ASan sees a read one
// byte past the end.
static int parsed(Bytes f, uint8_t cmd, Bytes* out = nullptr) {
  f.shrink_to_fit();
  const uint8_t* d = nullptr;
  const int n = parse(f.data(), static_cast<int>(f.size()), cmd, &d);
  if (n >= 0 && out) out->assign(d, d + n);
  return n;
}

static int uid_of(Bytes d, Bytes* out = nullptr) {
  d.shrink_to_fit();
  uint8_t uid[7];
  const int n = target_uid(d.data(), static_cast<int>(d.size()), uid);
  if (n > 0 && out) out->assign(uid, uid + n);
  return n;
}

int main() {
  printf("pn532: building\n");
  {
    uint8_t out[32];
    // GetFirmwareVersion, byte for byte as in the user manual.
    const Bytes want{0x00, 0x00, 0xFF, 0x02, 0xFE, 0xD4, 0x02, 0x2A, 0x00};
    const int n = build(0x02, nullptr, 0, out, sizeof out);
    check("GetFirmwareVersion", Bytes(out, out + n) == want);
    const uint8_t args[] = {0x01, 0x00};
    const Bytes list{0x00, 0x00, 0xFF, 0x04, 0xFC, 0xD4, 0x4A, 0x01, 0x00, 0xE1, 0x00};
    const int m = build(0x4A, args, 2, out, sizeof out);
    check("InListPassiveTarget", Bytes(out, out + m) == list);
    check("exact fit", build(0x4A, args, 2, out, 11) == 11);
    check("one byte short is refused", build(0x4A, args, 2, out, 10) == 0);
    check("a negative length is refused", build(0x4A, args, -1, out, sizeof out) == 0);
  }

  printf("pn532: ack\n");
  {
    const uint8_t ack[] = {0x00, 0x00, 0xFF, 0x00, 0xFF, 0x00};
    const uint8_t nack[] = {0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00};
    check("ack", is_ack(ack, 6));
    check("nack is not an ack", !is_ack(nack, 6));
    check("short ack", !is_ack(ack, 5));
  }

  printf("pn532: parsing\n");
  {
    Bytes got;
    const Bytes fw = answer(0x03, {0x32, 0x01, 0x06, 0x07});
    check("firmware version", parsed(fw, 0x02, &got) == 4 && got == Bytes({0x32, 0x01, 0x06, 0x07}));
    Bytes padded = fw;
    padded.resize(40, 0x00);                 // the driver always reads 40
    check("trailing filler", parsed(padded, 0x02) == 4);
    check("an answer with no data", parsed(answer(0x15, {}), 0x14) == 0);
    check("another command's answer", parsed(fw, 0x14) == -1);

    Bytes bad = fw;
    bad[8] ^= 0x01;
    check("bad data checksum", parsed(bad, 0x02) == -1);
    bad = fw;
    bad[3] = 0xFF;
    bad[4] = 0x01;                           // consistent, and a lie
    check("length past the buffer", parsed(bad, 0x02) == -1);
    bad = fw;
    bad[4] ^= 0x01;
    check("bad length checksum", parsed(bad, 0x02) == -1);
    check("the chip's error frame",
          parsed({0x00, 0x00, 0xFF, 0x01, 0xFF, 0x7F, 0x81, 0x00, 0x00}, 0x02) == -1);
    check("a line stuck high", parsed(Bytes(40, 0xFF), 0x02) == -1);
    check("a line stuck low", parsed(Bytes(40, 0x00), 0x02) == -1);
    bool all = true;
    for (size_t n = 0; n + 1 < fw.size(); n++)   // the postamble may be missing
      all &= parsed(Bytes(fw.begin(), fw.begin() + n), 0x02) == -1;
    check("every truncation", all);
  }

  printf("pn532: uid\n");
  {
    Bytes got;
    check("no tag", uid_of({0x00}) == 0);
    check("4 bytes", uid_of({1, 1, 0x00, 0x04, 0x08, 4, 0x04, 0xA1, 0xB2, 0xC9}, &got) == 4 &&
                     got == Bytes({0x04, 0xA1, 0xB2, 0xC9}));
    check("7 bytes", uid_of({1, 1, 0x00, 0x44, 0x00, 7, 4, 1, 2, 3, 4, 5, 6}, &got) == 7 &&
                     got == Bytes({4, 1, 2, 3, 4, 5, 6}));
    check("empty answer", uid_of({}) == -1);
    check("header cut short", uid_of({1, 1, 0x00}) == -1);
    check("uid cut short", uid_of({1, 1, 0x00, 0x44, 0x00, 7, 4, 1, 2}) == -1);
    check("a length that would overflow the uid",
          uid_of({1, 1, 0, 0, 0, 10, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10}) == -1);
    check("length 0", uid_of({1, 1, 0, 0, 0, 0}) == -1);
    check("two tags we never asked for", uid_of({2, 1, 0, 0, 0, 4, 1, 2, 3, 4}) == -1);
  }

  if (failures) { printf("\npn532: %d FAILED\n", failures); return 1; }
  printf("\npn532: all tests passed\n");
  return 0;
}
