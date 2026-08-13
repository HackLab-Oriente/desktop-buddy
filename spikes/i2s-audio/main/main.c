// Spike: does sound come out of the MAX98357A on the pins we planned?
//
// Isolated on purpose — this is the whole app. When I2S goes into the real
// firmware, a failure is ambiguous (bus? task priority? PSRAM?); here it can
// only be the wiring, the file, or the I2S config.
//
// ---------------------------------------------------------------------------
// Now plays a real WAV file, embedded in the binary.
//
// WAV rather than MP3 on purpose. MP3 needs a decoder component and CPU to run
// it; WAV that is already PCM needs a header parse and nothing else. The only
// thing MP3 buys is size, and size is not our problem: 16 kHz mono 16-bit is
// 32 kB per second, and short sounds are all the buddy needs. If the voice
// loop ever wants MP3, that is the moment to add a decoder — and even then it
// may not need one, since the TTS APIs can return PCM directly.
//
// Plays two files and then chirps. The two files are the same audio raw and
// high-passed at 400 Hz, level-matched, because the speaker measured 20-30 dB
// down below 500 Hz — bass it cannot reproduce still moves the cone, and a
// cone at the end of its travel distorts everything else. The chirps at the
// end are the control: generated on-chip from pure maths, so if they are
// clean and the files are not, the problem is upstream of the amplifier.
//
// Fill the two files with `make_sample.py` (synthetic) or `tts.py` (a real
// voice from OpenAI). Neither is committed: generated audio does not belong
// in git, and one of the inputs was somebody's actual voice.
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

// 32-bit slots: of the four formats swept earlier these were the ones that
// sounded no worse and are what every published MAX98357A setup uses. The
// sample rate now comes from the WAV header instead of being hardcoded.
#define SLOT_BITS I2S_SLOT_BIT_WIDTH_32BIT

#define CHUNK 256
#define PEAK  7000.0f

extern const uint8_t a_raw_wav_start[] asm("_binary_a_raw_wav_start");
extern const uint8_t a_raw_wav_end[]   asm("_binary_a_raw_wav_end");
extern const uint8_t b_hp_wav_start[]  asm("_binary_b_hp_wav_start");
extern const uint8_t b_hp_wav_end[]    asm("_binary_b_hp_wav_end");

static i2s_chan_handle_t s_tx;
static int s_rate = 16000;

static void amp_enabled(bool on) { gpio_set_level(PIN_MUTE, on ? 1 : 0); }

// ===== WAV =================================================================

typedef struct {
  const int16_t *pcm;
  size_t frames;
  int rate;
  int channels;
} wav_t;

static uint32_t le32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}
static uint16_t le16(const uint8_t *p) {
  return (uint16_t)((uint32_t)p[0] | ((uint32_t)p[1] << 8));
}

// Walk the RIFF chunk list rather than assuming a 44-byte header. ffmpeg and
// most editors happily insert LIST/INFO chunks before `data`, and a fixed skip
// then plays metadata as audio — which sounds exactly like the rasp we are
// trying to diagnose. Worth the twenty lines.
static bool wav_parse(const uint8_t *p, size_t len, wav_t *out) {
  if (len < 12 || memcmp(p, "RIFF", 4) || memcmp(p + 8, "WAVE", 4)) {
    ESP_LOGE(TAG, "not a RIFF/WAVE file");
    return false;
  }
  size_t i = 12;
  bool have_fmt = false;
  int bits = 0;
  while (i + 8 <= len) {
    const uint8_t *id = p + i;
    const uint32_t sz = le32(p + i + 4);
    const size_t body = i + 8;
    if (body + sz > len) break;

    if (!memcmp(id, "fmt ", 4) && sz >= 16) {
      const uint16_t fmt = le16(p + body);
      out->channels = le16(p + body + 2);
      out->rate = (int)le32(p + body + 4);
      bits = le16(p + body + 14);
      if (fmt != 1) { ESP_LOGE(TAG, "not PCM (format %u)", fmt); return false; }
      have_fmt = true;
    } else if (!memcmp(id, "data", 4)) {
      if (!have_fmt) { ESP_LOGE(TAG, "data before fmt"); return false; }
      if (bits != 16) { ESP_LOGE(TAG, "need 16-bit, got %d", bits); return false; }
      out->pcm = (const int16_t *)(p + body);
      out->frames = sz / (size_t)(2 * out->channels);
      return true;
    }
    i = body + sz + (sz & 1);                // chunks are word-aligned
  }
  ESP_LOGE(TAG, "no data chunk");
  return false;
}

