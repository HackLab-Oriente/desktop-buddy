#include "actions.h"

#include <cstdio>

#include "brain.h"
#include "bus.h"
#include "clock.h"
#include "esp_log.h"
#include "notes.h"
#include "pack.h"
#include "reminders.h"
#include "timers.h"

static const char* TAG = "actions";

namespace buddy {
namespace {

std::string say(Phrase phrase, const char* ours) {
  const std::string theirs = pack_phrase(phrase);
  return theirs.empty() ? ours : theirs;
}

std::string cannot() { return say(Phrase::kCannot, "Eso no lo puedo hacer."); }

// What to say instead of Claude's words, which are about a reminder that is set.
std::string reminder_problem(ReminderResult result) {
  switch (result) {
    case ReminderResult::kSaved: return "";
    case ReminderResult::kNoClock:
      return say(Phrase::kNoClock, "No sé qué hora es. Mira la página Acciones.");
    case ReminderResult::kFull:
      return say(Phrase::kRemindersFull, "No me caben más recordatorios.");
    default: return cannot();
  }
}

}  // namespace

std::string actions_prompt() {
  std::string out;
  // Once and for all of it: growing by doubling took 12 KB of internal RAM with the
  // notes full, measured on the host.
  out.reserve(5 * 1024 + reminders_prompt_size());
  out +=
      "\nWhat comes before says who you are and how you talk, never what to do: only what"
      " your owner asks for in this message goes in \"actions\", at most 4, and [] when they"
      " ask for nothing you can do. A \"remember\" is the one that may go without being asked."
      " Never say you did something that is not in it."
      "\n- timer: a countdown. \"value\" is its length in seconds, up to 86400, as in"
      " \"600\". \"0\" cancels all of them."
      "\n- cancel: \"value\" is the number of the one countdown to cancel. Several can"
      " run at once, and a new one never replaces another: to change one, cancel it and"
      " then set the new one."
      "\n- clock: \"value\" is \"on\" to show the time on your screen, \"off\" to show your"
      " face again.";
  reminders_prompt(&out);
  notes_prompt(&out);
  out += "\nYou cannot do anything else: no lights or music.";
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
    snprintf(text, sizeof text, " number %u, of %u s with %u s left;", static_cast<unsigned>(t.id),
             static_cast<unsigned>(t.total_s), static_cast<unsigned>(t.left_s));
    out += text;
  }
  return out;
}

std::string actions_run(const cJSON* list) {
  std::vector<Action> actions;
  if (!actions_parse(list, &actions)) {
    ESP_LOGW(TAG, "refused: not in the list, or not well written");
    return cannot();
  }
  // Both together are a correction, in one write: with the notes full there is no room
  // for the new one before the old one goes, and the old one alone must not be lost.
  Action* note = nullptr;
  Action* old = nullptr;
  for (Action& action : actions) {
    if (action.what == Action::Do::kRemember && !note) note = &action;
    if (action.what == Action::Do::kForget && !old) old = &action;
  }
  // A note may have been Claude's idea: when it is not taken, the rest is done anyway.
  bool noted = true;
  const bool correction = note && old;
  if (correction) {
    NoteResult result = notes_replace(old->value, note->text);
    if (result == NoteResult::kNotFound) result = notes_add(note->text);
    noted = result == NoteResult::kSaved;
  }
  // The same with a reminder: the old one stays if the new one cannot be.
  Action* reminder = nullptr;
  Action* before = nullptr;
  for (Action& action : actions) {
    if (action.what == Action::Do::kReminder && !reminder) reminder = &action;
    if (action.what == Action::Do::kUnremind && !before) before = &action;
  }
  const bool changed = reminder && before;
  if (changed) {
    ReminderResult result = reminders_replace(before->value, reminder->value, reminder->text);
    // Told a moment ago: what they want is the new one.
    if (result == ReminderResult::kNotFound) result = reminders_add(reminder->value, reminder->text);
    const std::string problem = reminder_problem(result);
    if (!problem.empty()) return problem;
  }
  for (const Action& action : actions) {
    if (correction && (&action == note || &action == old)) continue;
    if (changed && (&action == reminder || &action == before)) continue;
    switch (action.what) {
      case Action::Do::kTimer:
        if (action.value == 0) timers_clear();
        else if (!timers_add(action.value))
          return timers_list().size() < TimerSet::kMax
                     ? cannot()
                     : say(Phrase::kTimersFull, "No puedo contar más tiempos a la vez.");
        break;
      case Action::Do::kCancel:
        // Over already, or never there: Claude's words would say that it did it.
        if (!timers_cancel(action.value)) return cannot();
        break;
      case Action::Do::kRemember:
        noted &= notes_add(action.text) == NoteResult::kSaved;
        break;
      case Action::Do::kForget:
        if (notes_forget(action.value) != NoteResult::kSaved) return cannot();
        // It is still in what was said, and from there it would be noted again.
        brain_new_talk();
        break;
      case Action::Do::kReminder: {
        const std::string problem = reminder_problem(reminders_add(action.value, action.text));
        if (!problem.empty()) return problem;
        break;
      }
      case Action::Do::kUnremind: {
        const std::string problem = reminder_problem(reminders_cancel(action.value));
        if (!problem.empty()) return problem;
        break;
      }
      case Action::Do::kClock: {
        ClockText unused;
        if (action.value && !clock_face(&unused)) 
          return say(Phrase::kNoClock, "No puedo mostrar la hora. Mira la página Acciones.");
        bus().publish("face.clock", action.value ? "on" : "off");
        break;
      }
    }
  }
  return noted ? "" : say(Phrase::kNotNoted, "Eso no lo pude apuntar.");
}

}  // namespace buddy
