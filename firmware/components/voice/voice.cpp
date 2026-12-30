// Push-to-talk, the wake word, or going on after an answer, on an INMP441 microphone and a MAX98357A
// amplifier. The audio numbers come from spike/i2s-mic, where they were
// measured and chosen by ear.
//
// Three tasks. voice_task owns the button and the I2S port; speech_task owns the
// connections, where everything blocks. What crosses between them: the
// recording, which one writes while the other uploads it, and s_stream, the
// other way round. ready_task connects for the answer while the owner still talks.
#include "voice.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <mutex>
#include <optional>
#include <string>
#include <utility>

#include "bus.h"
#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "chirp.h"
#include "loudness.h"
#include "recent.h"
#include "speech_net.h"
#include "speech_wire.h"
#include "talk_gate.h"
#include "voice_choice.h"
#include "wake.h"

namespace buddy {
namespace {

constexpr char TAG[] = "voice";

constexpr size_t kChunk = 512;                 // 32 ms
constexpr size_t kMaxFrames = kMicRate * 30;   // 960 KB of PSRAM
constexpr int kTapMs = 100;                    // let go sooner and it is not a turn

// The last second, while nobody talks to it: after the wake word somebody can go on in
// one breath, and TalkGate takes a third of a second or more to be sure of it.
using LastSound = Recent<kChunk, 32>;
constexpr size_t kStartFrames = LastSound::kSize;
// People start talking as they press. What the driver had queued from before was
// already read, and is in there.
constexpr size_t kBeforePress = 4;

// Without the button, after the wake word or an answer: how long somebody has to
// start, and how long a turn can be. A television would never stop.
constexpr int kWaitMs = 5000;
// How many answers in a row it goes on after. Then it takes the button or the word.
constexpr int kMaxFollowUps = 10;
// What a turn takes from before that, if it takes that long to begin.
constexpr size_t kBeforeCalled = 4;
constexpr size_t kMaxCalledFrames = kMicRate * 15;
// The INMP441 takes a quarter of a second to give sound after its clock starts.
constexpr int kMicStartMs = 300;
// From a clock that stopped for a moment, as it does when the speaker takes the port, it
// takes 2^14 ticks of it by its datasheet: 16 ms. This is that and what a click lasts.
constexpr int kMicWakeMs = 64;

// A button bounces, and so does a wire held against GND by hand.
constexpr int kPressMs = 30;
constexpr size_t kReleaseChunks = 3;
constexpr size_t kPressChunks = 2;

// The driver queues six buffers of 240 frames: 90 ms at 16 kHz, and 60 at the higher
// rate. Muting before they are out cuts the last word.
constexpr int drain_ms(int rate) { return 6 * 240 * 1000 / rate + 10; }

// Between the last word and the sound that says that it still listens.
constexpr int kBreathMs = 60;

// A usual answer whole. While it does not fit nobody reads the socket, and what
// arrives waits in WiFi buffers.
constexpr size_t kStreamBytes = 512 * 1024;   // 11 s at the higher rate
// What has to be there before it starts to sound. If the network falls behind,
// three times as much each time: one long pause is better than eight short ones,
// which is what 400 every time gave on a bad day.
constexpr int kPrebufferMs = 400;
constexpr int kMaxPrebufferMs = 3600;
// Nothing for this long is falling behind. Sooner is not heard: the driver still
// has 60 ms at the higher rate.
constexpr int kDryMs = 40;
// How often the connection for the answer is looked after, see speak_keep().
constexpr int kKeepMs = 10000;

VoiceConfig s_cfg;
i2s_chan_handle_t s_rx = nullptr;
i2s_chan_handle_t s_tx = nullptr;
std::atomic<const char*> s_problem{nullptr};
std::atomic<bool> s_no_speaker{false};   // the last time it was needed
std::atomic<bool> s_started{false};
TaskHandle_t s_speech = nullptr;
TaskHandle_t s_ready = nullptr;

// The recording. s_turn moves on when a new one takes its place.
int16_t* s_clip = nullptr;
int16_t* s_start = nullptr;   // what may still be a tap
std::atomic<uint32_t> s_turn{0};
std::atomic<size_t> s_frames{0};
std::atomic<bool> s_recorded{true};
std::atomic<bool> s_follow_up{false};   // it goes on after an answer, without the button
std::atomic<bool> s_only_noise{false};  // one of those had no words, and nobody was told
std::atomic<bool> s_new_cue{false};     // chosen just now, and to be heard once
const Cue* s_cue = nullptr;             // the one there was, for the bus only

// What it hears while nobody talks to it. For voice_task only.
bool s_wake = false;   // it knows the wake word
int16_t* s_room = nullptr;   // where s_last is
LastSound s_last;
TalkGate s_gate;
int64_t s_mic_us = 0;   // when the microphone opened
int s_mic_ms = kMicStartMs;   // and what it takes from there
int s_follow_ups = 0;   // since the button or the word

// What speech_task has to do. The last sentence wins: nobody wants to hear an
// old one after a new one.
std::mutex s_mu;
VoiceChoice s_choice;   // with s_mu
bool s_hear = false;
bool s_waiting = false;  // without the button, and they may be about to talk
bool s_busy = false;     // speech_task has one of the others in its hands
std::string s_say;
std::string s_notice;   // see voice_notice(): a turn delays it, and they add up

// The sentence that is sounding. speech_task leaves kSilent, and only then
// touches the stream from the start; voice_task goes back to it, at the end or
// because the owner cut in.
enum class Playback { kSilent, kFilling, kFilled };
std::atomic<Playback> s_playback{Playback::kSilent};
std::atomic<int> s_rate{0};
std::atomic<bool> s_sounded{false};   // some of it was heard
std::atomic<bool> s_goes_on{false};   // it is whole, and they may want to go on after it
StreamBufferHandle_t s_stream = nullptr;

// Where the time of a turn goes, for the log: from the end of the recording until it
// was understood, there was an answer, its sound began to come, and it was heard.
struct TurnTimes {
  std::atomic<uint32_t> end_ms{0};
  std::atomic<int> understood{0}, answer{0}, arrived{0};   // zero: not yet
  std::atomic<const char*> hearing{""}, speaking{""};
};
TurnTimes s_times;

const char* name(SpeechProvider provider) {
  return provider == SpeechProvider::kOpenAi ? "OpenAI" : "ElevenLabs";
}

int turn_ms() { return static_cast<int>(static_cast<uint32_t>(esp_timer_get_time() / 1000) - s_times.end_ms); }

int ms_since(int64_t start_us) {
  return static_cast<int>((esp_timer_get_time() - start_us) / 1000);
}

// ===== audio =====

float dbfs(int sample) { return 20.0f * std::log10(static_cast<float>(sample) / 32768.0f); }

void amp(bool on) {
  gpio_set_level(static_cast<gpio_num_t>(s_cfg.pins.amp_sd), on);
}

bool ptt_held() {
  return gpio_get_level(static_cast<gpio_num_t>(s_cfg.pins.ptt)) == 0;
}

void close(i2s_chan_handle_t& channel) {
  if (!channel) return;
  i2s_channel_disable(channel);
  i2s_del_channel(channel);
  channel = nullptr;
}

// Never ESP_ERROR_CHECK: this runs on every turn and needs 3 KB of internal
// RAM, which something else can be holding. It would be four times that with
// 32-bit samples: the wire has 32 bits per slot and only the high 16 are used.
bool open(i2s_chan_handle_t& channel, int rate, bool mic) {
  const VoicePins& pins = s_cfg.pins;
  i2s_chan_config_t port = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  port.auto_clear_after_cb = true;  // silence, not a repeat, once drained
  esp_err_t err = mic ? i2s_new_channel(&port, nullptr, &channel)
                      : i2s_new_channel(&port, &channel, nullptr);
  if (err == ESP_OK) {
    i2s_std_config_t cfg = {};
    cfg.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(static_cast<uint32_t>(rate));
    cfg.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
        I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO);
    cfg.slot_cfg.slot_bit_width = I2S_SLOT_BIT_WIDTH_32BIT;
    cfg.slot_cfg.ws_width = 32;
    if (mic) cfg.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;  // L/R tied to GND
    cfg.gpio_cfg.mclk = I2S_GPIO_UNUSED;
    cfg.gpio_cfg.bclk = static_cast<gpio_num_t>(pins.bclk);
    cfg.gpio_cfg.ws = static_cast<gpio_num_t>(pins.ws);
    cfg.gpio_cfg.din = mic ? static_cast<gpio_num_t>(pins.din) : I2S_GPIO_UNUSED;
    cfg.gpio_cfg.dout = mic ? I2S_GPIO_UNUSED : static_cast<gpio_num_t>(pins.dout);
    err = i2s_channel_init_std_mode(channel, &cfg);
    if (err == ESP_OK) err = i2s_channel_enable(channel);
    if (err != ESP_OK) {
      i2s_del_channel(channel);
      channel = nullptr;
    }
  }
  if (err != ESP_OK)
    ESP_LOGE(TAG, "cannot open the %s: %s", mic ? "microphone" : "amplifier",
             esp_err_to_name(err));
  return err == ESP_OK;
}

struct Level {
  int peak = 0;         // the loudest sample
  int quiet = 32768;    // the same of the quietest piece: how loud the room is

