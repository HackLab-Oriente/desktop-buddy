#include "actions.h"

#include <cstdio>

#include "bus.h"
#include "clock.h"
#include "esp_log.h"
#include "timers.h"

static const char* TAG = "actions";

namespace buddy {

std::string actions_prompt() {
  std::string out =
      "\n\"actions\" is what you do for your owner, at most 3, and [] when they ask for"
      " nothing you can do. Never say you did something that is not in it."
      "\n- timer: a countdown. \"value\" is its length in seconds, up to 86400, as in"
      " \"600\". \"0\" cancels all of them."
      "\n- clock: \"value\" is \"on\" to show the time on your screen, \"off\" to show your"
      " face again."
      "\nYou cannot do anything else: no reminders for another day, lights or music.";
  struct tm now = {};
  if (clock_local(&now)) {
    char text[48];
    strftime(text, sizeof text, "%A %Y-%m-%d %H:%M", &now);
    out += "\nIt is ";
    out += text;
    out += " where your owner lives.";
  } else {
    out += "\nYou do not know what time it is: your owner has to choose a time zone on"
           " the page called Acciones.";
  }
  const std::vector<TimerInfo> timers = timers_list();
  out += timers.empty() ? "\nNo countdown is running." : "\nCountdowns running:";
  for (const TimerInfo& t : timers) {
    char text[64];
    snprintf(text, sizeof text, " one of %u s with %u s left;", static_cast<unsigned>(t.total_s),
             static_cast<unsigned>(t.left_s));
    out += text;
  }
  return out;
}

std::string actions_run(const cJSON* list) {
  std::vector<Action> actions;
  if (!actions_parse(list, &actions)) {
    ESP_LOGW(TAG, "refused: not in the list, or not well written");
    return "Eso no lo sé hacer.";
  }
  for (const Action& action : actions) {
    switch (action.what) {
      case Action::Do::kTimer:
        if (action.value == 0) timers_clear();
        else if (!timers_add(action.value)) return "No puedo contar más tiempos a la vez.";
        break;
      case Action::Do::kClock: {
        ClockText unused;
        if (action.value && !clock_face(&unused)) return "No puedo mostrar la hora. Mira la página Acciones.";
        bus().publish("face.clock", action.value ? "on" : "off");
        break;
      }
    }
  }
  return "";
}

}  // namespace buddy
