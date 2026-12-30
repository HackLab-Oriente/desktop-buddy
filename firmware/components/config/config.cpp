#include "config.h"

#include <cctype>
#include <cstring>
#include <mutex>
#include <string_view>

#include "access.h"
#include "bus.h"
#include "cJSON.h"
#include "esp_log.h"
#include "nvs.h"
#include "utf8.h"

static const char* TAG = "config";

namespace buddy {
namespace {

// Keys are 15 characters at most, so they are not the names in the JSON. The
// table is in docs/config-api.md.
constexpr char kNamespace[] = "buddy";
struct Stored {
  const char* key;
  const char* section;
  std::string Config::*value;
  std::optional<std::string> ConfigChange::*change;
};
constexpr Stored kStored[] = {
    {"dev.name", "device", &Config::device_name, &ConfigChange::device_name},
    {"brain.model", "brain", &Config::brain_model, &ConfigChange::brain_model},
    {"brain.key", "brain", &Config::brain_api_key, &ConfigChange::brain_api_key},
    {"auth.mode", "auth", &Config::auth_mode, &ConfigChange::auth_mode},
    {"auth.pass", "auth", &Config::auth_password, &ConfigChange::auth_password},
    {"pack.active", "pack", &Config::pack_active, &ConfigChange::pack_active},
    {"voice.stt", "voice", &Config::stt, &ConfigChange::stt},
    {"voice.tts", "voice", &Config::tts, &ConfigChange::tts},
    {"eleven.key", "voice", &Config::elevenlabs_key, &ConfigChange::elevenlabs_key},
    {"eleven.voice", "voice", &Config::elevenlabs_voice, &ConfigChange::elevenlabs_voice},
    {"openai.key", "voice", &Config::openai_key, &ConfigChange::openai_key},
    {"openai.voice", "voice", &Config::openai_voice, &ConfigChange::openai_voice},
    {"voice.follow", "voice", &Config::follow_up, &ConfigChange::follow_up},
    {"voice.cues", "voice", &Config::voice_cues, &ConfigChange::voice_cues},
    {"voice.answers", "voice", &Config::voice_answers, &ConfigChange::voice_answers},
    {"clock.zone", "clock", &Config::clock_zone, &ConfigChange::clock_zone},
    {"clock.tz", "clock", &Config::clock_tz, &ConfigChange::clock_tz},
    {"clock.format", "clock", &Config::clock_format, &ConfigChange::clock_format},
    {"clock.show", "clock", &Config::clock_show, &ConfigChange::clock_show},
    {"clock.style", "clock", &Config::clock_style, &ConfigChange::clock_style},
    // The key first: if the flash fails in between, the old one must not be left with a
    // new address.
    {"home.key", "home", &Config::home_key, &ConfigChange::home_key},
    {"home.addr", "home", &Config::home_address, &ConfigChange::home_address},
    {"home.lang", "home", &Config::home_language, &ConfigChange::home_language},
    {"home.names", "home", &Config::home_names, &ConfigChange::home_names},
};

std::mutex s_mu;
Config s_factory;
Config s_now;

bool printable(const std::string& s) {
  for (const char c : s)
    if (c < 0x20 || c > 0x7e) return false;
  return true;
}

// The key goes into an HTTP header, where a line break starts another one.
bool api_key_ok(const std::string& s) {
  return s.size() <= 256 && printable(s) && s.find(' ') == std::string::npos;
}

bool model_ok(const std::string& s) {
  if (s.size() > 64) return false;
  for (const char c : s)
    if (!isalnum(static_cast<unsigned char>(c)) && !strchr("-._:", c)) return false;
  return true;
}

bool provider_ok(const std::string& s) {
  return s.empty() || s == "elevenlabs" || s == "openai";
}

bool follow_up_ok(const std::string& s) {
  return s.empty() || s == "always" || s == "question" || s == "off";
}

// The ones of chirp.h in voice, and none.
bool cues_ok(const std::string& s) {
  return s.empty() || s == "drop" || s == "marimba" || s == "bubbles" || s == "console" || s == "off";
}

bool answers_ok(const std::string& s) {
  return s.empty() || s == "both" || s == "voice" || s == "text";
}

// It goes into a URL, and back to anyone on the network: not a key pasted in the wrong field.
bool voice_ok(const std::string& s) {
  if (s.size() > 64 || s.compare(0, 3, "sk_") == 0 || s.compare(0, 3, "sk-") == 0) return false;
  for (const char c : s)
    if (!isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_') return false;
  return true;
}

// A DNS label, because it is one: <name>.local
bool name_ok(const std::string& s) {
  if (s.size() > 32) return false;
  for (const char c : s)
    if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9') && c != '-') return false;
  return s.empty() || (s.front() != '-' && s.back() != '-');
}

bool mode_ok(const std::string& s) {
  return s.empty() || s == "none" || s == "pin" || s == "password";
}

// In bytes, and accents are fine: nobody but this buddy reads it.
bool password_ok(const std::string& s) {
  return s.empty() || (s.size() >= 8 && s.size() <= kMaxPassword);
}

bool zone_ok(const std::string& s) {
  if (s.size() > 48) return false;
  for (const char c : s)
    if (!isalnum(static_cast<unsigned char>(c)) && !strchr("/_+-", c)) return false;
  return true;
}

// Only its letters: a rule that makes no sense is UTC for the C library.
bool tz_ok(const std::string& s) {
  if (s.size() > 64) return false;
  for (const char c : s)
    if (!isalnum(static_cast<unsigned char>(c)) && !strchr("<>+-,./:", c)) return false;
  return true;
}

bool format_ok(const std::string& s) { return s.empty() || s == "24" || s == "12"; }

bool show_ok(const std::string& s) {
  return s.empty() || s == "idle" || s == "asked" || s == "never";
}

bool style_ok(const std::string& s) {
  if (s.empty()) return true;
  for (const char* style : {"line", "stack", "board", "scope", "terminal", "segments", "binary", "gauge", "island",
                            "county", "mosaic", "outbreak"})
    if (s == style) return true;
  return false;
}

// Four decimal numbers of a private network. Not for inet_aton, which reads "010" as 8.
bool private_ip(std::string_view host) {
  int part[4];
  for (int i = 0; i < 4; i++) {
    const size_t len = i < 3 ? host.find('.') : host.size();
    if (len == host.npos || len == 0 || len > 3 || (len > 1 && host[0] == '0')) return false;
    part[i] = 0;
    for (const char c : host.substr(0, len)) {
      if (c < '0' || c > '9') return false;
      part[i] = part[i] * 10 + (c - '0');
    }
    if (part[i] > 255) return false;
    host.remove_prefix(i < 3 ? len + 1 : len);
  }
  return part[0] == 10 || (part[0] == 172 && part[1] >= 16 && part[1] <= 31) ||
         (part[0] == 192 && part[1] == 168);
}

// A name that only a home network has: one word, or under one of these.
bool local_name(std::string_view host) {
  for (const char c : host)
    if (!isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '.') return false;
  const size_t dot = host.rfind('.');
  const std::string_view last = dot == host.npos ? host : host.substr(dot + 1);
  // A number would be an address written another way.
  if (host.empty() || host.front() == '.' || last.empty() || !isalpha(static_cast<unsigned char>(last[0])))
    return false;
  if (dot == host.npos) return true;
  for (const std::string_view end : {".local", ".lan", ".home", ".internal", ".home.arpa"})
    if (host.size() > end.size() && host.substr(host.size() - end.size()) == end) return true;
  return false;
}

// Its key goes there in clear, so it has to be near, and nothing goes after the port.
bool home_address_ok(const std::string& s) {
  if (s.empty()) return true;
  constexpr std::string_view kScheme = "http://";
  if (s.size() > 80 || s.compare(0, kScheme.size(), kScheme) != 0) return false;
  std::string_view host = std::string_view(s).substr(kScheme.size());
  const size_t colon = host.find(':');
  if (colon != host.npos) {
    const std::string_view port = host.substr(colon + 1);
    if (port.empty() || port.size() > 5) return false;
    int n = 0;
    for (const char c : port) {
      if (c < '0' || c > '9') return false;
      n = n * 10 + (c - '0');
    }
    if (n == 0 || n > 65535) return false;
    host = host.substr(0, colon);
  }
  return private_ip(host) || local_name(host);
}

// It goes to Claude with every question of the owner's.
bool names_ok(const std::string& s) { return s.empty() || plain_line(s, 400); }

bool language_ok(const std::string& s) { return s.empty() || s == "es" || s == "en"; }

struct Reader {
  ConfigChange change;
  std::string field;   // the first one that is wrong

  bool fail(const char* name) {
    field = name;
    return false;
  }

  bool text(const cJSON* item, const char* name, bool (*ok)(const std::string&), std::string* out) {
    if (!cJSON_IsString(item)) return fail(name);
    *out = item->valuestring;
    return ok(*out) || fail(name);
  }

  bool text(const cJSON* item, const char* name, bool (*ok)(const std::string&),
            std::optional<std::string>* out) {
    out->emplace();
    return text(item, name, ok, &**out);
  }

  bool brain(const cJSON* section) {
    if (!cJSON_IsObject(section)) return fail("brain");
    const cJSON* item;
    cJSON_ArrayForEach(item, section) {
      const std::string key = item->string;
      if (key == "provider") {
        if (!cJSON_IsString(item) || strcmp(item->valuestring, "anthropic") != 0)
          return fail("brain.provider");
      } else if (key == "model") {
        if (!text(item, "brain.model", model_ok, &change.brain_model)) return false;
      } else if (key == "api_key") {
        if (!text(item, "brain.api_key", api_key_ok, &change.brain_api_key)) return false;
      } else {
        return fail("brain");
      }
    }
    return true;
  }

  bool wifi(const cJSON* section) {
    if (!cJSON_IsObject(section)) return fail("wifi");
    const auto any = [](const std::string&) { return true; };   // network_error decides
    change.wifi.emplace();
    bool has_psk = false;
    const cJSON* item;
    cJSON_ArrayForEach(item, section) {
      const std::string key = item->string;
      if (key == "ssid") {
        if (!text(item, "wifi.ssid", any, &change.wifi->ssid)) return false;
      } else if (key == "psk") {
        has_psk = true;
        if (!text(item, "wifi.psk", any, &change.wifi->psk)) return false;
      } else {
        return fail("wifi");
      }
    }
    if (const char* wrong = network_error(*change.wifi)) return fail(wrong);
    // Both or neither: a missing password must not turn into "open network".
    return has_psk || fail("wifi.psk");
  }

  bool device(const cJSON* section) {
    if (!cJSON_IsObject(section)) return fail("device");
    const cJSON* item;
    cJSON_ArrayForEach(item, section) {
      if (strcmp(item->string, "name") != 0) return fail("device");
      if (!text(item, "device.name", name_ok, &change.device_name)) return false;
    }
    return true;
  }

  bool speech_provider(const cJSON* section, const char* key_name, const char* voice_name,
                       const char* section_name, std::optional<std::string>* api_key,
                       std::optional<std::string>* voice) {
    if (!cJSON_IsObject(section)) return fail(section_name);
    const cJSON* item;
    cJSON_ArrayForEach(item, section) {
      if (strcmp(item->string, "api_key") == 0) {
        if (!text(item, key_name, api_key_ok, api_key)) return false;
      } else if (strcmp(item->string, "voice") == 0) {
        if (!text(item, voice_name, voice_ok, voice)) return false;
      } else {
        return fail(section_name);
      }
    }
    return true;
  }

  bool voice(const cJSON* section) {
    if (!cJSON_IsObject(section)) return fail("voice");
    const cJSON* item;
    cJSON_ArrayForEach(item, section) {
      const std::string key = item->string;
      if (key == "stt") {
        if (!text(item, "voice.stt", provider_ok, &change.stt)) return false;
      } else if (key == "tts") {
        if (!text(item, "voice.tts", provider_ok, &change.tts)) return false;
      } else if (key == "follow_up") {
        if (!text(item, "voice.follow_up", follow_up_ok, &change.follow_up)) return false;
      } else if (key == "cues") {
        if (!text(item, "voice.cues", cues_ok, &change.voice_cues)) return false;
      } else if (key == "answers") {
        if (!text(item, "voice.answers", answers_ok, &change.voice_answers)) return false;
      } else if (key == "elevenlabs") {
        if (!speech_provider(item, "voice.elevenlabs.api_key", "voice.elevenlabs.voice",
                             "voice.elevenlabs", &change.elevenlabs_key, &change.elevenlabs_voice))
          return false;
      } else if (key == "openai") {
        if (!speech_provider(item, "voice.openai.api_key", "voice.openai.voice", "voice.openai",
                             &change.openai_key, &change.openai_voice))
          return false;
      } else {
        return fail("voice");
      }
    }
    return true;
  }

  bool clock(const cJSON* section) {
    if (!cJSON_IsObject(section)) return fail("clock");
    const cJSON* item;
    cJSON_ArrayForEach(item, section) {
      const std::string key = item->string;
      if (key == "zone") {
        if (!text(item, "clock.zone", zone_ok, &change.clock_zone)) return false;
      } else if (key == "tz") {
        if (!text(item, "clock.tz", tz_ok, &change.clock_tz)) return false;
      } else if (key == "format") {
        if (!text(item, "clock.format", format_ok, &change.clock_format)) return false;
      } else if (key == "show") {
        if (!text(item, "clock.show", show_ok, &change.clock_show)) return false;
      } else if (key == "style") {
        if (!text(item, "clock.style", style_ok, &change.clock_style)) return false;
      } else {
        return fail("clock");
      }
    }
    // One without the other is a page that names a zone the buddy is not in.
    const bool both = change.clock_zone.has_value() == change.clock_tz.has_value() &&
                      change.clock_zone.value_or("").empty() == change.clock_tz.value_or("").empty();
    return both || fail("clock.tz");
  }

  [[gnu::noinline]] bool home(const cJSON* section) {
    if (!cJSON_IsObject(section)) return fail("home");
    const cJSON* item;
    cJSON_ArrayForEach(item, section) {
      const std::string key = item->string;
      if (key == "address") {
        if (!text(item, "home.address", home_address_ok, &change.home_address)) return false;
      } else if (key == "api_key") {
        if (!text(item, "home.api_key", api_key_ok, &change.home_key)) return false;
      } else if (key == "language") {
        if (!text(item, "home.language", language_ok, &change.home_language)) return false;
      } else if (key == "names") {
        if (!text(item, "home.names", names_ok, &change.home_names)) return false;
      } else {
        return fail("home");
      }
    }
    // Or anyone who can change the address could have the key sent to them.
    if (change.home_address && !change.home_key && *change.home_address != config_get().home_address)
      change.home_key = "";
    return true;
  }

  // Not inline: its copy of the settings would be on the stack while cJSON
  // recurses, and httpd's has little to spare.
  [[gnu::noinline]] bool auth(const cJSON* section) {
    if (!cJSON_IsObject(section)) return fail("auth");
    const cJSON* item;
    cJSON_ArrayForEach(item, section) {
      const std::string key = item->string;
      if (key == "mode") {
        if (!text(item, "auth.mode", mode_ok, &change.auth_mode)) return false;
      } else if (key == "password") {
        if (!text(item, "auth.password", password_ok, &change.auth_password)) return false;
      } else {
        return fail("auth");
      }
    }
    // Whichever half is missing is the one already here.
    const Config now = config_get();
    const std::string& mode = change.auth_mode ? *change.auth_mode : now.auth_mode;
    const std::string& password = change.auth_password ? *change.auth_password : now.auth_password;
    return mode != "password" || !password.empty() || fail("auth.password");
  }

  bool root(const cJSON* json) {
    if (!cJSON_IsObject(json)) return fail("json");
    const cJSON* item;
    cJSON_ArrayForEach(item, json) {
      const std::string key = item->string;
      if (key == "schema") {
        if (!cJSON_IsNumber(item) || item->valuedouble != 1) return fail("schema");
      } else if (key == "device") {
        if (!device(item)) return false;
      } else if (key == "brain") {
        if (!brain(item)) return false;
      } else if (key == "wifi") {
        if (!wifi(item)) return false;
      } else if (key == "auth") {
        if (!auth(item)) return false;
      } else if (key == "voice") {
        if (!voice(item)) return false;
      } else if (key == "clock") {
        if (!clock(item)) return false;
      } else if (key == "home") {
        if (!home(item)) return false;
      } else {
        // Said and not ignored, or a typo looks like a change that was saved.
        return fail("json");
      }
    }
    return true;
  }
};

std::string read_text(nvs_handle_t h, const char* key) {
  size_t len = 0;   // counts the final NUL
  if (nvs_get_str(h, key, nullptr, &len) != ESP_OK || len < 2) return "";
  std::string out(len, '\0');
  if (nvs_get_str(h, key, out.data(), &len) != ESP_OK) return "";
  out.resize(len - 1);
  return out;
}

Config load() {
  Config out = s_factory;
  nvs_handle_t h;
  if (nvs_open(kNamespace, NVS_READONLY, &h) != ESP_OK) return out;   // nothing saved yet
  for (const Stored& s : kStored) {
    const std::string saved = read_text(h, s.key);
    if (!saved.empty()) out.*s.value = saved;
  }
  nvs_close(h);
  return out;
}

esp_err_t save(const ConfigChange& change) {
  nvs_handle_t h;
  esp_err_t err = nvs_open(kNamespace, NVS_READWRITE, &h);
  if (err != ESP_OK) return err;
  for (const Stored& s : kStored) {
    const std::optional<std::string>& value = change.*s.change;
    if (!value || err != ESP_OK) continue;
    if (value->empty()) {
      err = nvs_erase_key(h, s.key);
      if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
    } else {
      err = nvs_set_str(h, s.key, value->c_str());
    }
  }
  if (err == ESP_OK) err = nvs_commit(h);
  nvs_close(h);
  return err;
}

// cJSON recurses before anyone looks at the keys, and httpd's stack has under
// 1 KB to spare. Nothing here goes deeper than {"voice":{"openai":{"voice":...}}}.
bool too_deep(std::string_view body) {
  constexpr int kMaxDepth = 3;
  int depth = 0;
  bool in_string = false;
  for (size_t i = 0; i < body.size(); i++) {
    const char c = body[i];
    if (in_string) {
      if (c == '\\') i++;
      else if (c == '"') in_string = false;
    } else if (c == '"') {
      in_string = true;
    } else if (c == '{' || c == '[') {
      if (++depth > kMaxDepth) return true;
    } else if (c == '}' || c == ']') {
      depth--;
    }
  }
  return false;
}

}  // namespace

const char* network_error(const NetworkChange& net) {
  if (net.ssid.empty() || net.ssid.size() > 32) return "wifi.ssid";
  if (!net.psk.empty() && (net.psk.size() < 8 || net.psk.size() > 63)) return "wifi.psk";
  return nullptr;
}

bool config_parse(const char* json, size_t len, ConfigChange* out, std::string* field) {
  Reader reader;
  // cJSON hands out C strings, so a NUL would cut a value short without a word:
  // a password could arrive empty, which means "open network".
  const std::string_view body(json, len);
  const bool has_nul = body.find('\0') != body.npos || body.find("\\u0000") != body.npos;
  const char* end = json;
  cJSON* root = has_nul || too_deep(body) ? nullptr : cJSON_ParseWithLengthOpts(json, len, &end, false);
  while (end < json + len && isspace(static_cast<unsigned char>(*end))) end++;
  const bool ok = end == json + len ? reader.root(root) : reader.fail("json");
  cJSON_Delete(root);
  if (ok) *out = std::move(reader.change);
  else *field = reader.field;
  return ok;
}

void config_start(const Config& factory) {
  std::lock_guard<std::mutex> lock(s_mu);
  s_factory = factory;
  s_now = load();
}

Config config_get() {
  std::lock_guard<std::mutex> lock(s_mu);
  return s_now;
}

bool config_apply(const ConfigChange& change) {
  std::string changed;
  esp_err_t err;
  {
    std::lock_guard<std::mutex> lock(s_mu);
    err = save(change);
    // Read back, so that what is in force is what the next boot will find.
    Config now = load();
    const char* last = "";
    for (const Stored& s : kStored) {
      if (now.*s.value == s_now.*s.value || strcmp(last, s.section) == 0) continue;
      if (!changed.empty()) changed += ',';
      changed += last = s.section;
    }
    s_now = std::move(now);
  }
  // Saved or not: half of it may have been.
  if (change.auth_mode || change.auth_password) access_revoke();
  if (err != ESP_OK) ESP_LOGE(TAG, "not saved: %s", esp_err_to_name(err));
  if (!changed.empty()) bus().publish("config.changed", changed);
  return err == ESP_OK;
}

}  // namespace buddy