static void play_wav(const wav_t *w) {
  int16_t buf[CHUNK * 2];
  for (size_t done = 0; done < w->frames; done += CHUNK) {
    const size_t n = (w->frames - done < CHUNK) ? (w->frames - done) : CHUNK;
    for (size_t i = 0; i < n; i++) {
      // Mono is duplicated into both slots: the amp's SD pin selects a channel,
      // and a mono file in one slot could land in the one it is not listening to.
      const int16_t l = w->pcm[(done + i) * w->channels];
      const int16_t r = (w->channels > 1) ? w->pcm[(done + i) * w->channels + 1] : l;
      buf[i * 2] = l;
      buf[i * 2 + 1] = r;
    }
    size_t written = 0;
    i2s_channel_write(s_tx, buf, n * 2 * sizeof(int16_t), &written, 1000);
  }
}

// ===== synthesised reference ==============================================

static void phrase(float oct);
static void rest(int ms);

static void chirp(float f0, float f1, int ms, float gain) {
  const int total = s_rate * ms / 1000;
  int attack = s_rate * 8 / 1000, release = s_rate * 25 / 1000;
  if (attack + release > total) { attack = total / 3; release = total / 3; }
  const float ratio = f1 / f0;
  float phase = 0.0f;
  int16_t buf[CHUNK * 2];
  for (int done = 0; done < total; done += CHUNK) {
    const int n = (total - done < CHUNK) ? (total - done) : CHUNK;
    for (int i = 0; i < n; i++) {
      const int k = done + i;
      phase += 2.0f * (float)M_PI *
               (f0 * powf(ratio, (float)k / (float)total)) / s_rate;
      if (phase > 2.0f * (float)M_PI) phase -= 2.0f * (float)M_PI;
      float env = 1.0f;
      if (k < attack) env = 0.5f * (1.0f - cosf((float)M_PI * k / attack));
      else if (k > total - release)
        env = 0.5f * (1.0f - cosf((float)M_PI * (total - k) / release));
      const int16_t s = (int16_t)(sinf(phase) * PEAK * gain * env);
      buf[i * 2] = s;
      buf[i * 2 + 1] = s;
    }
    size_t written = 0;
    i2s_channel_write(s_tx, buf, (size_t)n * 2 * sizeof(int16_t), &written, 1000);
  }
}

