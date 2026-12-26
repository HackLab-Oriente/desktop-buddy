// Reading a Messages response, on a host.
//
// The first case is the real defect: Claude thinks when an ask calls for it and
// sends that block first, only content[0] was read, and on the board 11 of 20
// answers were lost as bad_reply.

#include <cstdio>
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

  // Only what Claude finished saying is remembered.
  const auto finished = [](const char* json) {
    cJSON* resp = cJSON_Parse(json);
    const bool yes = buddy::read_reply(resp).finished;
    cJSON_Delete(resp);
    return yes;
  };
  if (!finished(R"({"content":[],"stop_reason":"end_turn"})") ||
      finished(R"({"content":[],"stop_reason":"max_tokens"})") ||
      finished(R"({"content":[],"stop_reason":"refusal"})") || finished("{}") ||
      finished("<html>")) {
    printf("FAIL finished\n");
    failures++;
  }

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

  if (failures) return 1;
  printf("brain reply: ok\n");
  return 0;
}
