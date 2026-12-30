// The body of a Messages request, read back on a host.
//
// Two real defects: the emotions were a fixed list of eight, so Claude could
// never pick a pack's own `huraño`, and the JSON was only asked for in words,
// which lost 3 of 15 answers to a missing brace.

#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "../components/brain/brain_request.h"
#include "../components/brain/brain_talk.h"
#include "cJSON.h"

static int failures = 0;

static void check(bool ok, const char* what) {
  if (!ok) { printf("FAIL %s\n", what); failures++; }
}

static const cJSON* at(const cJSON* o, std::initializer_list<const char*> path) {
  for (const char* key : path) o = cJSON_GetObjectItemCaseSensitive(o, key);
  return o;
}

static bool is(const cJSON* item, const char* value) {
  return cJSON_IsString(item) && !strcmp(item->valuestring, value);
}

static std::string build(const char* model, const char* character,
                         const std::vector<std::string>& faces, const std::string& question) {
  buddy::Talk talk;
  return buddy::build_request(model, character, faces, talk.ask(question)).get();
}

int main() {
  const std::string asked = "di \"hola\"\n\\ {\"emotion\":\"x\"}";
  cJSON* body = cJSON_Parse(
      build("m-1", "Eres un gato.", {"neutral", "huraño", "a\"b"}, asked)
          .c_str());
  check(body, "it is JSON");
  check(is(at(body, {"model"}), "m-1"), "model");
  const cJSON* system = at(body, {"system"});
  const cJSON* text = at(cJSON_GetArrayItem(system, 0), {"text"});
  check(cJSON_GetArraySize(system) == 1 && is(at(cJSON_GetArrayItem(system, 0), {"type"}), "text") &&
            cJSON_IsString(text) && !strncmp(text->valuestring, "Eres un gato.\n", 14),
        "the character opens the system prompt");
  const cJSON* message = cJSON_GetArrayItem(at(body, {"messages"}), 0);
  check(is(at(message, {"role"}), "user") && is(at(message, {"content"}), asked.c_str()),
        "the question arrives as it was");

  const cJSON* format = at(body, {"output_config", "format"});
  check(is(at(format, {"type"}), "json_schema"), "the format is a schema");
  const cJSON* schema = at(format, {"schema"});
  check(is(at(schema, {"type"}), "object") &&
            cJSON_IsFalse(at(schema, {"additionalProperties"})), "a closed object");
  const cJSON* faces = at(schema, {"properties", "emotion", "enum"});
  check(cJSON_GetArraySize(faces) == 3 && is(cJSON_GetArrayItem(faces, 0), "neutral") &&
            is(cJSON_GetArrayItem(faces, 1), "huraño") &&
            is(cJSON_GetArrayItem(faces, 2), "a\"b"), "the pack's faces and no others");
  const cJSON* first = at(schema, {"properties"});
  check(first && first->child && !strcmp(first->child->string, "emotion"),
        "the emotion comes before the words");
  check(is(at(schema, {"properties", "utterance", "type"}), "string"), "utterance");
  const cJSON* required = at(schema, {"required"});
  check(cJSON_GetArraySize(required) == 2 && is(cJSON_GetArrayItem(required, 0), "emotion") &&
            is(cJSON_GetArrayItem(required, 1), "utterance"), "both are required");

  // A question that is not the owner's has no room for an action at all.
  check(!at(schema, {"properties", "actions"}), "no actions");
  check(!at(schema, {"properties", "waits"}), "nor anybody to wait for");
  cJSON_Delete(body);
  const buddy::OwnerTurn owner = {{"timer", "clock"}, "\nIt is Monday."};
  buddy::Talk talk;
  body = cJSON_Parse(buddy::build_request("m", "Eres un gato.", {"neutral"}, talk.ask("hola"), &owner).get());
  schema = at(body, {"output_config", "format", "schema"});
  const cJSON* item = at(schema, {"properties", "actions", "items"});
  check(cJSON_GetArraySize(at(item, {"properties", "do", "enum"})) == 2 &&
            is(at(item, {"properties", "value", "type"}), "string") &&
            cJSON_IsFalse(at(item, {"additionalProperties"})) &&
            cJSON_GetArraySize(at(item, {"required"})) == 2, "the owner's actions, and no others");
  check(cJSON_GetArraySize(at(schema, {"required"})) == 4, "and they are required");
  system = at(body, {"system"});
  check(cJSON_GetArraySize(system) == 3 &&
            is(at(cJSON_GetArrayItem(system, 2), {"text"}), "\nIt is Monday."), "with what it has to know");
  const cJSON* rules = at(cJSON_GetArrayItem(system, 1), {"text"});
  check(is(at(schema, {"properties", "waits", "type"}), "boolean") && rules &&
            strstr(rules->valuestring, "\"waits\""), "and whether it waits for an answer");
  cJSON_Delete(body);

  // A legal pack: 64 names of 48 bytes, all quotes. Its body was 8 KB, on a
  // board that a question already leaves with 7 KB free.
  std::vector<std::string> many = {"neutral"};
  while (many.size() < 64) many.push_back(std::string(48, '"'));
  const size_t bare = build("m", "", {}, "").size();
  check(buddy::fit_faces(many) == 64 - many.size() && many.size() == 3 &&
            many[0] == "neutral", "too many faces: the first ones stay");
  check(build("m", "", many, "").size() <=
            bare + buddy::kMaxFacesBytes + strlen(R"(,"enum":[])"), "the body is bounded");
  std::vector<std::string> few = {"neutral", "huraño"};
  check(buddy::fit_faces(few) == 0 && few.size() == 2, "a normal pack loses none");

  if (failures) return 1;
  printf("brain request: ok\n");
  return 0;
}
