// What Claude may make the buddy do. The list is closed, and the text comes from a
// model that may have been talked into anything.
#include <cstdio>
#include <string>

#include "actions.h"

static int failed = 0;

static std::vector<buddy::Action> parsed(const char* json, bool good) {
  cJSON* list = cJSON_Parse(json);
  std::vector<buddy::Action> out = {{buddy::Action::Do::kClock, 9}};
  const bool ok = buddy::actions_parse(list, &out);
  if (ok != good || (!ok && !out.empty())) { failed++; std::printf("FAIL %s\n", json); }
  cJSON_Delete(list);
  return out;
}

int main() {
  using Do = buddy::Action::Do;
  const auto two = parsed(R"([{"do":"timer","value":"600"},{"do":"clock","value":"on"}])", true);
  if (two.size() != 2 || two[0].what != Do::kTimer || two[0].value != 600 ||
      two[1].what != Do::kClock || two[1].value != 1) { failed++; std::puts("FAIL two in order"); }
  // "Better make it three" left the one of five running, on the bench.
  const auto change = parsed(R"([{"do":"cancel","value":"7"},{"do":"timer","value":"180"}])", true);
  if (change.size() != 2 || change[0].what != Do::kCancel || change[0].value != 7 ||
      change[1].what != Do::kTimer || change[1].value != 180) { failed++; std::puts("FAIL a change"); }
  parsed(R"([{"do":"cancel","value":"1"},{"do":"timer","value":"180"},{"do":"cancel","value":"2"},{"do":"timer","value":"480"}])", true);
  parsed("[]", true);
  parsed(R"([{"do":"timer","value":"0"}])", true);
  parsed(R"([{"do":"timer","value":"86400"}])", true);
  parsed(R"([{"do":"clock","value":"off"}])", true);
  const auto known = parsed(R"([{"do":"remember","value":"Tiene dos hijos."},{"do":"forget","value":"2"}])", true);
  if (known.size() != 2 || known[0].what != Do::kRemember || known[0].text != "Tiene dos hijos." ||
      known[1].what != Do::kForget || known[1].value != 2) { failed++; std::puts("FAIL a note corrected"); }

  const auto remind = parsed(R"([{"do":"unremind","value":"3"},{"do":"reminder","value":"2026-12-30 08:00 Llamar a mamá"}])", true);
  if (remind.size() != 2 || remind[0].what != Do::kUnremind || remind[0].value != 3 || remind[1].what != Do::kReminder ||
      remind[1].value != 1798617600 / 60 || remind[1].text != "Llamar a mamá") { failed++; std::puts("FAIL a reminder changed"); }

  for (const char* bad : {
           R"([{"do":"reminder","value":"2026-12-30 08:00"}])", R"([{"do":"reminder","value":"2026-12-30 08:00 "}])",
           R"([{"do":"reminder","value":"mañana a las ocho llamar"}])", R"([{"do":"reminder","value":"2026-12-30 08:00:00 x"}])",
           R"([{"do":"reminder","value":"2026-02-30 08:00 x"}])", R"([{"do":"reminder","value":""}])", R"([{"do":"reminder"}])",
           R"([{"do":"unremind","value":"all"}])",
           R"([{"do":"timer","value":"86401"}])", R"([{"do":"timer","value":"99999"}])",
           R"([{"do":"timer","value":"4294967297"}])",   // 1, once it wraps
           R"([{"do":"timer","value":""}])", R"([{"do":"timer","value":"-5"}])",
           R"([{"do":"timer","value":"10 minutos"}])", R"([{"do":"timer","value":600}])",
           R"([{"do":"cancel","value":""}])", R"([{"do":"cancel","value":"all"}])",
           R"([{"do":"cancel","value":3}])",
           R"([{"do":"clock","value":"ON"}])", R"([{"do":"clock"}])",
           R"([{"do":"remember","value":""}])", R"([{"do":"remember","value":2}])", R"([{"do":"remember"}])",
           R"([{"do":"forget","value":"all"}])", R"([{"do":"forget","value":""}])",
           R"([{"do":"reboot","value":"1"}])", R"([{"value":"1"}])", R"([1])", R"([null])",
           R"({"do":"timer","value":"5"})", "null", "not json",
           // one bad one, and the good one before it is not done either
           R"([{"do":"timer","value":"5"},{"do":"x","value":"5"}])",
           R"([{"do":"timer","value":"1"},{"do":"timer","value":"1"},{"do":"timer","value":"1"},{"do":"timer","value":"1"},{"do":"timer","value":"1"}])"})
    parsed(bad, false);

  // Every name offered to Claude is one that is understood.
  for (const std::string& name : buddy::actions_names())
    if (name != "timer" && name != "cancel" && name != "clock" && name != "remember" && name != "forget" &&
        name != "reminder" && name != "unremind") { failed++; std::printf("FAIL untested %s\n", name.c_str()); }
  std::printf(failed ? "%d FAILED\n" : "actions: all tests passed\n", failed);
  return failed != 0;
}
