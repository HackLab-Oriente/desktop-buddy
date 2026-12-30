#pragma once
// What the owner sets on this buddy: docs/config-api.md. Kept in NVS and never
// under /flash, where a pack could read it.
//
// The network is checked here but kept by the wifi driver, which has its own
// place in NVS; wifi_save() and wifi_try() in net.h save it.
//
// Emits: config.changed (the names of the sections, never their values)

#include <cstddef>
#include <optional>
#include <string>

namespace buddy {

constexpr size_t kMaxPassword = 64;   // auth_password, in bytes

struct Config {
  std::string device_name;     // http://<name>.local/
  std::string brain_model;
  std::string brain_api_key;   // write-only: never in a reply, a log or an event
  std::string auth_mode;       // none, pin or password; ask access_mode() instead
  std::string auth_password;   // write-only too
  std::string pack_active;     // the directory under /flash/packs
  std::string stt;             // who turns voice into text: elevenlabs or openai
  std::string tts;             // who turns text into voice, from the same list
  // By provider and not by use, so that changing who speaks never sends one the
  // key of the other. Both keys are write-only.
  std::string elevenlabs_key;
  std::string elevenlabs_voice;
  std::string openai_key;
  std::string openai_voice;
  std::string follow_up;       // listen again after an answer: always, question or off
  std::string voice_cues;      // how that sounds when it begins and ends: drop, marimba, bubbles, console or off
  std::string voice_answers;   // both, voice (no words on the screen) or text (no sound)
  std::string clock_zone;      // "America/Bogota", for the page; empty: never chosen
  std::string clock_tz;        // the same as a POSIX rule, "<-05>5"
  std::string clock_format;    // 24 or 12
  std::string clock_show;      // idle, asked or never
  std::string clock_style;     // line, stack (the hour over the minutes), or one of lab_clocks.h
  std::string home_address;    // http://192.168.1.20:8123; empty: no Home Assistant
  std::string home_key;        // write-only
  std::string home_language;   // of the orders: es or en
  std::string home_names;      // what things are called there, in the owner's words, for Claude
};

struct NetworkChange {
  std::string ssid;
  std::string psk;   // empty: an open network
};

// What a request asks to change. Absent means "leave it"; empty, in those kept
// here, means "back to the factory value".
struct ConfigChange {
  std::optional<std::string> device_name;
  std::optional<std::string> brain_model;
  std::optional<std::string> brain_api_key;
  std::optional<std::string> auth_mode;
  std::optional<std::string> auth_password;
  std::optional<std::string> pack_active;   // not from a request: pack.h decides
  std::optional<std::string> stt;
  std::optional<std::string> tts;
  std::optional<std::string> elevenlabs_key;
  std::optional<std::string> elevenlabs_voice;
  std::optional<std::string> openai_key;
  std::optional<std::string> openai_voice;
  std::optional<std::string> follow_up;
  std::optional<std::string> voice_cues;
  std::optional<std::string> voice_answers;
  std::optional<std::string> clock_zone;
  std::optional<std::string> clock_tz;
  std::optional<std::string> clock_format;
  std::optional<std::string> clock_show;
  std::optional<std::string> clock_style;
  std::optional<std::string> home_address;   // another one takes the saved key away
  std::optional<std::string> home_key;
  std::optional<std::string> home_language;
  std::optional<std::string> home_names;
  std::optional<NetworkChange> wifi;
};

// Null when the network can be saved, or the name of the field that is wrong. A
// password the driver refuses would be found out only after the network that
// worked was gone.
const char* network_error(const NetworkChange& net);

// Checks the whole request before anything is applied. On failure returns
// false and leaves in `field` the name of what is wrong. Never its value:
// that text goes back to a browser, and the field may be the key. After
// config_start: "a password" is only a mode for a buddy that has one.
bool config_parse(const char* json, size_t len, ConfigChange* out, std::string* field);

// Once, after nvs_flash_init and before anyone asks. `factory` is what applies
// where the owner has not set anything.
void config_start(const Config& factory);

// The values in force. A copy, safe from any task.
Config config_get();

// Saves everything but the network, and announces the sections whose values are
// now different. A change of `auth` sends every browser out, access_revoke().
// Returns false if NVS failed; what was saved before that stays.
bool config_apply(const ConfigChange& change);

}  // namespace buddy
