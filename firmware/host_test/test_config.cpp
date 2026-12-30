// The settings: what is refused, what is said about it, and what survives a
// restart. The text comes from anyone on the network, and part of it is a key.
#include <cstdio>
#include <string>

#include "access.h"
#include "bus.h"
#include "../components/voice/chirp.h"
#include "config.h"
#include "host_header.h"
#include "nvs.h"

std::map<std::string, std::string> g_nvs;
int g_nvs_writes_left = 1000;
int64_t esp_timer_get_time() { return 0; }

namespace {
using namespace buddy;

int failed = 0;
void check(bool ok, const std::string& what) {
  printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
  if (!ok) failed++;
}

const Config kFactory = {"buddy-a3f2", "claude-haiku-5-5", "", "pin", "", "zero",
                         "elevenlabs", "elevenlabs", "", "voz1", "", "marin", "question", "console", "both",
                         "", "", "24", "idle", "line", "", "", "es", ""};

ConfigChange parsed(const std::string& json) {
  ConfigChange change;
  std::string field;
  if (!config_parse(json.data(), json.size(), &change, &field)) check(false, "accepted: " + json);
  return change;
}

void refused(const std::string& json, const std::string& expected) {
  ConfigChange change;
  std::string field;
  const bool ok = config_parse(json.data(), json.size(), &change, &field);
  check(!ok && field == expected, expected + " <- " + json.substr(0, 60));
  check(!change.brain_api_key && !change.wifi && !change.auth_mode && !change.auth_password &&
            !change.elevenlabs_key && !change.openai_key && !change.home_address && !change.home_key, "and nothing of it is kept");
}

// What the bus says about it.
std::string g_event;
std::string applied(const std::string& json, bool saved = true) {
  g_event.clear();
  check(config_apply(parsed(json)) == saved, (saved ? "saved " : "not saved ") + json);
  bus().pump();
  return g_event;
}

}  // namespace

