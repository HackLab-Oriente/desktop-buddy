#pragma once
// PN532 host frames (UM0701-02 §6.2), kept free of ESP-IDF headers so they can
// be tested on a laptop — see host_test/test_pn532.cpp. The bytes come off a
// wire that can be loose, and part of the payload comes off a stranger's tag,
// so every length in here is checked against what was actually read.
//
// Over I2C each read starts with one status byte; the driver strips it, and
// nothing in this file knows about it.
#include <cstdint>
#include <cstring>

namespace buddy {
namespace pn532 {

constexpr int kAckLen = 6;
// PREAMBLE 00, START 00 FF, LEN, LCS, TFI ... DCS, POSTAMBLE 00
constexpr int kFrameOverhead = 8;
constexpr uint8_t kHostToChip = 0xD4;
constexpr uint8_t kChipToHost = 0xD5;

// Wrap `cmd` + `args` in a normal frame. Returns the frame's length, or 0 when
// it does not fit in `out`.
inline int build(uint8_t cmd, const uint8_t* args, int n, uint8_t* out, int max) {
  if (n < 0 || n > 253 || n + 1 + kFrameOverhead > max) return 0;
  const uint8_t len = static_cast<uint8_t>(n + 2);     // TFI + cmd + args
  int i = 0;
  out[i++] = 0x00;
  out[i++] = 0x00;
  out[i++] = 0xFF;
  out[i++] = len;
  out[i++] = static_cast<uint8_t>(0x100 - len);
  out[i++] = kHostToChip;
  out[i++] = cmd;
  uint8_t sum = static_cast<uint8_t>(kHostToChip + cmd);
  for (int k = 0; k < n; k++) {
    out[i++] = args[k];
    sum = static_cast<uint8_t>(sum + args[k]);
  }
  out[i++] = static_cast<uint8_t>(0x100 - sum);
  out[i++] = 0x00;
  return i;
}

inline bool is_ack(const uint8_t* d, int n) {
  static const uint8_t kAck[kAckLen] = {0x00, 0x00, 0xFF, 0x00, 0xFF, 0x00};
  return n >= kAckLen && memcmp(d, kAck, kAckLen) == 0;
}

// Validate the answer to `cmd`. On success points `data` at the bytes after
// the response code, inside `d`, and returns how many there are (0 is a valid
// answer). Returns -1 for anything else: bad checksum, truncated, the chip's
// error frame, or the answer to a different command.
inline int parse(const uint8_t* d, int n, uint8_t cmd, const uint8_t** data) {
  if (n < kFrameOverhead + 1) return -1;
  if (d[0] != 0x00 || d[1] != 0x00 || d[2] != 0xFF) return -1;
  const int len = d[3];
  if (static_cast<uint8_t>(d[3] + d[4]) != 0) return -1;
  if (len < 2 || 5 + len + 1 > n) return -1;           // TFI..DCS must be here
  uint8_t sum = 0;
  for (int i = 0; i <= len; i++) sum = static_cast<uint8_t>(sum + d[5 + i]);
  if (sum != 0) return -1;
  if (d[5] != kChipToHost || d[6] != static_cast<uint8_t>(cmd + 1)) return -1;
  *data = d + 7;
  return len - 2;
}

// The UID out of an InListPassiveTarget answer for one 106 kbps type A target:
//   NbTg  Tg  SENS_RES(2)  SEL_RES  NFCIDLength  NFCID...
// Writes it to `uid` and returns its length, 0 when no tag is there, or -1
// when the answer makes no sense. Only 4 and 7 bytes are let through: those
// are the two lengths the event registry promises for nfc.tag.
inline int target_uid(const uint8_t* d, int n, uint8_t* uid) {
  if (n < 1) return -1;
  if (d[0] == 0) return 0;
  if (d[0] != 1 || n < 6) return -1;
  const int len = d[5];
  if ((len != 4 && len != 7) || 6 + len > n) return -1;
  memcpy(uid, d + 6, static_cast<size_t>(len));
  return len;
}

}  // namespace pn532
}  // namespace buddy
