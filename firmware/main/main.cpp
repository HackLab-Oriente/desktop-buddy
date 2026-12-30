// Desktop Buddy — the framework, wired up. ESP32-S3: a touch wire for
// petting, the GC9A01 round color face, a WS2812 mood ring, and a real Brain.
// Everything talks through the event bus; nothing here calls a driver directly.
//
// Consumes: brain.reply  (the {emotion, utterance} contract, fanned out)
//           speech.say   (routed to face.say; voice says it out loud)
//           speech.line  (a sentence of the pack's, out through speech.say)
//           face.emotion (which face a speech.line with no name is for, and
//                          which one to go back to after a moment)
//           voice.listening · voice.thinking  (the face the pack has for them)
//           voice.idle · brain.idle  (and the one there was, if none came since)
//           timer.done · timer.reminder  (puts the face for it)
//           timer.idle   (shows the clock, if the owner wants it)
//           brain.thinking · brain.idle  (only on a board with NO reflexes, to
//                          map the brain's mood intent to the built-in moods)
// Emits:    boot.status · boot.ready · face.emotion · face.say · led.mood ·
//           face.clock ·
//           speech.say ·
//           brain.idle   (when a reply sets no mood-bearing expression) ·
//           brain.error  (when a reply says nothing we can express)
//
// FOUR RULES GOVERN THE ORDER BELOW. Three of them are invisible in the code:
//
//   1. Subscribers before publishers. The bus has no replay — an event
//      published before its subscriber exists is gone, not delivered late.
//   2. The face first, because everything after it is slow. wifi_start alone
//      is up to 15 s, and the splash is what covers it.
//   3. Flash before reflexes: the reflex layer reads /flash.
//   4. Reflexes before senses. Start touch first and the first pet does
//      nothing — the failure a workshop attendee cannot diagnose.
#include "actions.h"
#include "berry_host.h"
#include "boot_button.h"
#include "brain.h"
#include "bus.h"
#include "clock.h"
#include "config.h"
#include "expressions.h"
#include "face_model.h"
#include "follow_up.h"
#include "lines.h"
#include "moments.h"
#include "mood_model.h"
#include "net.h"
#include "notes.h"
#include "pack.h"
#include "reminder_text.h"
#include "reminders.h"
#include "senses.h"
#include "timer_text.h"
#include "timers.h"
#include "voice.h"
#include "webui.h"

#include "cJSON.h"
#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_littlefs.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/platform.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

static const char *TAG = "buddy";

