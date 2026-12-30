// What Home Assistant answers, from the bytes to what the buddy knows of it. They come from
// the network, and an order that was done must never look like one that was not.
#include <cstdio>
#include <string>

#include "config.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_timer.h"
#include "home.h"
#include "home_wire.h"
#include "utf8.h"

static int64_t s_now_us = 0;
static int64_t s_asked_us = 0;
int g_wait_divisor = 1;
int64_t esp_timer_get_time() { return s_now_us; }
FakeTimer g_timer = {};

static buddy::Config s_config;
buddy::Config buddy::config_get() { return s_config; }

static int failed = 0;
static void check(bool ok, const std::string& what) {
  if (!ok) { failed++; std::printf("FAIL %s\n", what.c_str()); }
}

using buddy::HomeAnswer;
using State = HomeAnswer::State;

static std::string answer(const std::string& type, const std::string& data, const std::string& speech) {
  return R"({"continue_conversation":false,"response":{"speech":{"plain":{"speech":")" + speech +
         R"(","extra_data":null}},"card":{},"language":"es","response_type":")" + type + R"(","data":)" + data +
         R"(},"conversation_id":"01K"})";
}
static void reads(const std::string& json, State state, const std::string& text, const char* what) {
  const HomeAnswer got = buddy::home_answer(json.c_str());
  check(got.state == state && got.text == text, std::string(what) + ": " + got.text);
}

int main() {
  const std::string lamp = R"([{"name":"Lámpara","type":"entity","id":"light.lampara"}])";
  reads(answer("action_done", R"({"targets":[],"success":)" + lamp + R"(,"failed":[]})", "Encendida"),
        State::kDone, "Encendida", "an order");
  reads(answer("query_answer", R"({"targets":[],"success":)" + lamp + R"(,"failed":[]})", "Lámpara y Sala"),
        State::kSaid, "Lámpara y Sala", "a question");
  reads(answer("query_answer", "{}", ""), State::kRefused, "", "a question with no answer");
  reads(answer("error", R"({"code":"no_intent_match"})", "No te entendí"), State::kRefused, "No te entendí", "an error");
  reads(answer("action_done", R"({"success":)" + lamp + R"(,"failed":[{"name":"Sala"},{"name":"Patio"},{}]})", "Listo"),
        State::kPartly, "Sala, Patio", "one of them did not obey");
  reads(answer("action_done", R"({"success":[],"failed":[]})", "Son las ocho"), State::kSaid, "Son las ocho", "words alone");
  reads(R"({"response":{"speech":{},"response_type":"action_done","data":{"success":[],"failed":[]}}})", State::kDone, "",
        "nothing to say");
  reads(answer("query_answer", "{}", "Una\\nDos\\u0007  Tres "), State::kSaid, "Una Dos Tres", "one line");
  // Claude's API refuses every question that has it in the conversation.
  reads(answer("query_answer", "{}", "L\xE1mpara"), State::kRefused, "", "not UTF-8");
  std::string accents;
  for (int i = 0; i < 300; i++) accents += "ñ";
  const HomeAnswer cut = buddy::home_answer(answer("query_answer", "{}", "a" + accents).c_str());
  check(cut.text.size() == 399 && buddy::utf8_ok(cut.text), "cut between letters");

  for (const char* bad : {"", "null", "[]", "{", "<html>", "{\"message\":\"x\"}", R"({"response":5})",
                          R"({"response":{"response_type":7}})", R"({"response":{"response_type":"new"}})"})
    reads(bad, State::kStrange, "", bad);
  // cJSON recurses for each one of these, and it runs in a 6 KB stack.
  reads("{\"response\":" + std::string(900, '['), State::kStrange, "", "nested");

  check(buddy::home_request("di \"hola\"\\", "es") == R"({"text":"di \"hola\"\\","language":"es"})", "a request");

  const auto ask = [] { return buddy::home_ask("apaga la sala").state; };
  check(ask() == State::kUnset && g_server.open_clients == 0 && !buddy::home_connected(), "none connected");
  s_config.home_address = "http://192.168.1.20:8123";
  check(ask() == State::kUnset && g_server.asked == 0, "an address without its key");
  s_config.home_key = "secreto";
  s_config.home_language = "es";
  const std::string done = answer("action_done", R"({"success":)" + lamp + R"(,"failed":[]})", "Apagada");
  g_server.body = done;
  check(buddy::home_connected() && ask() == State::kDone, "done");
  check(g_server.url == "http://192.168.1.20:8123/api/conversation/process" &&
            g_server.headers["Authorization"] == "Bearer secreto" &&
            g_server.sent == R"({"text":"apaga la sala","language":"es"})", "what it was sent");

  g_server.asked = 0;
  for (const int status : {301, 404, 500}) {
    g_server.status = status;
    check(ask() == State::kStrange, "HTTP " + std::to_string(status));
  }
  g_server.status = 401;
  check(ask() == State::kNoEntry, "a bad key");
  g_server.status = 200;
  g_server.answers = false;
  check(ask() == State::kSilent, "no answer");
  g_server.answers = true;
  g_server.cut = true;
  check(ask() == State::kSilent, "half an answer");
  g_server.cut = false;
  g_server.body = std::string(40000, ' ') + done;
  check(ask() == State::kSilent, "one that does not end");
  check(g_server.asked == 7, "each one sent once: it may have been done");
  g_server.body = std::string(20000, ' ') + done;
  check(ask() == State::kDone, "a long one");
  check(buddy::home_try("apaga la sala").state == State::kDone && buddy::home_try("otra").state == State::kDone,
        "tried from the page, more than once");
  // Each byte came just before the timeout of the read: 26 hours, with 32 KB of them.
  g_server.each_byte = [] {
    const int64_t due = s_now_us + 2900000;
    if (g_timer.armed && s_now_us < due) {
      s_now_us = due;
      if (s_now_us - s_asked_us >= 8000000) { g_timer.armed = false; g_timer.callback(nullptr); }
    }
    return !g_server.shut;
  };
  s_asked_us = s_now_us;
  check(ask() == State::kSilent && s_now_us - s_asked_us < 12000000, "one that drips is cut");
  g_server.each_byte = nullptr;
  check(ask() == State::kDone, "and the next one is not");
  g_timer.callback(nullptr);
  check(!g_server.shut, "a late timer touches nobody else's socket");
  g_server.there = false;
  check(ask() == State::kSilent, "nobody there");
  g_server.there = true;
  g_server.asked = 0;
  stub_heap_full = true;
  check(ask() == State::kUnsent && g_server.asked == 0, "no memory for the answer: not sent");
  check(g_server.open_clients == 0, "every connection is let go");
  std::string prompt;
  buddy::home_prompt(&prompt);
  check(prompt.find("Your owner wrote") == prompt.npos, "no names");
  s_config.home_names = "Luces: Sala";
  buddy::home_prompt(&prompt);
  check(prompt.find("\"Luces: Sala\"") != prompt.npos, "the names of things");
  std::printf(failed ? "%d FAILED\n" : "home: all tests passed\n", failed);
  return failed != 0;
}
