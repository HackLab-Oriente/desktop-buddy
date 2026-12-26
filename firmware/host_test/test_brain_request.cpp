// The body of a Messages request, read back on a host.
//
// Two real defects: the emotions were a fixed list of eight, so Claude could
// never pick a pack's own `huraño`, and the JSON was only asked for in words,
// which lost 3 of 15 answers to a missing brace.

#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "../components/brain/brain_request.h"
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

int main() {
  const std::string asked = "di \"hola\"\n\\ {\"emotion\":\"x\"}";
  cJSON* body = cJSON_Parse(
      buddy::build_request("m-1", "Eres un gato.", {"neutral", "huraño", "a\"b"}, asked)
          .c_str());
  check(body, "it is JSON");
  check(is(at(body, {"model"}), "m-1"), "model");
  const cJSON* system = at(body, {"system"});
  check(cJSON_IsString(system) && !strncmp(system->valuestring, "Eres un gato.\n", 14),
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
  cJSON_Delete(body);

  if (failures) return 1;
  printf("brain request: ok\n");
  return 0;
}