  void add(const Level& piece) {
    peak = std::max(peak, piece.peak);
    quiet = std::min(quiet, piece.quiet);
  }
};

size_t read_mic(int16_t* out, size_t room, Level& level) {
  size_t got = 0;
  // Never more than there is room for: what the driver gives is gone from it.
  const size_t want = std::min(kChunk, room);
  if (i2s_channel_read(s_rx, out, want * sizeof *out, &got, 200) != ESP_OK) return 0;
  const size_t n = got / sizeof *out;
  int peak = 0;
  for (size_t i = 0; i < n; i++) peak = std::max(peak, std::abs(static_cast<int>(out[i])));
  level.peak = std::max(level.peak, peak);
  // Not a part of one, nor the silence of a microphone that is starting.
  if (n == kChunk && peak > 0) level.quiet = std::min(level.quiet, peak);
  return n;
}

// Before it is silent and not after: then the next sentence can begin.
void be_silent() {
  s_cfg.voice_on(false);
  s_playback = Playback::kSilent;
}

// In place of the microphone, which voice_task opens again afterwards.
bool speaker_on(int rate) {
  close(s_rx);
  s_no_speaker = !open(s_tx, rate, false);
  if (s_no_speaker) return false;
  amp(true);
  vTaskDelay(pdMS_TO_TICKS(20));
  return true;
}

// `cuttable`: the button going down means somebody wants to talk.
void speaker_off(bool cuttable, int rate = kMicRate) {
  for (int ms = 0; ms < drain_ms(rate) && !(cuttable && ptt_held()); ms += 10) vTaskDelay(pdMS_TO_TICKS(10));
  amp(false);
  close(s_tx);
}

// `total` samples of a sound, with the speaker on.
template <typename Sample>
void sound(int total, bool cuttable, Sample sample) {
  int16_t out[128];
  for (int i = 0; i < total && !(cuttable && ptt_held());) {
    size_t n = 0, wrote = 0;
    while (n < std::size(out) && i < total) out[n++] = sample(i++);
    i2s_channel_write(s_tx, out, n * sizeof *out, &wrote, 1000);
  }
}

// While what was said is already on its way to be understood.
void confirm(bool cuttable) {
  if (!speaker_on(kMicRate)) return;
  sound(chirp_samples(kMicRate), cuttable, [](int i) { return chirp(i, kMicRate); });
  speaker_off(cuttable);
}

// Right after the last word, in the turn of the speaker that it had: to open it again
// would be half a second more of a microphone that hears nothing.
void say_it_listens(const Cue& cue, int rate) {
  const int breath = rate * kBreathMs / 1000;
  s_cfg.voice_level(dbfs(1));   // a mouth that stayed open would be talking
  sound(breath + cue_samples(cue.opens, rate), true, [&cue, breath, rate](int i) {
    return i < breath ? int16_t{0} : cue_sample(cue.opens, cue.timbre, i - breath, rate);
  });
}

// It takes the microphone, which voice_task opens again: for half a second it hears
// nobody, not even the wake word.
void say_it_stopped() {
  const Cue* cue = cue_named(s_cfg.cues());
  if (!cue || ptt_held() || !speaker_on(kMicRate)) return;
  sound(cue_samples(cue->closes, kMicRate), true,
        [cue](int i) { return cue_sample(cue->closes, cue->timbre, i, kMicRate); });
  speaker_off(true);
}

// The owner chose another one: both, to hear them where they will sound. A sentence that
// comes now waits for a second.
void try_cue() {
  const Cue* cue = cue_named(s_cfg.cues());
  if (!cue || !s_cfg.aloud() || ptt_held() || !speaker_on(kMicRate)) return;
  say_it_listens(*cue, kMicRate);
  sound(kMicRate / 2, true, [](int) { return int16_t{0}; });
  speaker_off(true);
  say_it_stopped();
}

void log_level(size_t frames, const Level& level) {
  if (level.peak == 0)
    ESP_LOGW(TAG, "%u ms of nothing: check the microphone's SD, and L/R to GND",
             static_cast<unsigned>(frames * 1000 / kMicRate));
  else
    ESP_LOGI(TAG, "recorded %u ms, peak %.0f dBFS, room %.0f",
             static_cast<unsigned>(frames * 1000 / kMicRate), dbfs(level.peak), dbfs(level.quiet));
}

// From here on what is recorded is a turn, and whatever was going on is over.
void begin_turn(size_t frames, bool follow_up) {
  {
    std::lock_guard<std::mutex> lock(s_mu);
    s_turn++;   // before the recording it had is overwritten
    s_frames = 0;
    s_recorded = false;
    s_hear = true;
    s_follow_up = follow_up;
    s_only_noise = false;
    s_waiting = false;
    s_say.clear();
    be_silent();   // one may have started since the press
  }
  s_times.understood = s_times.answer = s_times.arrived = 0;
  memcpy(s_clip, s_start, frames * sizeof(int16_t));
  s_frames = frames;
  xTaskNotifyGive(s_speech);
  xTaskNotifyGive(s_ready);
}

// The rest of a turn, until the button goes up. Without one, until they stop talking;
// if it goes down in the middle, it is the button that ends it.
void record_rest(size_t frames, Level level, bool by_button, size_t released) {
  size_t pressed = 0;
  int misses = 0;   // a microphone that stopped must not hold the turn for ever
  for (bool done = false; !done && frames < (by_button ? kMaxFrames : kMaxCalledFrames) && misses < 10;) {
    Level piece;
    const size_t n = read_mic(s_clip + frames, kMaxFrames - frames, piece);
    misses = n ? 0 : misses + 1;
    s_frames = frames += n;
    level.add(piece);
    s_cfg.level(dbfs(piece.peak));
    const bool held = ptt_held();
    released = held ? 0 : released + 1;
    pressed = held ? pressed + 1 : 0;
    if (by_button) {
      if (held && n == kChunk) s_gate.held(dbfs(piece.peak));
      done = released >= kReleaseChunks;
    } else if (pressed >= kPressChunks) {
      by_button = true;
      s_follow_up = false;
      s_follow_ups = 0;
    } else {
      done = n == kChunk && s_gate.feed(dbfs(piece.peak)) == TalkGate::State::kDone;
    }
  }
  log_level(frames, level);
  // In this order: what comes after the recording ends the thinking.
  bus().publish("voice.thinking");
  s_times.end_ms = static_cast<uint32_t>(esp_timer_get_time() / 1000);
  s_recorded = true;
  const bool let_go = !by_button || released >= kReleaseChunks;
  confirm(let_go);
  // It hit the 30 s limit. After letting go, a button that is down is a new turn.
  while (!let_go && ptt_held()) vTaskDelay(pdMS_TO_TICKS(20));
}

void record(int64_t pressed_us) {
  Level level;
  size_t frames = s_last.copy(s_start, kBeforePress), released = 0;
  // By the clock and not by what was recorded: the first reads give what was
  // queued, and return at once.
  while (ms_since(pressed_us) < kTapMs && frames < kStartFrames) {
    frames += read_mic(s_start + frames, kStartFrames - frames, level);
    released = ptt_held() ? 0 : released + 1;
  }
  if (released > 1) return;   // one can be a bounce
  s_follow_ups = 0;
  s_gate.pressed();
  begin_turn(frames, false);
  bus().publish("voice.listening");
  record_rest(frames, level, true, released);
}

// The next piece of the room, kept in s_last. False when there is none.
bool hear_room(Level& piece) {
  if (read_mic(s_last.next(), kChunk, piece) != kChunk) return false;
  s_last.keep();
  return true;
}

// Whether that piece says anything: until then the microphone gives zeros, and one of
// those would be a very quiet room.
bool mic_awake(const Level& piece) { return ms_since(s_mic_us) >= s_mic_ms && piece.peak > 0; }

// The end of a timer does not wait for somebody who was not asked to talk.
bool has_notice() {
  std::lock_guard<std::mutex> lock(s_mu);
  return !s_notice.empty();
}

// Somebody said the wake word, or heard an answer that they may want to go on after.
// Nothing leaves the board until they talk, and the button is still first. After the
// wake word no sound says that it listens: the port would have to turn around, and what
// they say in that half a second would be lost. After an answer, play() said it.
void wait_for_voice(bool follow_up) {
  {
    std::lock_guard<std::mutex> lock(s_mu);
    // It can be a television, so it takes nothing from what is going on: neither a
    // question that is being understood, whose end would take the listening face off,
    // nor a sentence on its way. For those there is the button.
    if (s_hear || s_busy || s_playback != Playback::kSilent) return;
    // After an answer nobody called it, so whatever else there is to say goes first.
    if (follow_up && (!s_say.empty() || !s_notice.empty())) return;
    s_waiting = true;
    s_only_noise = false;   // of a turn before this one
  }
  bus().publish("voice.listening");

  Level level;
  size_t pressed = 0, pieces = 0;
  int misses = 0;
  bool talking = false;
  if (follow_up) s_gate.expect_more();
  else s_gate.expect();
  for (const int64_t start_us = esp_timer_get_time();
       !talking && ms_since(start_us) < kWaitMs && misses < 10 && pressed < kPressChunks &&
       !(follow_up && has_notice());) {
    Level piece;
    pressed = ptt_held() ? pressed + 1 : 0;
    if (!hear_room(piece)) {
      misses++;
      continue;
    }
    misses = 0;
    pieces++;
    level.add(piece);
    s_cfg.level(dbfs(piece.peak));
    talking = s_gate.feed(dbfs(piece.peak)) == TalkGate::State::kTalking;
  }
  // To choose the numbers in talk_gate.h.
  ESP_LOGI(TAG, "%s, and %s after %u ms: peak %.0f dBFS, the room %.0f to %.0f, the voice %.0f",
           follow_up ? "answered" : "called", talking ? "they talk" : "nobody talks",
           static_cast<unsigned>(pieces * kChunk * 1000 / kMicRate), dbfs(level.peak), s_gate.floor(),
           s_gate.loud(), s_gate.voice());
  if (!talking) {
    // Not over the button, which opens it again, nor before a sentence.
    bool tell = follow_up && pressed < kPressChunks;
    {
      std::lock_guard<std::mutex> lock(s_mu);
      s_waiting = false;
      tell = tell && s_say.empty() && s_notice.empty();
    }
    xTaskNotifyGive(s_speech);   // what waited to be said
    bus().publish("voice.idle");
    if (tell) say_it_stopped();
    if (s_wake) wake_reset();
    return;
  }
  s_follow_ups = follow_up ? s_follow_ups + 1 : 0;
  const size_t frames = s_last.copy(s_start, pieces + kBeforeCalled);
  begin_turn(frames, follow_up);
  record_rest(frames, level, false, 0);
}

// One piece of the room, while nobody talks to it.
void listen() {
  Level piece;
  if (!hear_room(piece)) {
    vTaskDelay(pdMS_TO_TICKS(10));
    return;
  }
  if (!mic_awake(piece)) return;
  s_gate.room(dbfs(piece.peak));
  if (!s_wake || !wake_heard(s_last.last())) return;
  ESP_LOGI(TAG, "the wake word");
  wait_for_voice(false);
}

// It said that it would listen and it can not: the falling sound, if nothing is on its
// way to being said.
void take_it_back() {
  std::lock_guard<std::mutex> lock(s_mu);
  s_only_noise = !s_busy && s_playback == Playback::kSilent;
}

// After an answer, as soon as the microphone gives sound again.
void listen_for_more() {
  Level all, piece;
  int misses = 0;
  do {
    if (ptt_held()) return;
    piece = {};
    if (!hear_room(piece)) misses++;
    all.add(piece);
  } while (!mic_awake(piece) && misses < 10 && ms_since(s_mic_us) < kMicStartMs);
  if (!mic_awake(piece)) {
    // A loose wire gives zeros for ever: nothing else would sound meanwhile, and once it
    // touches again it would listen to somebody whom nobody asked.
    ESP_LOGW(TAG, "the microphone gives nothing after %d ms", ms_since(s_mic_us));
    take_it_back();
    return;
  }
  // A click here would be louder than the room.
  ESP_LOGI(TAG, "the microphone is back after %d ms: peak %.0f dBFS", ms_since(s_mic_us),
           dbfs(std::max(all.peak, 1)));
  wait_for_voice(true);
}

bool ready_to_play(int prebuffer_ms = kPrebufferMs) {
  const Playback now = s_playback;
  if (now == Playback::kSilent) return false;
  return now == Playback::kFilled ||
         xStreamBufferBytesAvailable(s_stream) >= static_cast<size_t>(s_rate * 2 / 1000 * prebuffer_ms);
}

// That goes before listening to somebody who was not asked to talk.
bool more_to_say() {
  std::lock_guard<std::mutex> lock(s_mu);
  return !s_say.empty() || !s_notice.empty();
}

// Once, and not if there are words on their way.
bool ended_in_noise() {
  std::lock_guard<std::mutex> lock(s_mu);
  return s_only_noise.exchange(false) && s_say.empty() && s_notice.empty();
}

// Until the sentence ends or the button goes down: you want to talk over it. True if
// they heard all of it and it listens now, because they may want to go on.
bool play() {
  bool whole = false;
  const int rate = s_rate;
  if (speaker_on(rate)) {
    Loudness loudness(rate);
    int16_t in[128];
    int dry_ms = 0;
    int prebuffer_ms = kPrebufferMs;
    while (!ptt_held()) {
      // Asked before reading, or the last piece could arrive in between.
      const bool filled = s_playback == Playback::kFilled;
      const size_t n = xStreamBufferReceive(s_stream, in, sizeof in, pdMS_TO_TICKS(20)) / sizeof(int16_t);
      if (n == 0) {
        whole = filled;
        if (filled || s_playback == Playback::kSilent) break;
        if ((dry_ms += 20) < kDryMs) continue;
        ESP_LOGW(TAG, "the network fell behind");
        prebuffer_ms = std::min(prebuffer_ms * 3, kMaxPrebufferMs);
        while (!ptt_held() && s_playback == Playback::kFilling && !ready_to_play(prebuffer_ms))
          vTaskDelay(pdMS_TO_TICKS(10));
        continue;
      }
      dry_ms = 0;
      int peak = 1;
      for (size_t i = 0; i < n; i++) {
        in[i] = static_cast<int16_t>(loudness(in[i]));
        peak = std::max(peak, std::abs(static_cast<int>(in[i])));
      }
      s_cfg.voice_level(dbfs(peak));
      size_t wrote = 0;
      s_sounded = true;
      if (const int arrived = s_times.arrived.exchange(0))
        ESP_LOGI(TAG, "turn: understood %d ms (%s), answer %d, sound %d (%s), heard %d",
                 s_times.understood.load(), s_times.hearing.load(), s_times.answer.load(), arrived,
                 s_times.speaking.load(), turn_ms());
      i2s_channel_write(s_tx, in, n * sizeof *in, &wrote, 1000);
    }
    // In this order: speech_task takes the next sentence and says no, together.
    whole = whole && s_follow_ups < kMaxFollowUps && !more_to_say() && s_goes_on;
    if (const Cue* cue = whole ? cue_named(s_cfg.cues()) : nullptr) say_it_listens(*cue, rate);
    speaker_off(true, rate);
  }
  be_silent();
  return whole;
}

void voice_task(void*) {
  bool more = false;
  for (;;) {
    // Open all the time and not only on a press: see kMicStartMs.
    if (!s_rx) {
      bool opened = open(s_rx, kMicRate, true);
      for (int tries = 0; !opened && more && tries < 6; tries++) {   // they are about to talk
        vTaskDelay(pdMS_TO_TICKS(50));
        opened = open(s_rx, kMicRate, true);
      }
      if (!opened) {
        // Or it would listen whenever it opens, to somebody who is not talking to it. And
        // it says so now: the sound does not need the microphone.
        if (std::exchange(more, false)) {
          take_it_back();
          if (ended_in_noise()) say_it_stopped();
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
        continue;
      }
      s_mic_us = esp_timer_get_time();
      s_mic_ms = kMicWakeMs;   // the first time is in setup()
      s_last.clear();
      if (s_wake) wake_reset();
    }
    if (std::exchange(more, false)) {
      listen_for_more();
      continue;   // a turn closes the microphone, and what follows reads it
    }
    if (ptt_held()) {
      const int64_t pressed_us = esp_timer_get_time();
      vTaskDelay(pdMS_TO_TICKS(kPressMs));
      if (!ptt_held()) continue;
      {
        std::lock_guard<std::mutex> lock(s_mu);   // say() may be about to begin
        be_silent();
      }
      record(pressed_us);
    } else if (ready_to_play()) {
      s_only_noise = false;   // a sentence says more than a sound
      more = play();
    } else if (ended_in_noise()) {
      say_it_stopped();
    } else if (s_new_cue.exchange(false)) {
      try_cue();
    } else {
      listen();
    }
  }
}

// ===== speech =====

void give_up(const char* reason) {
  ESP_LOGW(TAG, "nothing to ask: %s", reason);
  bus().publish("voice.idle");
  bus().publish("voice.error", reason);
}

// What they said goes to the brain.
void hear_turn(uint32_t turn) {
  const auto stale = [turn] { return s_turn != turn; };
  const SpeechAccess access = s_cfg.hearing();
  const char* reason = nullptr;
  std::optional<std::string> text;
  if (access.api_key.empty()) reason = voice_error::kNoKey;
  else if (!s_cfg.online()) reason = voice_error::kOffline;
  else text = hear(access, {s_clip, [](bool* done) {
                              *done = s_recorded;   // before the count, or the end is cut
                              return s_frames.load();
                            }, stale}, &reason);
  // It can fail while the owner still talks. The turn ends when they are done.
  while (!s_recorded && !stale()) vTaskDelay(pdMS_TO_TICKS(20));
  if (stale()) return;
  if (text && text->empty()) {
    if (s_follow_up) {   // a noise, or somebody it did not understand
      bus().publish("voice.idle");
      std::lock_guard<std::mutex> lock(s_mu);
      s_only_noise = !stale();   // or it would sound after the turn that took its place
      return;
    }
    reason = voice_error::kUnheard;
  }
  if (reason || !text) {
    give_up(reason ? reason : voice_error::kTimeout);
    return;
  }
  ESP_LOGI(TAG, "heard: %.200s", text->c_str());
  s_times.hearing = name(access.provider);
  s_times.understood = std::max(turn_ms(), 1);
  s_cfg.ask(*text);
}

// With the voice decided: the pack's, or the owner's if that one was refused.
SpeechAccess speaking() {
  SpeechAccess access = s_cfg.speaking();
  std::lock_guard<std::mutex> lock(s_mu);
  return s_choice.pick(std::move(access), esp_timer_get_time() / 1000);
}

// Connecting takes from half a second to almost three, so it starts with the turn, and
// is not done again while the conversation goes on.
void ready_task(void*) {
  for (;;) {
    if (!ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(kKeepMs))) {
      speak_keep();
      continue;
    }
    const SpeechAccess access = speaking();
    if (access.voice.empty() || !s_cfg.online() || !s_cfg.aloud()) continue;
    const int64_t start_us = esp_timer_get_time();
    if (speak_soon(access)) ESP_LOGI(TAG, "ready to speak after %d ms", ms_since(start_us));
  }
}

bool interrupted() {
  std::lock_guard<std::mutex> lock(s_mu);
  return s_hear;
}

// False when the button went down before any of it was heard.
bool say(const std::string& text) {
  SpeechAccess access = speaking();
  if (access.api_key.empty() || access.voice.empty() || !s_cfg.online()) return true;   // it is on the screen
  while (s_playback != Playback::kSilent) {   // the one before
    if (interrupted()) return false;
    vTaskDelay(pdMS_TO_TICKS(20));
  }
  {
    // With the lock, or a turn that begins right now would not silence it.
    std::lock_guard<std::mutex> lock(s_mu);
    if (s_hear) return false;
    xStreamBufferReset(s_stream);
    s_rate = speech_rate(access.provider);
    s_sounded = false;
    s_cfg.voice_on(true);
    s_playback = Playback::kFilling;
  }

  const int64_t start_us = esp_timer_get_time();
  // The first sentence after a question. It can be one of a reflex.
  const bool answers = s_times.understood && !s_times.answer;
  if (answers) {
    s_times.speaking = name(access.provider);
    s_times.answer = turn_ms();
  }
  // For the log: whether a pause was the network's. More than kPrebufferMs of
  // waiting, or sound that takes longer to come than to be heard, is heard.
  int64_t first_us = 0, last_us = 0;
  int longest_ms = 0;
  size_t bytes = 0;
  uint8_t odd = 0;
  bool has_odd = false;   // a piece can end in the middle of a sample
  const auto give = [](const uint8_t* data, size_t len) {
    while (len > 0) {
      if (s_playback != Playback::kFilling) return false;
      const size_t n = xStreamBufferSend(s_stream, data, len, pdMS_TO_TICKS(50));
      data += n;
      len -= n;
    }
    return true;
  };
  const SpeechSink sink = [&](const uint8_t* data, size_t len) {
    if (len == 0) return s_playback == Playback::kFilling;
    if (!first_us) {
      ESP_LOGI(TAG, "first sound after %d ms", ms_since(start_us));
      first_us = esp_timer_get_time();
      if (answers) s_times.arrived = turn_ms();
    } else {
      longest_ms = std::max(longest_ms, ms_since(last_us));
    }
    bytes += len;
    if (has_odd) {
      const uint8_t sample[2] = {odd, data[0]};
      if (!give(sample, 2)) return false;
      data++;
      len--;
    }
    has_odd = len % 2;
    if (has_odd) odd = data[len - 1];
    const bool taken = give(data, len - has_odd);
    last_us = esp_timer_get_time();   // not what it waited for room
    return taken;
  };
  const char* reason = speak(access, text, sink);
  if (VoiceChoice::try_own(access, reason, first_us != 0) && s_playback == Playback::kFilling) {
    ESP_LOGW(TAG, "the voice of the pack was refused (%s): trying the owner's", reason);
    const SpeechAccess packs = access;
    access.voice = access.own_voice;
    reason = speak(access, text, sink);
    const bool worked = !reason && first_us;
    if (worked || VoiceChoice::is_refusal(reason)) {
      std::lock_guard<std::mutex> lock(s_mu);
      s_choice.refused(packs, worked, esp_timer_get_time() / 1000);
    }
  }
  if (first_us)
    ESP_LOGI(TAG, "%d ms of sound came in %d ms, the longest wait %d ms",
             static_cast<int>(bytes * 1000LL / (s_rate * 2)), ms_since(first_us), longest_ms);
  s_goes_on = !reason && s_cfg.goes_on(text);
  // Only if nobody cut in.
  Playback filling = Playback::kFilling;
  const bool whole = s_playback.compare_exchange_strong(filling, Playback::kFilled);
  if (!whole) s_cfg.voice_on(false);   // it can have been silenced as it began
  s_problem = reason;
  if (reason) ESP_LOGE(TAG, "not said: %s", reason);
  if (whole && (reason || !first_us || s_no_speaker)) s_cfg.unsaid(text);
  // Without a speaker it would be tried for ever.
  return whole || s_sounded || s_no_speaker;
}

void speech_task(void*) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    for (;;) {
      bool hear = false;
      uint32_t turn = 0;
      bool notice = false;
      std::string text;
      {
        std::lock_guard<std::mutex> lock(s_mu);
        hear = std::exchange(s_hear, false);
        turn = s_turn;
        // They may be about to talk, and then it waits.
        notice = !hear && !s_waiting && !s_notice.empty();
        if (!hear && !s_waiting) text = std::exchange(notice ? s_notice : s_say, {});
        s_busy = hear || !text.empty();
        // The one that sounds may be an answer still: this one comes after it, and
        // not a microphone. And it says more than a sound.
        if (!text.empty()) s_goes_on = s_only_noise = false;
      }
      if (hear) {
        hear_turn(turn);
      } else if (text.empty()) {
        break;
      } else if (!say(text) && notice) {
        std::lock_guard<std::mutex> lock(s_mu);
        s_notice = s_notice.empty() ? std::move(text) : text + " " + s_notice;
      }
      // What this board runs out of. Voice has the brain and the web UI beside it.
      ESP_LOGI(TAG, "internal RAM: %u bytes free, %u at the lowest",
               static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
               static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)));
    }
  }
}