namespace {

// For a pack that does not say who the buddy is. It picks no language: only a
// pack knows its own.
constexpr char kBuiltInCharacter[] =
    "You are Desktop Buddy, a small, cheerful desktop robot. Answer in the "
    "language you are spoken to, in under 20 words.";

// Deliberately NOT ESP_ERROR_CHECK. This now runs before face_start(), so an
// abort here is a black screen and a silent boot loop -- the buddy would have
// no way to say what happened. A missing or corrupt storage partition costs
// the pack, not the creature: without it the built-in face and moods are
// still there, which is the whole point of keeping built-ins.
void mount_flash() {
  esp_vfs_littlefs_conf_t conf = {};
  conf.base_path = "/flash";
  conf.partition_label = "storage";
  conf.format_if_mount_failed = true;
  const esp_err_t err = esp_vfs_littlefs_register(&conf);
  if (err != ESP_OK)
    ESP_LOGE(TAG, "no /flash (%s) — built-in face, no pack and no reflexes",
             esp_err_to_name(err));
}

#if CONFIG_BUDDY_PIN_BOOT >= 0
// gpio_config() accepts these and takes the pin away from whoever has it: on a
// flash pin that is a board that dies at every boot, and on one of ours, a line
// that idles low, which is a factory reset every 10 s.
constexpr bool boot_pin_is_free(int pin) {
  if (pin == 19 || pin == 20) return false;   // USB
  if (pin >= 22 && pin <= 37) return false;   // absent, flash, octal PSRAM
  for (int used : {CONFIG_BUDDY_GC9A01_SCLK, CONFIG_BUDDY_GC9A01_MOSI,
                   CONFIG_BUDDY_GC9A01_CS, CONFIG_BUDDY_GC9A01_DC,
                   CONFIG_BUDDY_GC9A01_RST, CONFIG_BUDDY_GC9A01_BL,
                   CONFIG_BUDDY_PIN_TOUCH, CONFIG_BUDDY_WS2812_PIN,
#if CONFIG_BUDDY_RC522_ENABLED
                   CONFIG_BUDDY_RC522_SCK, CONFIG_BUDDY_RC522_MISO,
                   CONFIG_BUDDY_RC522_MOSI, CONFIG_BUDDY_RC522_CS,
                   CONFIG_BUDDY_RC522_RST,
#endif
#if CONFIG_BUDDY_VOICE_ENABLED
                   CONFIG_BUDDY_VOICE_BCLK, CONFIG_BUDDY_VOICE_WS,
                   CONFIG_BUDDY_VOICE_DIN, CONFIG_BUDDY_VOICE_DOUT,
                   CONFIG_BUDDY_VOICE_AMP_SD, CONFIG_BUDDY_VOICE_PTT,
#endif
                  })
    if (pin == used) return false;
  return true;
}
static_assert(boot_pin_is_free(CONFIG_BUDDY_PIN_BOOT),
              "BUDDY_PIN_BOOT is reserved or already used by another part");

void boot_button_task(void *) {
  constexpr gpio_num_t kPin = static_cast<gpio_num_t>(CONFIG_BUDDY_PIN_BOOT);
  gpio_config_t io_conf = {};
  io_conf.pin_bit_mask = (1ULL << CONFIG_BUDDY_PIN_BOOT);
  io_conf.mode = GPIO_MODE_INPUT;
  io_conf.pull_up_en = GPIO_PULLUP_ENABLE;
  // An unconfigured pin can read 0 for good, and that is a factory reset.
  const esp_err_t err = gpio_config(&io_conf);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "GPIO %d: %s — no BOOT button", CONFIG_BUDDY_PIN_BOOT,
             esp_err_to_name(err));
    vTaskDelete(nullptr);
    return;
  }

  constexpr int kPollMs = 100;
  buddy::BootButton button;
  for (;;) {
    switch (button.update(gpio_get_level(kPin) == 0, kPollMs)) {
    case buddy::BootButton::Action::kPortal:
      ESP_LOGI(TAG, "BOOT held 3 s: opening the wifi portal");
      buddy::wifi_portal_open();
      break;
    case buddy::BootButton::Action::kFactoryReset:
      ESP_LOGW(TAG, "BOOT held 10 s: erasing the settings, the reminders and what it knows about its owner, and restarting");
      if (nvs_flash_erase() == ESP_OK)
        esp_restart();
      ESP_LOGE(TAG, "Failed to erase NVS");
      break;
    case buddy::BootButton::Action::kNone:
      break;
    }
    vTaskDelay(pdMS_TO_TICKS(kPollMs));
  }
}
#endif

// Only the bus task touches it.
buddy::MomentFace s_face;

void begin_moment(buddy::Moment moment) {
  const std::string face = buddy::pack_moment(moment);
  s_face.begin(moment, face);
  buddy::bus().publish("face.emotion", face);
}

// Not by the bus: with it full, a countdown would end without a word.
void timer_over(uint32_t seconds) {
  const std::string text =
      buddy::timer_done_text(seconds, buddy::pack_phrase(buddy::Phrase::kTimer));
  buddy::face_notice(text);
#if CONFIG_BUDDY_VOICE_ENABLED
  buddy::voice_notice(text);
#endif
}