// The same four gestures, scaled by `oct` so the identical phrase can be
// compared at two pitches without changing anything else.
static void phrase(float oct) {
  chirp(659.25f * oct, 783.99f * oct, 150, 0.9f);   // hello — a rising third
  rest(300);
  chirp(523.25f * oct, 523.25f * oct, 110, 0.8f);   // happy — little arpeggio
  chirp(659.25f * oct, 659.25f * oct, 110, 0.8f);
  chirp(783.99f * oct, 783.99f * oct, 190, 0.9f);
  rest(300);
  chirp(783.99f * oct, 880.00f * oct, 260, 0.85f);  // curious — bending up
  rest(300);
  chirp(783.99f * oct, 587.33f * oct, 320, 0.6f);   // settle — down and soft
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

// ===========================================================================

void app_main(void) {
  gpio_config_t mute = {.pin_bit_mask = 1ULL << PIN_MUTE, .mode = GPIO_MODE_OUTPUT};
  ESP_ERROR_CHECK(gpio_config(&mute));
  amp_enabled(false);

  wav_t raw = {0}, hp = {0};
  if (!wav_parse(a_raw_wav_start, (size_t)(a_raw_wav_end - a_raw_wav_start), &raw) ||
      !wav_parse(b_hp_wav_start,  (size_t)(b_hp_wav_end  - b_hp_wav_start),  &hp)) {
    ESP_LOGE(TAG, "cannot play the embedded files — stopping");
    return;
  }
  ESP_LOGI(TAG, "wav: %d Hz, %d ch, %u frames (%.2f s)", raw.rate, raw.channels,
           (unsigned)raw.frames, (double)raw.frames / raw.rate);

  // The I2S rate follows the FILE. Resampling on-device would be work, and
  // playing a 44.1 kHz file through a 16 kHz clock just plays it slow — which
  // is an easy thing to misdiagnose as a bad amplifier.
  s_rate = raw.rate;

  i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
  ESP_ERROR_CHECK(i2s_new_channel(&chan_cfg, &s_tx, NULL));
  i2s_std_config_t std_cfg = {
      .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(s_rate),
      .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,
                                                      I2S_SLOT_MODE_STEREO),
      .gpio_cfg = {
          .mclk = I2S_GPIO_UNUSED,
          .bclk = PIN_BCLK,
          .ws = PIN_WS,
          .dout = PIN_DOUT,
          .din = I2S_GPIO_UNUSED,
      },
  };
  std_cfg.slot_cfg.slot_bit_width = SLOT_BITS;
  ESP_ERROR_CHECK(i2s_channel_init_std_mode(s_tx, &std_cfg));
  ESP_ERROR_CHECK(i2s_channel_enable(s_tx));

  ESP_LOGI(TAG, "i2s: bclk=%d ws=%d dout=%d mute=%d, %d Hz, %d-bit slots -> "
                "BCLK %d.%03d MHz",
           PIN_BCLK, PIN_WS, PIN_DOUT, PIN_MUTE, s_rate, (int)SLOT_BITS,
           (s_rate * (int)SLOT_BITS * 2) / 1000000,
           ((s_rate * (int)SLOT_BITS * 2) / 1000) % 1000);
  ESP_LOGW(TAG, "A/B: the chirp is generated on-chip, the file came off a "
                "laptop. Chirp clean + file rough => the file. Both rough => "
                "the hardware.");

  rest(60);
  amp_enabled(true);

  // Measured from Daniel's recording of this very speaker: relative to the
  // 1-1.4 kHz band, output is -12.6 dB at 700-990 Hz, -20.4 dB at 500-700, and
  // -30 dB at 350-490. The driver is a narrow bandpass centred around 1-2 kHz,
  // which is what an unbaffled speaker this size does.
  //
  // That fully explains the rasp: notes down at C5-G5 have their FUNDAMENTAL
  // in the suppressed region while their harmonics land right in the passband,
  // so what reaches the ear is the harmonics without the note underneath. That
  // is the sound of a buzz.
  //
  // So play the same phrase twice, an octave apart. If the high one is clean
  // and the low one is rough, the speaker's response is the whole story and
  // the chirp vocabulary should simply live an octave higher.
  for (;;) {
    ESP_LOGI(TAG, "A · sounds/a_raw.wav — as generated");
    play_wav(&raw);
    rest(1200);

    // Same clip, high-passed at 400 Hz and level-matched. On a driver whose
    // output below 500 Hz is 20-30 dB down, that bass never becomes sound --
    // it just moves the cone, and a cone at the end of its travel distorts
    // everything else. Removing what cannot be reproduced usually makes a
    // small speaker sound CLEANER, not thinner. Level-matched on purpose:
    // quieter always sounds worse, and that would rig the comparison.
    ESP_LOGI(TAG, "B · sounds/b_hp.wav — high-passed 400 Hz, level-matched");
    play_wav(&hp);
    rest(1200);

    ESP_LOGI(TAG, "C · chirps, one octave up — what this speaker is good at");
    phrase(2.0f);

    ESP_LOGI(TAG, "---- loop ----");
    rest(1500);
  }
}
