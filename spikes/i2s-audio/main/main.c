// Spike: does sound come out of the MAX98357A on the pins we planned?
//
// Isolated on purpose — this is the whole app. When I2S goes into the real
// firmware, a failure is ambiguous (bus? task priority? PSRAM?); here it can
// only be the wiring or the I2S config.
//
// ---------------------------------------------------------------------------
// CURRENT JOB: find out why it buzzes.
//
// The pins are confirmed correct, so the next suspect is the I2S *format*, and
// the specific number that matters is BCLK. It is not something you choose
// directly — it falls out of the slot width:
//
//     BCLK = sample_rate x slot_bits x 2 slots
//
// The first version of this spike ran 16 kHz with 16-bit slots, which is only
// 512 kHz of bit clock. The MAX98357A recovers its internal clock from that
// signal, and every working configuration people publish for this part runs
// 32-bit slots at 44.1 or 48 kHz — around 3 MHz. A part whose clock recovery
// is starved produces exactly what you are describing: the note is there, but
// it rasps.
//
// So rather than guess, this plays the same phrase under four configurations
// in turn and announces each one. Whichever sounds clean IS the answer, and it
// goes straight into hardware/buddy-s3-audio.md and the firmware.
//
// Each config also ends with one quiet note, which separates the two families
// of cause: if the rasp is there loud but gone quiet, it is clipping or the
// speaker running out of excursion, not the data format.
// ---------------------------------------------------------------------------
#include <math.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "i2s-out";

// Proposed in hardware/buddy-s3-audio.md. Change here first, then there.
#define PIN_BCLK 15
#define PIN_WS   16
#define PIN_DOUT 18
#define PIN_MUTE 2      // MAX98357A SD: low = output stage off, high = on

#define CHUNK 256
#define PEAK  7000.0f   // of 32767 — raise once it sounds right

static i2s_chan_handle_t s_tx;
static int s_rate = 16000;

static void amp_enabled(bool on) { gpio_set_level(PIN_MUTE, on ? 1 : 0); }

// One chirp: an exponential glide from f0 to f1, with a raised-cosine fade at
// each end so it neither clicks on nor clicks off. f0 == f1 gives a steady
// note. `gain` is a fraction of PEAK.
static void chirp(float f0, float f1, int ms, float gain) {
  const int total = s_rate * ms / 1000;
  int attack = s_rate * 8 / 1000;
  int release = s_rate * 25 / 1000;
  if (attack + release > total) { attack = total / 3; release = total / 3; }
  const float ratio = f1 / f0;
  float phase = 0.0f;
  int16_t buf[CHUNK * 2];

  for (int done = 0; done < total; done += CHUNK) {
    const int n = (total - done < CHUNK) ? (total - done) : CHUNK;
    for (int i = 0; i < n; i++) {
      const int k = done + i;
      const float t = (float)k / (float)total;
      phase += 2.0f * (float)M_PI * (f0 * powf(ratio, t)) / s_rate;
      if (phase > 2.0f * (float)M_PI) phase -= 2.0f * (float)M_PI;
      float env = 1.0f;
      if (k < attack) env = 0.5f * (1.0f - cosf((float)M_PI * k / attack));
      else if (k > total - release)
        env = 0.5f * (1.0f - cosf((float)M_PI * (total - k) / release));
      const int16_t s = (int16_t)(sinf(phase) * PEAK * gain * env);
      buf[i * 2] = s;
      buf[i * 2 + 1] = s;                    // both slots: the SD-pin channel
    }                                        // select cannot pick a silent one
    size_t written = 0;
    i2s_channel_write(s_tx, buf, (size_t)n * 2 * sizeof(int16_t), &written, 1000);
  }
}

static void rest(int ms) {
  int16_t buf[CHUNK * 2];
  memset(buf, 0, sizeof buf);
  const int total = s_rate * ms / 1000;
  for (int done = 0; done < total; done += CHUNK) {
    size_t written = 0;
    i2s_channel_write(s_tx, buf, sizeof buf, &written, 1000);
  }
}

