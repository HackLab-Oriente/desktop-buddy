#include "actions.h"

#include <cstring>
#include <string_view>

#include "home.h"
#include "timer_set.h"
#include "utf8.h"
#include "wall_time.h"

namespace buddy {
namespace {

// Digits and nothing else. Not atoi: "10 minutos" is not ten seconds. Five of them
// are more than a day has, and more countdowns than anybody sets between restarts.
bool number(const char* s, uint32_t* out) {
  const size_t len = strlen(s);
  if (len == 0 || len > 5) return false;
  uint32_t n = 0;
  for (; *s; s++) {
    if (*s < '0' || *s > '9') return false;
    n = n * 10 + static_cast<uint32_t>(*s - '0');
  }
  *out = n;
  return true;
}

bool parse_one(const cJSON* item, Action* out) {
  const cJSON* what = cJSON_GetObjectItemCaseSensitive(item, "do");
  const cJSON* value = cJSON_GetObjectItemCaseSensitive(item, "value");
  if (!cJSON_IsString(what) || !cJSON_IsString(value)) return false;
  if (strcmp(what->valuestring, "timer") == 0) {
    out->what = Action::Do::kTimer;
    return number(value->valuestring, &out->value) && out->value <= TimerSet::kMaxSeconds;
  }
  if (strcmp(what->valuestring, "cancel") == 0) {
    out->what = Action::Do::kCancel;
    return number(value->valuestring, &out->value);
  }
  if (strcmp(what->valuestring, "remember") == 0) {
    out->what = Action::Do::kRemember;
    out->text = value->valuestring;   // notes_add() says whether it is one
    return !out->text.empty();
  }
  if (strcmp(what->valuestring, "forget") == 0) {
    out->what = Action::Do::kForget;
    return number(value->valuestring, &out->value);
  }
  if (strcmp(what->valuestring, "reminder") == 0) {
    out->what = Action::Do::kReminder;
    const std::string_view all = value->valuestring;   // "2026-12-30 08:00 Llamar a mamá"
    if (all.size() < kWallText + 2 || all[kWallText] != ' ' ||
        !wall_parse(all.substr(0, kWallText), &out->value))
      return false;
    out->text = all.substr(kWallText + 1);   // reminders_add() says whether it is one
    return true;
  }
  if (strcmp(what->valuestring, "unremind") == 0) {
    out->what = Action::Do::kUnremind;
    return number(value->valuestring, &out->value);
  }
  if (strcmp(what->valuestring, "home") == 0) {
    out->what = Action::Do::kHome;
    out->text = trimmed(value->valuestring);
    return plain_line(out->text, kMaxHomeOrder);
  }
  if (strcmp(what->valuestring, "clock") == 0) {
    out->what = Action::Do::kClock;
    out->value = strcmp(value->valuestring, "on") == 0;
    return out->value || strcmp(value->valuestring, "off") == 0;
  }
  return false;
}

}  // namespace

bool actions_parse(const cJSON* list, std::vector<Action>* out) {
  out->clear();
  if (!cJSON_IsArray(list)) return false;
  const cJSON* item;
  cJSON_ArrayForEach(item, list) {
    Action action{};
    if (out->size() >= kMaxActions || !parse_one(item, &action)) {
      out->clear();
      return false;
    }
    out->push_back(action);
  }
  return true;
}

}  // namespace buddy