// The same, but it waits for them: nobody asked to be told at eight only to miss it by
// being in the kitchen.
void reminder_over(const buddy::Reminder &reminder, bool late) {
  struct tm now = {};
  const bool today = buddy::clock_local(&now) &&
                     buddy::wall_minutes(now) / 1440 == reminder.when / 1440;
  const std::string text = buddy::reminder_text(
      reminder.text, buddy::clock_words(buddy::wall_tm(reminder.when), today), late,
      buddy::pack_phrase(late ? buddy::Phrase::kReminderLate : buddy::Phrase::kReminder));
  // The screen holds 127 bytes. With a pack that says a lot, what they wrote goes alone;
  // the voice says it all.
  buddy::face_notice_until_seen(text.size() < 128 ? text : reminder.text, reminder.id,
                                buddy::reminders_seen);
#if CONFIG_BUDDY_VOICE_ENABLED
  buddy::voice_notice(text);
#endif
}

// `face`: the one s_face goes back to.
void end_moment(const std::string &face) {
  if (!face.empty()) buddy::bus().publish("face.emotion", face);
}

// Never mute, not even with a pack that has no sentences at all.
void say_line(const buddy::Event &ev) {
  const std::string &wanted = ev.payload.empty() ? s_face.now() : ev.payload;
  std::string line;
  if (!buddy::lines_has(wanted.c_str()))
    ESP_LOGW(TAG, "no sentences for \"%.48s\"", wanted.c_str());
  if (!buddy::lines_say(wanted.c_str(), line)) line = "...";
  buddy::bus().publish("speech.say", line);
}

