// PN532 over I2C: detect an ISO14443A tag, read its UID and any NDEF text.
//
// The firmware stops at "here is a string" -- cartridge grammar lives in a
// Berry reflex, so a new verb costs an edit and not a reflash (#24).
#include "bus.h"
#include "ndef.h"
#include "nfc_presence.h"
#include "pn532_frame.h"
#include "senses.h"

#include <cstdint>
#include <cstdio>
#include <cstring>

#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char* TAG = "pn532";

namespace buddy {
namespace {

constexpr uint16_t kAddress = 0x24;
constexpr uint32_t kClockHz = 100 * 1000;
// The chip holds SCL low while it wakes up or is busy. The driver's default
// patience is shorter than that.
constexpr uint32_t kStretchUs = 20 * 1000;
constexpr int kBusTimeoutMs = 50;

enum Cmd : uint8_t {
  GetFirmwareVersion = 0x02, SetParameters = 0x12, SAMConfiguration = 0x14,
  RFConfiguration = 0x32, InDataExchange = 0x40, InListPassiveTarget = 0x4A,
};

constexpr int kMaxText = 128;
// Enough pages that a full kMaxText payload fits with room for the TLV and
// record headers.
constexpr int kReadBytes = 160;
// Longest answer we ask for is a 16-byte READ: 19 bytes in the frame. The
// margin is for a UID answer, which is of similar size.
constexpr int kMaxAnswer = 40;

constexpr int kPollMs = 200;
constexpr int kLostPolls = 3;        // failed polls before the reader is "gone"
constexpr int kRetryMs = 5000;       // and how often to look for it after that

i2c_master_bus_handle_t s_bus;
i2c_master_dev_handle_t s_dev;

bool present() {
  for (int i = 0; i < 3; i++) {              // the first one may only wake it
    if (i2c_master_probe(s_bus, kAddress, kBusTimeoutMs) == ESP_OK) return true;
    // If the ESP32 rebooted in the middle of a read, the chip is still holding
    // SDA low and waiting for clocks. After the probe and not before: on a new
    // bus that is what sets the clock the reset uses. And it returns before
    // its pulses are out, hence the wait.
    i2c_master_bus_reset(s_bus);
    vTaskDelay(pdMS_TO_TICKS(3));
  }
  return false;
}

bool send(const uint8_t* d, int n) {
  return i2c_master_transmit(s_dev, d, static_cast<size_t>(n), kBusTimeoutMs) == ESP_OK;
}

// Every read starts with a status byte, and bit 0 says whether the rest is
// real. Poll that byte alone, then read it again with the frame behind it.
bool wait_ready(int timeout_ms) {
  const TickType_t start = xTaskGetTickCount();
  do {
    uint8_t st = 0;
    if (i2c_master_receive(s_dev, &st, 1, kBusTimeoutMs) != ESP_OK) return false;
    if (st & 0x01) return true;
    vTaskDelay(pdMS_TO_TICKS(2));
  } while (xTaskGetTickCount() - start < pdMS_TO_TICKS(timeout_ms));
  return false;
}

bool receive(uint8_t* out, int n, int timeout_ms) {
  uint8_t raw[1 + kMaxAnswer];
  if (n > kMaxAnswer || !wait_ready(timeout_ms)) return false;
  if (i2c_master_receive(s_dev, raw, static_cast<size_t>(n) + 1, kBusTimeoutMs) != ESP_OK)
    return false;
  if (!(raw[0] & 0x01)) return false;
  memcpy(out, raw + 1, static_cast<size_t>(n));
  return true;
}

// One command and its answer. `ans` keeps the raw frame and `data` points into
// it. Returns the number of data bytes, or -1.
int command(uint8_t cmd, const uint8_t* args, int n, uint8_t (&ans)[kMaxAnswer],
            const uint8_t** data, int timeout_ms = 100) {
  uint8_t frame[24];
  const int len = pn532::build(cmd, args, n, frame, sizeof frame);
  if (len == 0 || !send(frame, len)) return -1;
  uint8_t ack[pn532::kAckLen];
  if (!receive(ack, sizeof ack, 30) || !pn532::is_ack(ack, sizeof ack)) return -1;
  if (!receive(ans, sizeof ans, timeout_ms)) return -1;
  return pn532::parse(ans, sizeof ans, cmd, data);
}

template <int N>
bool configure(uint8_t cmd, const uint8_t (&args)[N]) {
  uint8_t ans[kMaxAnswer];
  const uint8_t* data;
  return command(cmd, args, N, ans, &data) >= 0;
}

bool field(bool on) {
  const uint8_t args[] = {0x01, static_cast<uint8_t>(on ? 0x01 : 0x00)};
  return configure(RFConfiguration, args);
}

bool setup() {
  // An ACK from us aborts whatever a previous life of this ESP32 left halfway:
  // the module has no reset wire, so a reboot does not restart it. It is also
  // the first traffic after power-up, and the chip may sleep through it.
  static const uint8_t kAbort[] = {0x00, 0x00, 0xFF, 0x00, 0xFF, 0x00};
  send(kAbort, sizeof kAbort);
  vTaskDelay(pdMS_TO_TICKS(5));

  uint8_t ans[kMaxAnswer];
  const uint8_t* v = nullptr;
  int n = -1;
  for (int i = 0; i < 3 && n < 0; i++) n = command(GetFirmwareVersion, nullptr, 0, ans, &v);
  if (n < 4 || v[0] != 0x32) return false;
  const int major = v[1], minor = v[2];

  static const uint8_t kSam[] = {0x01, 0x00, 0x00};           // no secure module
  // Automatic RATS off: a bank card or a phone would answer with a block of
  // unknown length, and we want its UID and nothing else.
  static const uint8_t kParams[] = {0x00};
  // ATR, PSL, passive activation. The default for the last one is "forever",
  // which with no tag on the reader is an answer that never comes.
  static const uint8_t kRetries[] = {0x05, 0xFF, 0x01, 0x01};
  if (!configure(SAMConfiguration, kSam) || !configure(SetParameters, kParams) ||
      !configure(RFConfiguration, kRetries) || !field(false))
    return false;
  ESP_LOGI(TAG, "PN532 firmware %d.%d", major, minor);
  return true;
}

// Type 2 READ: 4 pages (16 bytes) starting at `page`.
bool read_pages(uint8_t page, uint8_t* out16) {
  const uint8_t args[] = {0x01, 0x30, page};
  uint8_t ans[kMaxAnswer];
  const uint8_t* d;
  const int n = command(InDataExchange, args, sizeof args, ans, &d);
  if (n < 17 || (d[0] & 0x3F) != 0) return false;             // d[0] is a status
  memcpy(out16, d + 1, 16);
  return true;
}

// Read user memory (from page 4) and decode it. Bounded on purpose: enough for
// a label or a URL, nowhere near NTAG215's 504 bytes.
int read_ndef(char* out, int out_max) {
  uint8_t buf[kReadBytes];
  int have = 0;
  for (uint8_t page = 4; have + 16 <= static_cast<int>(sizeof buf); page += 4) {
    if (!read_pages(page, buf + have)) break;
    // Only the new pages: 0xFE is a terminator in TLV position and an ordinary
    // data byte anywhere else.
    const bool done = memchr(buf + have, 0xFE, 16) != nullptr;
    have += 16;
    if (done) break;
  }
  if (have == 0) return 0;
  return ndef::first_record(buf, have, out, out_max);
}

// The log's other end is a terminal that honours escape sequences.
void strip_controls(char* s) {
  for (; *s; s++)
    if (static_cast<unsigned char>(*s) < 0x20 || static_cast<unsigned char>(*s) == 0x7F)
      *s = ' ';
}

void pn532_task(void*) {
  NfcPresence presence;
  int failures = 0;

  auto gone = [] {
    bus().publish("nfc.gone", "");
    ESP_LOGI(TAG, "gone");
  };

  for (;;) {
    // The field is on only while we look. A tag we already read stays silent
    // until it loses power, so with the field always on a card left on the
    // reader would read as absent and nfc.gone would fire with it still there.
    static const uint8_t kOneTypeA[] = {0x01, 0x00};
    uint8_t ans[kMaxAnswer], uid[7];
    const uint8_t* d;
    int n = -1;
    if (field(true)) {
      vTaskDelay(pdMS_TO_TICKS(10));         // a tag needs 5 ms to power up
      n = command(InListPassiveTarget, kOneTypeA, sizeof kOneTypeA, ans, &d);
    }

    if (n < 0) {
      // No answer from the reader, which is not the same as no tag.
      if (++failures >= kLostPolls) {
        ESP_LOGE(TAG, "reader stopped answering — check wiring");
        // The card may still be there, but nobody can tell a pack when it
        // leaves. Without this it would keep its "card on" state for good.
        if (presence.lost()) gone();
        // Probe first: it is quiet about a NACK, and a transfer is not.
        do vTaskDelay(pdMS_TO_TICKS(kRetryMs)); while (!present() || !setup());
        failures = 0;
      }
      vTaskDelay(pdMS_TO_TICKS(kPollMs));
      continue;
    }
    failures = 0;

    const int uid_len = pn532::target_uid(d, n, uid);
    char hex[16] = {0};
    for (int i = 0; i < uid_len; i++) snprintf(hex + i * 2, 3, "%02x", uid[i]);

    const NfcPresence::Step step = presence.update(uid_len > 0 ? hex : nullptr);
    if (step.gone) gone();
    if (step.arrived) {
      bus().publish("nfc.tag", hex);
      ESP_LOGI(TAG, "tag %s", hex);

      char text[kMaxText];
      if (read_ndef(text, sizeof text) > 0) {
        bus().publish("nfc.text", text);
        strip_controls(text);
        ESP_LOGI(TAG, "text \"%s\"", text);
      }
    }
    field(false);
    vTaskDelay(pdMS_TO_TICKS(kPollMs));
  }
}

}  // namespace

// Never ESP_ERROR_CHECK: a loose wire aborted the main task and the buddy came
// up black until someone found the cable.
bool nfc_start(i2c_master_bus_t* i2c) {
  s_bus = i2c;
  if (!present()) {
    ESP_LOGE(TAG, "nothing at I2C 0x%02x — no NFC. Check the wires, and the "
             "module's switches: 1 ON, 2 OFF", kAddress);
    return false;
  }

  i2c_device_config_t cfg = {};
  cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
  cfg.device_address = kAddress;
  cfg.scl_speed_hz = kClockHz;
  cfg.scl_wait_us = kStretchUs;
  const esp_err_t err = i2c_master_bus_add_device(i2c, &cfg, &s_dev);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "I2C device: %s — no NFC", esp_err_to_name(err));
    return false;
  }

  const bool ready = setup();
  if (!ready) ESP_LOGE(TAG, "something answers at 0x%02x but not as a PN532 — no NFC", kAddress);
  if (!ready || xTaskCreatePinnedToCore(pn532_task, "pn532", 4096, nullptr, 4,
                                        nullptr, 1) != pdPASS) {
    i2c_master_bus_rm_device(s_dev);
    s_dev = nullptr;
    return false;
  }
  return true;
}

}  // namespace buddy