int main() {
  bus().subscribe("config.changed", [](const Event& ev) { g_event += ev.payload; });
  config_start(kFactory);
  check(config_get().device_name == "buddy-a3f2" && config_get().brain_api_key.empty(), "factory values");

  check(applied(R"({"schema":1,"brain":{"provider":"anthropic","api_key":"sk-ant-1"}})") == "brain", "one section");
  check(applied(R"({"brain":{"api_key":"sk-ant-1"}})").empty(), "the same key is no change");
  check(applied(R"({"brain":{"model":"m-2","api_key":"sk-ant-2"},"device":{"name":"pepe"}})") == "device,brain",
        "two sections, each once");
  check(applied(R"({"wifi":{"ssid":"casa","psk":"12345678"}})").empty(), "the network is not kept here");
  check(applied("{}").empty(), "nothing asked");

  config_start(kFactory);
  check(config_get().brain_api_key == "sk-ant-2" && config_get().brain_model == "m-2" &&
            config_get().device_name == "pepe",
        "survives a restart");
  check(applied(R"({"brain":{"model":"","api_key":""}})") == "brain" &&
            config_get().brain_model == "claude-haiku-5-5" && config_get().brain_api_key.empty() &&
            g_nvs.count("brain.key") == 0,
        "empty goes back to the factory value, and erases the key");
  check(applied(R"({"brain":{"api_key":""}})").empty(), "erasing it twice");

  // Half of it is saved: what is in force is what the next boot will find.
  g_nvs_writes_left = 1;
  check(applied(R"({"device":{"name":"ana"},"brain":{"api_key":"sk-ant-3"}})", false) == "device" && config_get().device_name == "ana" && config_get().brain_api_key.empty(),
        "flash fails half way");
  g_nvs_writes_left = 1000;

  const ConfigChange wifi = parsed(R"({"wifi":{"ssid":"Casa ñ","psk":""}})");
  check(wifi.wifi && wifi.wifi->ssid == "Casa ñ" && wifi.wifi->psk.empty(), "open network, said so");

  const std::string secret = "sk-ant-secreto";
  refused("", "json");
  refused("[]", "json");
  refused("{\"brain\":", "json");
  refused(R"({"brian":{}})", "json");
  refused(R"({"schema":2})", "schema");
  refused(R"({"brain":[]})", "brain");
  refused(R"({"brain":{"apikey":")" + secret + "\"}}", "brain");
  refused(R"({"brain":{"provider":"opanai"}})", "brain.provider");
  refused(R"({"brain":{"api_key":true}})", "brain.api_key");
  refused(R"({"brain":{"api_key":")" + secret + "\\r\\nx-evil: 1\"}}", "brain.api_key");
  refused(R"({"brain":{"api_key":")" + secret + " \"}}", "brain.api_key");
  refused(R"({"brain":{"api_key":")" + std::string(257, 'k') + "\"}}", "brain.api_key");
  refused(R"({"brain":{"model":"a b"}})", "brain.model");
  refused(R"({"brain":{"api_key":"sk-ant-9"},"wifi":{"ssid":"x"}})", "wifi.psk");
  refused(R"({"wifi":{"psk":"12345678"}})", "wifi.ssid");
  refused(R"({"wifi":{"ssid":"","psk":"12345678"}})", "wifi.ssid");
  refused(R"({"wifi":{"ssid":")" + std::string(33, 's') + R"(","psk":"12345678"}})", "wifi.ssid");
  refused(R"({"wifi":{"ssid":"x","psk":"1234567"}})", "wifi.psk");
  refused(R"({"wifi":{"ssid":"x","psk":")" + std::string(64, 'p') + "\"}}", "wifi.psk");
  // cJSON stops at the NUL: this password was accepted as an open network.
  refused(R"({"wifi":{"ssid":"casa","psk":"\u0000secreta123"}})", "json");
  refused(std::string("{\"wifi\":{\"ssid\":\"casa\",\"psk\":\"\0secreta\"}}", 39), "json");
  refused(R"({"brain":{"api_key":"sk-\u0000x"}})", "json");
  refused(R"({"brain":{"api_key":"k"}}garbage)", "json");
  // Within cJSON's own limit of 20, and too much for httpd's 4 KB stack.
  refused("{\"a\":" + std::string(19, '[') + "1.5" + std::string(19, ']') + "}", "json");
  refused("{\"\\\"\":" + std::string(19, '['), "json");
  refused(R"({"brain":{"api_key":{}}})", "brain.api_key");
  check(parsed(R"({"wifi":{"ssid":"[[[[\"{{{{","psk":""}})").wifi->ssid == "[[[[\"{{{{", "brackets in a name are not depth");
  check(parsed("{\"brain\":{\"api_key\":\"k\"}} \r\n").brain_api_key == "k", "a line break after it is fine");

  check(applied(R"({"voice":{"stt":"openai","elevenlabs":{"api_key":"el-1"},"openai":{"api_key":"oa-1","voice":"cedar"}}})") ==
                "voice" &&
            config_get().stt == "openai" && config_get().tts == "elevenlabs" &&
            config_get().elevenlabs_key == "el-1" && config_get().openai_key == "oa-1" &&
            config_get().openai_voice == "cedar" && config_get().elevenlabs_voice == "voz1",
        "each provider keeps its own key and voice");
  config_start(kFactory);
  check(config_get().stt == "openai" && config_get().openai_key == "oa-1", "and they survive a restart");
  refused(R"({"voice":{"stt":"opanai"}})", "voice.stt");
  refused(R"({"voice":{"tts":1}})", "voice.tts");
  refused(R"({"voice":{"follow_up":"yes"}})", "voice.follow_up");
  refused(R"({"voice":{"cues":"loud"}})", "voice.cues");
  check(applied(R"({"voice":{"cues":"off"}})") == "voice" && config_get().voice_cues == "off", "cues off");
  check(applied(R"({"voice":{"cues":""}})") == "voice" && config_get().voice_cues == "console", "cues of the factory");
  for (const Cue& cue : kCues)
    check(applied(std::string(R"({"voice":{"cues":")") + cue.name + "\"}}") == "voice" &&
              config_get().voice_cues == cue.name, std::string("cues ") + cue.name);
  check(applied(R"({"voice":{"follow_up":"always"}})") == "voice" && config_get().follow_up == "always",
        "listening again after an answer");
  check(applied(R"({"voice":{"follow_up":""}})") == "voice" && config_get().follow_up != "always",
        "and back to the factory value");
  refused(R"({"voice":{"answers":"sound"}})", "voice.answers");
  check(applied(R"({"voice":{"answers":"text"}})") == "voice" && config_get().voice_answers == "text", "only words");
  refused(R"({"voice":{"api_key":")" + secret + "\"}}", "voice");
  refused(R"({"voice":{"openai":")" + secret + "\"}}", "voice.openai");
  refused(R"({"voice":{"openai":{"key":")" + secret + "\"}}}", "voice.openai");
  refused(R"({"voice":{"elevenlabs":{"api_key":")" + secret + "\\r\\nx: 1\"}}}", "voice.elevenlabs.api_key");
  // It goes into the URL.
  refused(R"({"voice":{"elevenlabs":{"voice":"../../user"}}})", "voice.elevenlabs.voice");
  refused(R"({"voice":{"elevenlabs":{"voice":"sk_0123"}}})", "voice.elevenlabs.voice");
  refused(R"({"voice":{"openai":{"voice":"a b"}}})", "voice.openai.voice");

  // The portal asks this too, with a form instead of JSON.
  check(!network_error({"Casa ñ", ""}) && !network_error({"casa", "12345678"}) &&
            !network_error({"casa", "contraseña"}),
        "networks that can be saved");
  check(network_error({"casa", "12345"}) == std::string("wifi.psk") &&
            network_error({"", "12345678"}) == std::string("wifi.ssid"),
        "networks that cannot");

  refused(R"({"auth":"none"})", "auth");
  refused(R"({"auth":{"pin":"123456"}})", "auth");
  refused(R"({"auth":{"mode":"None"}})", "auth.mode");
  refused(R"({"auth":{"mode":null}})", "auth.mode");
  refused(R"({"auth":{"password":"1234567"}})", "auth.password");
  refused(R"({"auth":{"password":")" + std::string(65, 'p') + "\"}}", "auth.password");
  refused(R"({"auth":{"mode":"password"}})", "auth.password");
  refused(R"({"auth":{"mode":"password","password":""}})", "auth.password");
  check(applied(R"({"auth":{"mode":"password","password":"contraseña"}})") == "auth", "a password, and one section");
  check(parsed(R"({"auth":{"mode":"password"}})").auth_mode == "password", "the one that is already here will do");
  refused(R"({"auth":{"password":""}})", "auth.password");
  // The mode is saved first: without its password it must not mean "no password".
  check(applied(R"({"auth":{"mode":"","password":""}})") == "auth" && config_get().auth_mode == "pin" &&
            config_get().auth_password.empty(),
        "back to the factory");
  g_nvs_writes_left = 1;
  check(applied(R"({"auth":{"mode":"password","password":"contraseña"}})", false) == "auth" &&
            access_mode(config_get()) == AccessMode::kPin,
        "flash fails between the two: a PIN");
  g_nvs_writes_left = 1000;

  // Which pack is active is the firmware's to say, never a request's: it is a path.
  refused(R"({"pack":{"active":"x"}})", "json");
  ConfigChange pack;
  pack.pack_active = "mi-buddy";
  check(config_apply(pack) && config_get().pack_active == "mi-buddy", "the active pack is kept");
  bus().pump();

  refused(R"({"device":{"name":"-a"}})", "device.name");
  refused(R"({"device":{"name":"mi buddy"}})", "device.name");
  refused(R"({"device":{"name":"Pepe"}})", "device.name");
  refused(R"({"device":{"name":")" + std::string(33, 'a') + "\"}}", "device.name");

  check(applied(R"({"clock":{"zone":"America/Bogota","tz":"<-05>5"}})") == "clock", "the clock");
  check(config_get().clock_tz == "<-05>5" && config_get().clock_show == "idle", "the rest of it is the factory one");
  check(applied(R"({"clock":{"format":"12","show":"never","style":"stack"}})") == "clock", "how it looks, alone");
  refused(R"({"clock":{"zone":"America/Bogota"}})", "clock.tz");
  refused(R"({"clock":{"zone":"America/Bogota","tz":""}})", "clock.tz");
  refused(R"({"clock":{"zone":"a b","tz":"<-05>5"}})", "clock.zone");
  refused(R"({"clock":{"zone":"a","tz":"UTC0\n"}})", "clock.tz");
  refused(R"({"clock":{"zone":"a","tz":")" + std::string(65, 'A') + "\"}}", "clock.tz");
  refused(R"({"clock":{"format":"13"}})", "clock.format");
  refused(R"({"clock":{"show":"si"}})", "clock.show");
  refused(R"({"clock":{"style":"b"}})", "clock.style");
  for (const char* style : {"board", "scope", "terminal", "segments", "binary", "gauge", "island", "county", "mosaic",
                            "outbreak", "line"})
    check(applied(std::string(R"({"clock":{"style":")") + style + "\"}}") == "clock" && config_get().clock_style == style, style);
  refused(R"({"clock":{"x":"1"}})", "clock");
  refused(R"({"clock":5})", "clock");

  const std::string home = "http://192.168.1.20:8123";
  check(applied(R"({"home":{"address":")" + home + R"(","api_key":"ha-1"}})") == "home" &&
            config_get().home_key == "ha-1" && config_get().home_language == "es", "the house");
  check(applied(R"({"home":{"address":")" + home + R"(","language":"en"}})") == "home" && config_get().home_key == "ha-1",
        "the same address keeps the key");
  check(applied(R"({"home":{"address":"http://192.168.1.66:8123"}})") == "home" && config_get().home_key.empty() &&
            g_nvs.count("home.key") == 0, "another one does not get it");
  applied(R"({"home":{"address":")" + home + R"(","api_key":"ha-2"}})");
  g_nvs_writes_left = 1;
  check(applied(R"({"home":{"address":"http://192.168.1.66:8123"}})", false) == "home" &&
            config_get().home_address == home && config_get().home_key.empty(),
        "flash fails half way: never the old key with a new address");
  g_nvs_writes_left = 1000;
  check(applied(R"({"home":{"address":"","api_key":""}})") == "home" && config_get().home_address.empty(), "taken away");
  for (const char* good : {"http://10.0.0.2", "http://172.16.0.1:80", "http://172.31.9.9", "http://homeassistant.local:8123",
                           "http://homeassistant:8123", "http://ha.casa.lan", "http://ha.home.arpa:1"})
    check(parsed(std::string(R"({"home":{"address":")") + good + "\"}}").home_address == good, good);
  for (const char* bad : {"192.168.1.20", "https://192.168.1.20", "http://", "http://8.8.8.8", "http://172.32.0.1",
                          "http://127.0.0.1", "http://192.168.1.256", "http://192.168.1", "http://192.168.1.2.3",
                          "http://010.0.0.1", "http://167772161", "http://0x0a000001", "http://ha.example.com",
                          "http://192.168.1.20.example.com", "http://192.168.1.20/", "http://192.168.1.20:8123/x",
                          "http://a@192.168.1.20", "http://192.168.1.20:", "http://192.168.1.20:0", "http://192.168.1.20:65536",
                          "http://192.168.1.20:80:80", "http://.local", "http://ha.local.", "http://a b", "http://ha.local?x"})
    refused(std::string(R"({"home":{"address":")") + bad + "\"}}", "home.address");
  refused(R"({"home":{"api_key":")" + secret + "\\r\\nx: 1\"}}", "home.api_key");
  refused(R"({"home":{"language":"fr"}})", "home.language");
  check(parsed(R"({"home":{"names":"Luces: Estudio y Cocina"}})").home_names->size() == 23, "names");
  refused(R"({"home":{"names":"a\nb"}})", "home.names");
  refused("{\"home\":{\"names\":\"\xE1\"}}", "home.names");
  refused(R"({"home":{"names":")" + std::string(401, 'a') + "\"}}", "home.names");
  refused(R"({"home":{"token":")" + secret + "\"}}", "home");
  refused(R"({"home":")" + secret + "\"}", "home");

  for (const char* host : {"192.168.0.126", "192.168.0.126:80", "buddy-a3f2.local", "PEPE.local:80"})
    check(host_ok(host), std::string("answers to ") + host);
  for (const char* host : {"", ":80", "evil.example", "192.168.0.126.evil.example", "1.2.3", "1.2.3.4.5",
                           "1.2.3.4.", ".local", "local", "x.local.evil.example", "1.2.3.a", "1..2.3"})
    check(!host_ok(host), std::string("not to ") + host);

  printf(failed ? "%d FAILED\n" : "config: all tests passed\n", failed);
  return failed != 0;
}