#if CONFIG_MBEDTLS_CUSTOM_MEM_ALLOC
// TLS needs tens of KB, and what WiFi sends and DMA cannot leave the internal RAM: with
// both in it, a question left 8-12 KB free. A board without PSRAM still works.
void *tls_calloc(size_t n, size_t size) {
  return heap_caps_calloc_prefer(n, size, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT,
                                 MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}
#endif

// The same for JSON: a question is a few KB, more than once while it is being
// written.
void *json_malloc(size_t n) {
  return heap_caps_malloc_prefer(n, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT,
                                 MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

// The one place that says what a buddy is before its owner changes anything.
void load_config() {
  uint8_t mac[6] = {};
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  char name[16];
  snprintf(name, sizeof name, "buddy-%02x%02x", mac[4], mac[5]);
  buddy::config_start({
      .device_name = name,
      .brain_model = "claude-haiku-5-5",
      .brain_api_key = CONFIG_BUDDY_ANTHROPIC_API_KEY,
#if CONFIG_BUDDY_WEB_AUTH_NONE
      .auth_mode = "none",
#else
      .auth_mode = "pin",
#endif
      .auth_password = "",
      .pack_active = buddy::kFactoryPack,
      .stt = "elevenlabs",
      .tts = "elevenlabs",
      .elevenlabs_key = "",
      // "Jade", one of the few that ElevenLabs promises not to retire. A free
      // account cannot use it: https://elevenlabs.io/pricing/api
      .elevenlabs_voice = "g7LVvkPWALzPxOQbF6OE",
      .openai_key = CONFIG_BUDDY_OPENAI_API_KEY,
      .openai_voice = "marin",
      .follow_up = "question",
      .voice_cues = "console",
      .voice_answers = "both",
      .clock_zone = "",   // unknown: the page takes it from the browser
      .clock_tz = "",
      .clock_format = "24",
      .clock_show = "idle",
      .clock_style = "line",
      .home_address = "",
      .home_key = "",
      .home_language = "es",
      .home_names = "",
  });
}

#if CONFIG_BUDDY_VOICE_ENABLED
buddy::SpeechAccess speech_access(std::string buddy::Config::*provider) {
  const buddy::Config config = buddy::config_get();
  const bool openai = config.*provider == "openai";
  const std::string own = openai ? config.openai_voice : config.elevenlabs_voice;
  const std::string packs =
      buddy::pack_voice(openai ? buddy::VoiceOf::kOpenAi : buddy::VoiceOf::kElevenLabs);
  return {openai ? buddy::SpeechProvider::kOpenAi : buddy::SpeechProvider::kElevenLabs,
          openai ? config.openai_key : config.elevenlabs_key, packs.empty() ? own : packs,
          buddy::pack_language(), packs.empty() ? std::string() : own};
}

// The last question by voice. Only voice's task touches it.
uint32_t s_voice_asked = 0;
int64_t s_voice_asked_us = 0;

// The answer to that question, once and soon: a reflex can say the same words later.
bool goes_on(const std::string& said) {
  bool waits = false;
  if (esp_timer_get_time() - s_voice_asked_us > 60 * 1000000LL ||
      !buddy::brain_owner_said(s_voice_asked, said, &waits))
    return false;
  s_voice_asked = 0;
  return buddy::follows_up(buddy::config_get().follow_up, said, waits);
}
#endif

std::vector<std::string> face_names() {
  std::vector<std::string> names;
  const buddy::Emotions faces = buddy::emotions();
  for (const buddy::Emotion &e : *faces) names.push_back(e.name);
  return names;
}

} // namespace

extern "C" void app_main() {
#if CONFIG_MBEDTLS_CUSTOM_MEM_ALLOC
  // Before the WiFi, which uses it too. What mbedTLS took before app_main came
  // from the same heap, so it can be freed here.
  mbedtls_platform_set_calloc_free(tls_calloc, heap_caps_free);
#endif
  cJSON_Hooks json = {json_malloc, heap_caps_free};
  cJSON_InitHooks(&json);

  // Not ESP_ERROR_CHECK. NO_FREE_PAGES and NEW_VERSION_FOUND are ordinary
  // outcomes after an OTA or a partition-table change, and aborting here is a
  // dark screen and a reboot loop with the reason only on a serial console
  // nobody at a workshop has attached.
  esp_err_t nvs = nvs_flash_init();
  if (nvs == ESP_ERR_NVS_NO_FREE_PAGES ||
      nvs == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    ESP_LOGW(TAG, "nvs needs erasing (%s)", esp_err_to_name(nvs));
    if (nvs_flash_erase() == ESP_OK)
      nvs = nvs_flash_init();
  }
  if (nvs != ESP_OK)
    ESP_LOGE(TAG, "no nvs (%s) — wifi will not start", esp_err_to_name(nvs));
  load_config();
  buddy::notes_start();
  buddy::reminders_load();

#if CONFIG_BUDDY_PIN_BOOT >= 0
  xTaskCreatePinnedToCore(boot_button_task, "boot_button", 3072, nullptr, 5, nullptr, 0);
#endif

  buddy::bus_start();

#if CONFIG_BUDDY_DEBUG
  // Event tracer: every bus event in the serial log. First subscriber, so it
  // prints before any reflex reacts. Disable via menuconfig → Desktop Buddy.
  buddy::bus().subscribe("*", [](const buddy::Event &ev) {
    ESP_LOGI("trace", "[%s] %.120s", ev.name.c_str(), ev.payload.c_str());
  });
#endif

  // Flash and the pack come before the face, so that the first one it shows is
  // the pack's. Only the first boot of a board pays for a format, and only one
  // with a new packs/zero for writing it.
  mount_flash();
  buddy::pack_start(buddy::config_get().pack_active, [](const std::string &id) {
    buddy::ConfigChange change;
    change.pack_active = id;
    return buddy::config_apply(change);
  }, buddy::reflexes_last_boot() == buddy::LastBoot::kNewPackFailed);

  // Now the face, so the boot splash is on screen while everything slower
  // happens behind it. Each step below announces itself on the bus, and the
  // splash shows that as its status line — a real step, not a fake timer.
  buddy::face_start(); // GC9A01 round color face + boot splash
  buddy::led_start();  // WS2812 mood ring

  // Another pack brings its reflexes, and a reflex can ask for another pack.
  buddy::pack_reflexes(buddy::reflexes_switch);
  buddy::reflexes_on_pack_load([](const std::string &id) {
    if (buddy::pack_went_back()) {
      // Or a reflex that asks at every boot would be a boot loop.
      ESP_LOGW(TAG, "pack_load(%s): the last pack took the board down, choose one on the web", id.c_str());
    } else {
      const buddy::PackChange r = buddy::pack_use(id);
      if (r.status == buddy::PackChange::Status::kSaved) return;
      ESP_LOGW(TAG, "pack_load(%s): %s %s", id.c_str(), r.field, r.detail.c_str());
    }
    buddy::bus().publish("pack.failed", id);
  });

  // Before the reflexes: a face or a mood that one of them sets for the same event
  // has to come after these.
  buddy::bus().subscribe("face.emotion", [](const buddy::Event &ev) {
    if (buddy::emotion_index(ev.payload.c_str()) >= 0) s_face.on_face(ev.payload);
  });
  buddy::bus().subscribe("voice.listening", [](const buddy::Event &) {
    begin_moment(buddy::Moment::kListening);
  });
  buddy::bus().subscribe("voice.thinking", [](const buddy::Event &) {
    begin_moment(buddy::Moment::kThinking);
  });
  for (const char *over : {"voice.idle", "voice.error"})
    buddy::bus().subscribe(over, [](const buddy::Event &) { end_moment(s_face.end()); });
  // Without a key or a network there is an error and no brain.idle. "busy" is about
  // a question that was turned away: the one in flight still has its own end.
  buddy::bus().subscribe("brain.idle", [](const buddy::Event &) {
    end_moment(s_face.end(buddy::Moment::kThinking));
  });
  buddy::bus().subscribe("brain.error", [](const buddy::Event &ev) {
    if (ev.payload != buddy::brain_error::kBusy) end_moment(s_face.end(buddy::Moment::kThinking));
  });

  // The words go by themselves, see timer_over() and reminder_over().
  for (const char *over : {"timer.done", "timer.reminder"})
    buddy::bus().subscribe(over, [](const buddy::Event &) {
      buddy::bus().publish("face.emotion", buddy::pack_moment(buddy::Moment::kTimer));
    });
  buddy::bus().subscribe("timer.idle", [](const buddy::Event &) {
    if (buddy::config_get().clock_show == "idle") buddy::bus().publish("face.clock", "idle");
  });

  // Reflex layer: Berry when present, C fallback otherwise.
  buddy::bus().publish("boot.status", "loading reflexes");
  // No C fallback. It was a second copy of the seed behaviour that had
  // already drifted from packs/zero, and its trigger is a build mistake — a
  // clone without --recursive — not a device state. "Never a brick" protects
  // the creature from its environment; it does not owe anyone a quieter,
  // wronger demo that looks like the real one.
  if (!buddy::berry_host_start(buddy::pack_root() + "/reflexes/main.be", [](std::string *main_script) {
        if (!buddy::pack_make_own()) return false;
        *main_script = buddy::pack_root() + "/reflexes/main.be";
        return true;
      })) {
    buddy::bus().publish("boot.status", "sin reflejos");
    // No pack reflexes loaded, so nothing would map the brain's mood intent
    // (brain.thinking / brain.idle) to an actual mood. The framework fills in a
    // default mapping to the built-in mood names. A pack with reflexes owns this
    // instead -- packs/zero maps them in reflexes/main.be -- so this fallback
    // exists only for the no-reflexes board.
    buddy::bus().subscribe("brain.thinking", [](const buddy::Event&) {
      // No fallback here: if the pack has no "thinking" mood the spin simply
      // never starts, which is not a stuck state. Falling back to mood 0 would
      // make thinking and idle land on the same mood and erase the indicator.
      buddy::bus().publish("led.mood", "thinking");
    });
    buddy::bus().subscribe("brain.idle", [](const buddy::Event&) {
      // brain.idle MUST end the spin. "calm" is the built-in resting mood, but a
      // pack that replaced the table need not carry it, and on a no-reflexes
      // board nothing else maps brain.idle -- so a missing "calm" would leave
      // the ring spinning. Fall back to mood 0, which always exists (set_moods
      // refuses an empty table) and therefore always resolves.
      const char* rest = "calm";
      const buddy::Moods moods = buddy::moods();   // `rest` points into it
      if (buddy::mood_index(moods, "calm") < 0) rest = moods->front().name.c_str();
      buddy::bus().publish("led.mood", rest);
    });
  }

  // brain.reply is the one contract-level reflex the framework owns:
  // parse {utterance, emotion} and fan out to expressions.
  buddy::bus().subscribe("brain.reply", [](const buddy::Event &ev) {
    // LLMs wrap JSON in fences despite instructions, and describe the format
    // in prose before emitting it. Anchoring on the FIRST '{' broke on
    // "the format {utterance, emotion}: {...}" — an ordinary reply — so every
    // '{' is tried in turn until one parses. cJSON tolerates trailing text.
    const std::string &p = ev.payload;
    cJSON *j = nullptr;
    for (size_t at = p.find('{'); at != std::string::npos && !j;
         at = p.find('{', at + 1))
      j = cJSON_Parse(p.c_str() + at);
    if (!j) {
      ESP_LOGW(TAG, "brain reply has no JSON object: %.200s", p.c_str());
      // No expression was set, so the ring is still on the "thinking" mood the
      // brain signalled at the start of the ask. Signal rest so a reflex (or the
      // firmware default) ends the spin instead of leaving it running.
      buddy::bus().publish("brain.idle");
      // Never mute: text cut short, or that is not our JSON, is a failed ask.
      buddy::bus().publish("brain.error", buddy::brain_error::kBadReply);
      return;
    }
    cJSON* emotion = cJSON_GetObjectItem(j, "emotion");
    cJSON* utterance = cJSON_GetObjectItem(j, "utterance");
    // Validated here, not downstream: the registry documents face.emotion as
    // a name from the table, and packs subscribe to the bus. A contract has to
    // hold at the publisher.
    const buddy::Emotions faces = buddy::emotions();
    const int ei =
        cJSON_IsString(emotion)
            ? buddy::emotion_index_any_case(faces, emotion->valuestring)
            : -1;
    if (ei >= 0)
      buddy::bus().publish("face.emotion", (*faces)[ei].name);
    else if (cJSON_IsString(emotion))
      ESP_LOGW(TAG, "brain returned an unknown emotion: %.32s",
               emotion->valuestring);
    if (cJSON_IsString(utterance)) {
      ESP_LOGI(TAG, "buddy says: %.120s", utterance->valuestring);
      buddy::bus().publish("speech.say", utterance->valuestring);
    }
    // What ends the thinking spin is a face.emotion whose expression RESOLVES to
    // a mood: led_ring adopts it, but only calls select_mood for a mood the pack
    // actually defines. An expression with no mood, or one naming a mood this
    // pack dropped, changes nothing on the ring -- so the spin would run on.
    // Signal rest in exactly those cases; a resolvable mood must NOT also get
    // brain.idle, or the resting mood would overwrite the reply's own.
    bool ends_spin = false;
    if (ei >= 0) {
      const buddy::Emotion& e = (*faces)[ei];
      ends_spin = !e.mood.empty() && buddy::mood_index(e.mood.c_str()) >= 0;
    }
    if (!ends_spin) buddy::bus().publish("brain.idle");
    // JSON with neither a face nor words is not a reply either. After the idle,
    // so a reflex's own mood is what stays.
    if (ei < 0 && !cJSON_IsString(utterance))
      buddy::bus().publish("brain.error", buddy::brain_error::kBadReply);
    cJSON_Delete(j);
  });

  // speech.say is "these exact words come out", through every channel the
  // buddy has, or the ones of voice.answers: the screen here, and the speaker in voice. face.say stays what
  // it always was — screen only, which is what buddy.hint() publishes.
  buddy::bus().subscribe("speech.say", [](const buddy::Event &ev) {
    buddy::bus().publish("face.say", ev.payload);
  });

  buddy::bus().subscribe("speech.line", say_line);

  // Before the senses, which say that somebody is here.
  buddy::timers_start(timer_over);

  // Senses.
  buddy::bus().publish("boot.status", "waking senses");
  buddy::touch_start(CONFIG_BUDDY_PIN_TOUCH);
#if CONFIG_BUDDY_RC522_ENABLED
  buddy::nfc_start({.sck = CONFIG_BUDDY_RC522_SCK,
                    .miso = CONFIG_BUDDY_RC522_MISO,
                    .mosi = CONFIG_BUDDY_RC522_MOSI,
                    .cs = CONFIG_BUDDY_RC522_CS,
                    .rst = CONFIG_BUDDY_RC522_RST});
#endif

  // Network layer — optional by design ("never brick"). This is the slow part:
  // up to 15 s waiting for an address.
  buddy::bus().publish("boot.status", "conectando wifi");
  // Without NVS esp_wifi_init fails, and without wifi_start there is no TCP/IP
  // stack for the web server to stand on.
  bool online = false;
  if (nvs == ESP_OK) {
    online = buddy::wifi_start(CONFIG_BUDDY_WIFI_SSID, CONFIG_BUDDY_WIFI_PASS);
    // Outside "did we join" on purpose: the provisioning portal is FOR the
    // buddy that could not, and it can open long after boot.
    buddy::webui_start();
  }

  // Same for the brain. It used to get an empty key when the join was slow, so
  // the buddy stayed brainless after the network came back. Offline, it answers
  // every ask with brain.error "offline" instead of swallowing it.
  buddy::bus().publish("boot.status", online ? "waking brain" : "offline");
  buddy::brain_start({
      .access = [] {
        const buddy::Config config = buddy::config_get();
        return buddy::BrainAccess{config.brain_api_key, config.brain_model};
      },
      .character = [] {
        const std::string character = buddy::pack_system_prompt();
        return character.empty() ? std::string(kBuiltInCharacter) : character;
      },
      .faces = face_names,
      .online = buddy::wifi_online,
      .action_names = buddy::actions_names,
      .action_prompt = buddy::actions_prompt,
      .act = buddy::actions_run,
      .answered = buddy::notes_answered,
  });

#if CONFIG_BUDDY_VOICE_ENABLED
  // After the brain, which has to be there for the first thing it hears.
  buddy::voice_start({
      .pins = {.bclk = CONFIG_BUDDY_VOICE_BCLK,
               .ws = CONFIG_BUDDY_VOICE_WS,
               .din = CONFIG_BUDDY_VOICE_DIN,
               .dout = CONFIG_BUDDY_VOICE_DOUT,
               .amp_sd = CONFIG_BUDDY_VOICE_AMP_SD,
               .ptt = CONFIG_BUDDY_VOICE_PTT},
      .hearing = [] { return speech_access(&buddy::Config::stt); },
      .speaking = [] { return speech_access(&buddy::Config::tts); },
      .online = buddy::wifi_online,
      .ask = [](const std::string& text) {
        s_voice_asked = 0;
        s_voice_asked_us = esp_timer_get_time();
        buddy::brain_ask_owner(text, &s_voice_asked);   // it publishes its own errors
      },
      .goes_on = goes_on,
      .cues = [] { return buddy::config_get().voice_cues; },
      .aloud = [] { return buddy::config_get().voice_answers != "text"; },
      .unsaid = buddy::face_unsaid,
      .level = buddy::face_hearing,
      .voice_on = buddy::face_voice,
      .voice_level = buddy::face_voice_level,
  });
#endif

  buddy::bus().publish("face.emotion", "neutral");
  // No led.mood here: face.emotion "neutral" makes the ring adopt the neutral
  // expression's own mood (the pack's, or the built-in "calm"), which led_start()
  // already seeded. A hard-coded "calm" would override the pack's choice.
  // Tells the face to glitch out of the splash and become a creature.
  buddy::bus().publish("boot.ready");
  // Last: the ones from while it was off need the face, and the voice.
  buddy::reminders_start(reminder_over, buddy::face_notice_drop);
  const std::string failed = buddy::pack_failed();
  if (!failed.empty()) buddy::bus().publish("pack.failed", failed);
  ESP_LOGI(TAG, "desktop buddy is alive");
}
