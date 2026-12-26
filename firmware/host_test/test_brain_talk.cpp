// What the buddy remembers of a conversation, and that the API can take it:
// first the owner, then in turns, with the new question last.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "../components/brain/brain_request.h"
#include "../components/brain/brain_talk.h"

using buddy::Talk;

static int failures = 0;

static void check(bool ok, const char* what) {
  if (!ok) { printf("FAIL %s\n", what); failures++; }
}

// "u:hola a:qué tal u:y tú"
static std::string flat(const cJSON* messages) {
  std::string out;
  const cJSON* message = nullptr;
  cJSON_ArrayForEach(message, messages) {
    if (!out.empty()) out += ' ';
    out += cJSON_GetObjectItem(message, "role")->valuestring[0];
    out += ':';
    out += cJSON_GetObjectItem(message, "content")->valuestring;
  }
  return out;
}

static int allocations_left = -1;   // negative: no limit

static void* scarce_malloc(size_t n) {
  if (allocations_left == 0) return nullptr;
  if (allocations_left > 0) allocations_left--;
  return malloc(n);
}

int main() {
  {
    Talk talk;
    check(flat(talk.ask("1", 0)) == "u:1", "the first question goes alone");
    talk.answered("A", 10);
    check(flat(talk.ask("2", 20)) == "u:1 a:A u:2", "the second one brings the first");
    // No answer: no network, a full rate limit, a reply cut short.
    check(flat(talk.ask("3", 30)) == "u:1 a:A u:3", "one without an answer is not sent again");
    talk.answered("C", 40);
    talk.forget();
    check(flat(talk.ask("4", 50)) == "u:4", "forgotten");
    talk.forget();
    talk.forget();
  }
  {
    Talk talk;
    talk.ask("1", 0);
    talk.answered("A", 1000);
    check(flat(talk.ask("2", 1000 + buddy::kTalkIdleMs - 1)) == "u:1 a:A u:2", "still the same talk");
    // A failed question does not keep it alive.
    check(flat(talk.ask("3", 1000 + buddy::kTalkIdleMs)) == "u:3", "too long without one");
  }
  {
    Talk talk;
    std::string last;
    for (int i = 0; i < 40; i++) {
      last = flat(talk.ask(std::to_string(i), i));
      talk.answered("r", i);
    }
    check(last == "u:33 a:r u:34 a:r u:35 a:r u:36 a:r u:37 a:r u:38 a:r u:39", "the last six turns");
  }
  {
    Talk talk;
    const std::string half(buddy::kTalkBytes / 2, 'x');
    talk.ask(half, 0);
    talk.answered("A", 0);
    talk.ask("2", 0);
    talk.answered("B", 0);
    check(flat(talk.ask(half, 0)) == "u:2 a:B u:" + half, "the oldest makes room");
    talk.answered("C", 0);
    const std::string huge(buddy::kTalkBytes * 2, 'y');
    check(flat(talk.ask(huge, 0)) == "u:" + huge, "a huge question goes alone, and whole");
    talk.answered("D", 0);
    check(flat(talk.ask("3", 0)) == "u:3", "and is not remembered");
  }
  {
    // The request borrows the conversation, and must not free it.
    Talk talk;
    talk.ask("1", 0);
    talk.answered("{\"emotion\":\"happy\"}", 0);
    const cJSON* messages = talk.ask("2", 0);
    for (int i = 0; i < 2; i++) {
      cJSON* body = cJSON_Parse(buddy::build_request("m", "c", {"happy"}, messages).get());
      check(flat(cJSON_GetObjectItem(body, "messages")) == "u:1 a:{\"emotion\":\"happy\"} u:2",
            "the whole conversation is in the request");
      cJSON_Delete(body);
    }
  }
  // A review found it: with no memory for the text of an answer, the turn stayed
  // without it, and the API would have refused every question after that one.
  cJSON_Hooks hooks = {scarce_malloc, free};
  cJSON_InitHooks(&hooks);
  for (int i = 0; i < 16; i++) {
    Talk talk;
    allocations_left = i < 8 ? i : -1;
    talk.ask("1", 0);
    allocations_left = i < 8 ? -1 : i - 8;
    talk.answered("A", 0);
    allocations_left = -1;
    const std::string next = flat(talk.ask("2", 0));
    check(next == "u:2" || next == "u:1 a:A u:2", "out of memory, a turn is whole or is not");
  }
  cJSON_InitHooks(nullptr);
  if (failures) return 1;
  printf("brain talk: ok\n");
  return 0;
}
