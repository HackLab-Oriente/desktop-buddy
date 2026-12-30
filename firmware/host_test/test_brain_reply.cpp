// Reading a Messages response, on a host.
//
// The first case is the real defect: Claude thinks when an ask calls for it and
// sends that block first, only content[0] was read, and on the board 11 of 20
// answers were lost as bad_reply.

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../components/brain/brain_reply.h"

static int failures = 0;

static void check(const char* what, const char* json, const char* text,
                  bool reasoned) {
  cJSON* resp = cJSON_Parse(json);
  const buddy::BrainReply r = buddy::read_reply(resp);
  const bool same_text = text ? r.text && !strcmp(r.text, text) : !r.text;
  if (!same_text || r.reasoned != reasoned) {
    printf("FAIL %s: text=%s reasoned=%d\n", what, r.text ? r.text : "(none)",
           r.reasoned);
    failures++;
  }
  cJSON_Delete(resp);
}

static int allocations_left = -1;   // negative: no limit

static void* scarce_malloc(size_t n) {
  if (allocations_left == 0) return nullptr;
  if (allocations_left > 0) allocations_left--;
  return malloc(n);
}

int main() {
  check("thinks, then answers",
        R"({"content":[{"type":"thinking","thinking":"","signature":"x"},
            {"type":"text","text":"hola"}],"stop_reason":"end_turn"})",
        "hola", true);
  check("redacted thinking",
        R"({"content":[{"type":"redacted_thinking","data":"x"},
            {"type":"text","text":"hola"}]})", "hola", true);
  check("answers at once",
        R"({"content":[{"type":"text","text":"hola"}],"stop_reason":"end_turn"})",
        "hola", false);
  check("first of two texts",
        R"({"content":[{"type":"text","text":"a"},{"type":"text","text":"b"}]})",
        "a", false);

  // No words: a thought with no answer is told from a plain error.
  check("only thinking",
        R"({"content":[{"type":"thinking","thinking":""}],
            "stop_reason":"max_tokens"})", nullptr, true);
  // Only a block proves it. The ceiling alone would be a guess.
  check("cut with nothing in it",
        R"({"content":[],"stop_reason":"max_tokens"})", nullptr, false);
  check("an answer cut short is not a thought",
        R"({"content":[{"type":"text","text":"{\"emo"}],
            "stop_reason":"max_tokens"})", "{\"emo", false);
  check("refusal", R"({"content":[],"stop_reason":"refusal"})", nullptr, false);

  // Not a response at all.
  check("not JSON", "<html>", nullptr, false);
  check("no content", "{}", nullptr, false);
  check("content is null", R"({"content":null})", nullptr, false);
  check("content is a string", R"({"content":"hola"})", nullptr, false);
  check("blocks that are not objects", R"({"content":[1,null,"a",[]]})", nullptr,
        false);
  check("wrong types",
        R"({"content":[{"type":7,"text":7},{"text":null}],"stop_reason":7})",
        nullptr, false);
  check("a text after a broken one",
        R"({"content":[{"text":7},{"type":"text","text":"hola"}]})", "hola",
        false);

  // The owner's: done once, and none of it goes out on the bus.
  int acted = 0;
  std::string answer;
  const auto act = [&](const cJSON* actions) {
    acted += cJSON_GetArraySize(actions);
    return answer;
  };
  const auto owner = [&](const char* what, const char* text, bool ok, int done,
                         const char* event, const char* words) {
    acted = 0;
    buddy::OwnerReply r;
    if (buddy::take_actions(text, act, &r) != ok || acted != done || r.event != event || r.words != words) {
      printf("FAIL owner, %s: acted=%d event=%s words=%s\n", what, acted, r.event.c_str(), r.words.c_str());
      failures++;
    }
  };
  constexpr char kTimer[] =
      R"({"emotion":"happy","utterance":"Va.","actions":[{"do":"timer","value":"5"}]})";
  owner("does it", kTimer, true, 1, R"({"emotion":"happy","utterance":"Va."})", "Va.");
  owner("nothing to do", R"({"emotion":"sad","utterance":"No.","actions":[]})", true, 0,
        R"({"emotion":"sad","utterance":"No."})", "No.");
  owner("no actions", R"({"utterance":"No."})", true, 0, R"({"utterance":"No."})", "No.");
  // An empty one came on the bench, and nobody heard that the timer was not there.
  owner("no words", R"({"emotion":"sad","utterance":7})", false, 0, "", "");
  owner("blank words", R"({"utterance":" \n","actions":[{"do":"timer","value":"5"}]})", false, 0, "", "");
  owner("empty words", R"({"emotion":"sad","utterance":"","actions":[{"do":"timer","value":"5"}]})", false, 0, "", "");
  // Not a list: act() is the one that refuses it, but it has to be asked.
  owner("an object", R"({"utterance":"a","actions":{"do":"timer"}})", true, 1, R"({"utterance":"a"})", "a");
  owner("cut short", R"({"emotion":"happy","actions":[{"do":"ti)", false, 0, "", "");
  owner("not an object", "[1]", false, 0, "", "");
  answer = "No pude.";
  owner("it failed", kTimer, true, 1, R"({"emotion":"happy","utterance":"No pude."})", "No pude.");

  // Remembered with its actions, or it would learn to announce them and not do them;
  // and with what was really said.
  buddy::OwnerReply r;
  if (!buddy::take_actions(kTimer, act, &r) ||
      r.turn != R"({"emotion":"happy","utterance":"No pude.","actions":[{"do":"timer","value":"5"}]})") {
    printf("FAIL turn: %s\n", r.turn.c_str());
    failures++;
  }

  // Whether it waits for them is not for the bus, and is remembered like the actions.
  const auto waits = [&](const char* what, const char* text, bool expected, const char* turn) {
    buddy::OwnerReply w;
    if (!buddy::take_actions(text, act, &w) || w.waits != expected ||
        w.event.find("waits") != std::string::npos || w.turn != turn) {
      printf("FAIL %s: waits=%d event=%s turn=%s\n", what, w.waits, w.event.c_str(), w.turn.c_str());
      failures++;
    }
  };
  waits("it waits", R"({"utterance":"Te escucho.","waits":true,"actions":[]})", true,
        R"({"utterance":"Te escucho.","waits":true,"actions":[]})");
  waits("it does not", R"({"utterance":"Va.","waits":false})", false, R"({"utterance":"Va.","waits":false})");
  waits("not a yes", R"({"utterance":"Va.","waits":"true"})", false, R"({"utterance":"Va.","waits":"true"})");
  waits("it failed, and waits for nothing", R"({"utterance":"¿Va?","waits":true,"actions":[{"do":"timer","value":"5"}]})",
        false, R"({"utterance":"No pude.","waits":true,"actions":[{"do":"timer","value":"5"}]})");

  // Out of memory: the turn is whole or is empty, and nothing leaks.
  cJSON_Hooks hooks = {scarce_malloc, free};
  cJSON_InitHooks(&hooks);
  for (int i = 0; i < 60; i++) {
    buddy::OwnerReply scarce;
    allocations_left = i;
    const bool said = buddy::take_actions(kTimer, [](const cJSON*) { return std::string(); }, &scarce);
    allocations_left = -1;
    if (said && !scarce.turn.empty() &&
        scarce.turn != R"({"emotion":"happy","utterance":"Va.","actions":[{"do":"timer","value":"5"}]})") {
      printf("FAIL turn after %d: %s\n", i, scarce.turn.c_str());
      failures++;
    }
  }
  cJSON_InitHooks(nullptr);

  if (buddy::cut_text("año", 9) != "año" || buddy::cut_text("año", 2) != "a" || buddy::cut_text("año", 3) != "añ" ||
      buddy::cut_text("ñ", 1) != "") { printf("FAIL cut\n"); failures++; }

  if (failures) return 1;
  printf("brain reply: ok\n");
  return 0;
}