bool setup() {
  gpio_config_t out = {};
  out.pin_bit_mask = 1ULL << s_cfg.pins.amp_sd;
  out.mode = GPIO_MODE_OUTPUT;
  gpio_config_t in = {};
  in.pin_bit_mask = 1ULL << s_cfg.pins.ptt;
  in.mode = GPIO_MODE_INPUT;
  in.pull_up_en = GPIO_PULLUP_ENABLE;
  if (gpio_config(&out) != ESP_OK || gpio_config(&in) != ESP_OK) {
    ESP_LOGE(TAG, "bad amplifier or button pin");
    return false;
  }
  amp(false);

  const auto psram = [](size_t bytes) { return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM); };
  s_clip = static_cast<int16_t*>(psram(kMaxFrames * sizeof(int16_t)));
  s_start = static_cast<int16_t*>(psram(kStartFrames * sizeof(int16_t)));
  s_stream = xStreamBufferCreateWithCaps(kStreamBytes, 1, MALLOC_CAP_SPIRAM);
  s_room = static_cast<int16_t*>(psram(LastSound::kSize * sizeof(int16_t)));
  if (!s_clip || !s_start || !s_stream || !s_room) {
    ESP_LOGE(TAG, "no PSRAM for the recording");
    return false;
  }
  s_last.use(s_room);
  s_mic_us = esp_timer_get_time();
  return open(s_rx, kMicRate, true);
}

