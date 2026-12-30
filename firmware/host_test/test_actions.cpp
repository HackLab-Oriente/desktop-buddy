// What Claude may make the buddy do. The list is closed, and the text comes from a
// model that may have been talked into anything.
#include <cstdio>
#include <string>

#include "actions.h"
#include "home_guard.h"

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

  const auto home = parsed(R"([{"do":"home","value":" apaga las luces de la sala "}])", true);
  if (home.size() != 1 || home[0].what != Do::kHome || home[0].text != "apaga las luces de la sala") {
    failed++; std::puts("FAIL an order for the house"); }
  parsed((R"([{"do":"home","value":")" + std::string(200, 'a') + "\"}]").c_str(), true);
  parsed((R"([{"do":"home","value":")" + std::string(201, 'a') + "\"}]").c_str(), false);

  for (const char* bad : {
           R"([{"do":"home","value":""}])", R"([{"do":"home","value":"  "}])", R"([{"do":"home"}])",
           R"([{"do":"home","value":"a\nb"}])", "[{\"do\":\"home\",\"value\":\"\xE1\"}]",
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

  // A pack's character can talk Claude into proposing any of these.
  for (const char* no : {"abre el garaje", "Ábrela", "ABRE LA PUERTA", "enciende el garaje", "apaga la alarma",
                         "desactiva la alarma de la luz", "desbloquea la entrada", "abre la cortina del garaje",
                         "open the gate", "turn on the garage door", "unlock", "please open", "que abra el garaje", "que encienda el garaje",
                         "enciende el\xC2\xA0garaje", "turn on the\xE2\x80\x83garage", "enciende el porto\xCC\x81n",
                         "apaga las luces y enciende el garaje", "cuanto antes enciende el garaje",
                         "esta noche enciende el garaje", "enciende la verja", "apaga el candado", "cierra el portón"})
    if (buddy::home_allowed(no)) { failed++; std::printf("FAIL allowed: %s\n", no); }
  for (const char* yes : {"enciende Sala \xF0\x9F\x9B\x8B", "enciende Sala \xE2\x80\x93 techo", "turn on the kids\xE2\x80\x99 room",
                          "enciende la La\xCC\x81mpara", "enciende Luz n.\xC2\xBA 1", "\xC2\xBFqué puerta está abierta?",
                          "apaga las luces de la sala", "enciende la luz del garaje", "abre las persianas",
                          "qué puertas están abiertas", "¿está cerrado el garaje?", "limpia la cocina", "pon el reloj al 30%",
                          "turn off the garage light", "which doors are open", "is the garage closed", "start the clock lamp"})
    if (!buddy::home_allowed(yes)) { failed++; std::printf("FAIL not allowed: %s\n", yes); }
  std::printf(failed ? "%d FAILED\n" : "actions: all tests passed\n", failed);
  return failed != 0;
}