#define C5 523.25f
#define D5 587.33f
#define E5 659.25f
#define G5 783.99f
#define A5 880.00f

static void phrase(void) {
  chirp(E5, G5, 150, 0.9f);                  // hello — a rising third
  rest(300);
  chirp(C5, C5, 110, 0.8f);                  // happy — little arpeggio
  chirp(E5, E5, 110, 0.8f);
  chirp(G5, G5, 190, 0.9f);
  rest(300);
  chirp(G5, A5, 260, 0.85f);                 // curious — bending up
  rest(300);
  chirp(G5, D5, 320, 0.6f);                  // settle — down and soft
}

struct audio_cfg {
  int rate;
  i2s_slot_bit_width_t slot;
  const char *note;
};

// Worst to best guess, so the difference is obvious as it walks up.
static const struct audio_cfg kConfigs[] = {
    {16000, I2S_SLOT_BIT_WIDTH_16BIT, "what we had — suspect"},
    {16000, I2S_SLOT_BIT_WIDTH_32BIT, "same rate, wider slots"},
    {44100, I2S_SLOT_BIT_WIDTH_32BIT, "cd rate"},
    {48000, I2S_SLOT_BIT_WIDTH_32BIT, "the usual known-good"},
};

static void start_i2s(const struct audio_cfg *c) {
  s_rate = c->rate;
  i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
  ESP_ERROR_CHECK(i2s_new_channel(&chan_cfg, &s_tx, NULL));

  i2s_std_config_t std_cfg = {
      .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(c->rate),
      .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,
                                                      I2S_SLOT_MODE_STEREO),
      .gpio_cfg = {
          .mclk = I2S_GPIO_UNUSED,           // the MAX98357A makes its own
          .bclk = PIN_BCLK,
          .ws = PIN_WS,
          .dout = PIN_DOUT,
          .din = I2S_GPIO_UNUSED,
      },
  };
  std_cfg.slot_cfg.slot_bit_width = c->slot;  // the variable under test
  ESP_ERROR_CHECK(i2s_channel_init_std_mode(s_tx, &std_cfg));
  ESP_ERROR_CHECK(i2s_channel_enable(s_tx));
}

static void stop_i2s(void) {
  ESP_ERROR_CHECK(i2s_channel_disable(s_tx));
  ESP_ERROR_CHECK(i2s_del_channel(s_tx));
  s_tx = NULL;
}

void app_main(void) {
  gpio_config_t mute = {.pin_bit_mask = 1ULL << PIN_MUTE, .mode = GPIO_MODE_OUTPUT};
  ESP_ERROR_CHECK(gpio_config(&mute));
  amp_enabled(false);

  ESP_LOGI(TAG, "pins: bclk=%d ws=%d dout=%d mute=%d", PIN_BCLK, PIN_WS, PIN_DOUT, PIN_MUTE);
  ESP_LOGW(TAG, "listening test: which of the four sounds CLEAN? that config wins.");

  const int n = sizeof(kConfigs) / sizeof(kConfigs[0]);
  for (;;) {
    for (int i = 0; i < n; i++) {
      const struct audio_cfg *c = &kConfigs[i];
      const int bclk = c->rate * (int)c->slot * 2;
      ESP_LOGI(TAG, "=== %d/%d  %d Hz, %d-bit slots -> BCLK %d.%03d MHz  (%s)",
               i + 1, n, c->rate, (int)c->slot, bclk / 1000000,
               (bclk / 1000) % 1000, c->note);

      start_i2s(c);
      rest(60);                              // clock running before the amp
      amp_enabled(true);
      phrase();
      rest(400);
      ESP_LOGI(TAG, "      ...and the same thing quiet");
      chirp(G5, G5, 300, 0.15f);             // rasp here too? then it is not
      rest(200);                             // clipping — it is the format
      amp_enabled(false);
      stop_i2s();

      vTaskDelay(pdMS_TO_TICKS(900));        // gap so the boundary is obvious
    }
    ESP_LOGI(TAG, "---- all four done, looping ----");
    vTaskDelay(pdMS_TO_TICKS(1500));
  }
}