void undo() {
  close(s_rx);
  heap_caps_free(s_clip);
  heap_caps_free(s_start);
  heap_caps_free(s_room);
  if (s_stream) vStreamBufferDeleteWithCaps(s_stream);
  if (s_speech) vTaskDeleteWithCaps(s_speech);
  if (s_ready) vTaskDeleteWithCaps(s_ready);
  s_clip = s_start = s_room = nullptr;
  s_stream = nullptr;
  s_speech = s_ready = nullptr;
}

}  // namespace

bool voice_start(const VoiceConfig& cfg) {
  s_cfg = cfg;
  silence_key_log();
  // The stacks are in PSRAM because internal RAM is what this board runs out
  // of, so nothing on these tasks may write to flash. Nor read a partition, which is
  // why the wake word is loaded here.
  const bool audio = setup();
  // Without it there is still the button.
  s_wake = audio && wake_start(kChunk);
  if (!audio ||
      xTaskCreatePinnedToCoreWithCaps(speech_task, "speech", 10240, nullptr, 4, &s_speech, 0,
                                      MALLOC_CAP_SPIRAM) != pdPASS ||
      // Below speech_task: the handshake must not slow down the upload.
      xTaskCreatePinnedToCoreWithCaps(ready_task, "ready", 10240, nullptr, 3, &s_ready, 0,
                                      MALLOC_CAP_SPIRAM) != pdPASS ||
      xTaskCreatePinnedToCoreWithCaps(voice_task, "voice", 8192, nullptr, 5, nullptr, 1,
                                      MALLOC_CAP_SPIRAM) != pdPASS) {
    undo();
    s_problem = "no_audio";
    ESP_LOGE(TAG, "no audio");
    return false;
  }
  s_cue = cue_named(s_cfg.cues());
  bus().subscribe("config.changed", [](const Event&) {
    const Cue* now = cue_named(s_cfg.cues());
    if (std::exchange(s_cue, now) != now) s_new_cue = true;
  });
  bus().subscribe("speech.say", [](const Event& ev) {
    if (!s_cfg.aloud()) return;   // it is on the screen
    {
      std::lock_guard<std::mutex> lock(s_mu);
      if (!s_recorded) return;   // it is on the screen; the owner is talking
      s_say = ev.payload;
    }
    xTaskNotifyGive(s_speech);
  });
  s_started = true;
  return true;
}

void voice_notice(const std::string& text) {
  if (!s_started) return;
  {
    std::lock_guard<std::mutex> lock(s_mu);
    // Two can end during one turn, and after a night without power there can be twenty:
    // the first ones are said, and the screen has them all.
    if (s_notice.empty()) s_notice = text;
    else if (s_notice.size() + text.size() < 400) s_notice += " " + text;
  }
  xTaskNotifyGive(s_speech);
}

const char* voice_problem() { return s_no_speaker ? "no_audio" : s_problem.load(); }

bool voice_pack_refused() {
  if (!s_started) return false;
  const SpeechAccess access = s_cfg.speaking();
  std::lock_guard<std::mutex> lock(s_mu);
  return s_choice.replaced(access, esp_timer_get_time() / 1000);
}

}  // namespace buddy
