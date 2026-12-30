// An answer of Claude's with its actions, from the JSON to the notes in flash. The cases
// are the ones the reviews of the notes found.
#include <cstdio>
#include <string>

#include "actions.h"
#include "brain.h"
#include "brain_reply.h"
#include "bus.h"
#include "clock.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "home.h"
#include "notes.h"
#include "nvs.h"
#include "pack.h"
#include "reminders.h"
#include "timers.h"

std::map<std::string, std::string> g_nvs;
int g_nvs_writes_left = 1000000;
FakeTimer g_timer;
static int64_t s_now_us = 1000000;
int64_t esp_timer_get_time() { return s_now_us; }

static int s_timers = 0;
static int s_new_talks = 0;
static bool s_connected = false;
static std::string s_orders;
static std::vector<buddy::HomeAnswer> s_house;   // what it answers, in order
namespace buddy {
void home_prompt(std::string* out) { *out += "\n- home"; }
bool home_connected() { return s_connected; }
HomeAnswer home_ask(const std::string& sentence) {
  if (s_house.empty()) return {};
  s_orders += sentence + "|";
  const HomeAnswer answer = s_house.front();
  s_house.erase(s_house.begin());
  return answer;
}
void brain_new_talk() { s_new_talks++; }
std::string pack_phrase(Phrase) { return ""; }
static WallMinutes s_wall = 0;
bool clock_local(struct tm* out) { *out = wall_tm(s_wall); return s_wall != 0; }
bool clock_face(ClockText*) { return true; }
uint32_t timers_add(uint32_t) { return ++s_timers; }
bool timers_cancel(uint32_t) { return true; }
void timers_clear() {}
std::vector<TimerInfo> timers_list() { return {}; }
}  // namespace buddy

static int failed = 0;
static void check(bool ok, const char* what) {
  if (!ok) { failed++; std::printf("FAIL %s\n", what); }
}

// What is said, after doing them.
static std::string answer(const std::string& actions) {
  const std::string json = R"({"emotion":"happy","utterance":"Hecho.","actions":[)" + actions + "]}";
  buddy::OwnerReply reply;
  check(buddy::take_actions(json.c_str(), buddy::actions_run, &reply), "an answer");
  check(reply.event.find("actions") == std::string::npos, "the packs do not hear the actions");
  return reply.words;
}
static std::string act(const char* what, const std::string& value) {
  return std::string(R"({"do":")") + what + R"(","value":")" + value + "\"}";
}
static std::string notes() {
  std::string out;
  for (const buddy::Note& n : buddy::notes_list()) out += std::to_string(n.id) + n.text + "|";
  return out;
}
static bool asks() {
  std::string prompt;
  buddy::notes_prompt(&prompt);
  return prompt.find("good moment") != std::string::npos;
}

int main() {
  using namespace buddy;
  const std::string no = "Eso no lo pude apuntar.";

  // Flash that cannot be read: starting empty would write over what is there.
  g_nvs["all"] = "1\n1 Se llama Ana.\n";
  g_nvs_blobs_broken = true;
  notes_start();
  check(notes_add("otra") == NoteResult::kNotSaved && g_nvs["all"] == "1\n1 Se llama Ana.\n", "never written over");
  g_nvs_blobs_broken = false;
  stub_psram = 0;
  notes_start();
  check(notes_add("otra") == NoteResult::kNotSaved, "none without PSRAM");
  stub_psram = 1;
  g_nvs.clear();
  notes_start();

  check(answer(act("remember", "Se llama Ana.") + "," + act("remember", "Tiene un gato.")) == "Hecho." &&
            notes() == "1Se llama Ana.|2Tiene un gato.|", "two notes");
  check(actions_prompt().find("2. Tiene un gato.") != std::string::npos, "which go with the next question");

  // A correction, in either order, and it does not cut the conversation.
  answer(act("forget", "2") + "," + act("remember", "Tiene dos gatos."));
  answer(act("remember", "Tiene tres gatos.") + "," + act("forget", "2"));
  check(notes() == "1Se llama Ana.|2Tiene tres gatos.|" && s_new_talks == 0, "corrected in place");
  check(answer(act("forget", "2") + "," + act("remember", std::string(201, 'a'))) == no &&
            notes() == "1Se llama Ana.|2Tiene tres gatos.|", "a bad correction loses nothing");
  check(answer(act("forget", "9") + "," + act("remember", "Vive en Cali.")) == "Hecho." &&
            notes() == "1Se llama Ana.|2Tiene tres gatos.|3Vive en Cali.|", "of one that was gone");

  check(answer(act("forget", "3")) == "Hecho." && s_new_talks == 1, "forgotten, and out of the conversation");
  check(answer(act("forget", "3")) == "Eso no lo puedo hacer.", "not twice");

  // A note that nobody asked for took the timer with it.
  check(answer(act("remember", std::string(201, 'a')) + "," + act("timer", "600")) == no && s_timers == 1,
        "the rest is done when a note is refused");
  std::string cyrillic;
  for (int i = 0; i < 100; i++) cyrillic += "ж";
  check(answer(act("remember", cyrillic)) == "Hecho.", "100 letters in any alphabet");

  // Flash that says no: everything as it was, here and there.
  const std::string before = notes(), saved = g_nvs["all"];
  g_nvs_writes_left = 0;
  check(answer(act("remember", "Baila.")) == no && notes_clear() == NoteResult::kNotSaved &&
            notes() == before && g_nvs["all"] == saved, "nothing changed");
  g_nvs_writes_left = 1000000;

  while (notes_add("nota " + std::to_string(notes_list().size())) == NoteResult::kSaved) {}
  check(answer(act("remember", "Tiene cuatro gatos.") + "," + act("forget", "2")) == "Hecho." &&
            notes().find("2Tiene cuatro gatos.|") != std::string::npos, "corrected with the notes full");

  // It asked with every question: an answer without actions never counted.
  notes_clear();
  check(asks() && asks(), "until it is answered");
  answer("");
  notes_answered();
  check(!asks(), "and then not for hours");

  g_nvs.clear();   // the fake flash has one namespace, and the notes were in it
  reminders_load();
  const std::string cannot = "Eso no lo puedo hacer.";
  check(answer(act("reminder", "2026-12-30 08:00 Llamar")) == "No sé qué hora es. Mira la página Acciones.",
        "not without knowing the hour");
  wall_parse("2026-12-29 21:00", &s_wall);
  const auto reminders = [] {
    std::string out;
    for (const Reminder& r : reminders_list()) out += std::to_string(r.id) + " " + wall_text(r.when) + r.text + "|";
    return out;
  };
  const size_t about = notes_list().size();
  check(answer(act("reminder", "2026-12-30 08:00 Llamar")) == "Hecho." && reminders() == "1 2026-12-30 08:00Llamar|" &&
            notes_list().size() == about, "a reminder, and no note");
  check(actions_prompt().find("1. 2026-12-30 08:00 Llamar") != std::string::npos, "which goes with the next question");
  check(answer(act("reminder", "2026-12-29 20:00 Tarde")) == cannot, "not for an hour that is gone");
  check(answer(act("unremind", "1") + "," + act("reminder", "2026-12-29 08:00 Llamar")) == cannot &&
            reminders() == "1 2026-12-30 08:00Llamar|", "a bad change loses nothing");
  check(answer(act("reminder", "2026-12-30 09:00 Llamar") + "," + act("unremind", "1")) == "Hecho." &&
            reminders() == "2 2026-12-30 09:00Llamar|", "changed, in either order");
  check(answer(act("unremind", "7") + "," + act("reminder", "2026-12-30 10:00 Otra")) == "Hecho.", "of one that was told");
  check(answer(act("unremind", "7")) == cannot, "nothing to cancel");

  // Two of them moved in one answer. One after the other, the first two were a change and
  // the rest went by itself: a bad hour in the last one had already lost its reminder.
  const std::string both = "2 2026-12-30 09:00Llamar|3 2026-12-30 10:00Otra|";
  check(reminders() == both && answer(act("unremind", "2") + "," + act("reminder", "2026-12-30 11:00 Llamar") + "," +
            act("unremind", "3") + "," + act("reminder", "2026-12-29 11:00 Otra")) == cannot && reminders() == both,
        "two changes, all or nothing");
  check(answer(act("unremind", "2") + "," + act("unremind", "3") + "," + act("reminder", "2026-12-29 11:00 Las dos")) ==
            cannot && reminders() == both, "two into one, the same");
  for (int i = 0; i < 18; i++) answer(act("reminder", "2026-12-31 10:00 " + std::to_string(i)));
  check(answer(act("reminder", "2026-12-31 10:00 mas")) == "No me caben más recordatorios.", "full");
  check(answer(act("unremind", "2") + "," + act("unremind", "3") + "," + act("reminder", "2026-12-31 11:00 a") + "," +
               act("reminder", "2026-12-31 11:00 b")) == "Hecho.", "with it full, two for two");

  using State = HomeAnswer::State;
  const auto offered = [] {
    for (const std::string& name : actions_names()) if (name == "home") return true;
    return false;
  };
  check(!offered() && actions_prompt().find("- home") == std::string::npos, "no house, no orders");
  s_connected = true;
  check(offered() && actions_prompt().find("- home") != std::string::npos, "with one");
  const std::string order = act("home", "apaga la sala"), question = act("home", "qué luces están encendidas");
  s_timers = 0;
  s_house = {{State::kDone, "Apagada"}};
  check(answer(order + "," + act("timer", "600")) == "Hecho." && s_timers == 1 && s_orders == "apaga la sala|",
        "done: Claude's words");
  s_house = {{State::kSaid, "Sala y Patio"}, {State::kDone, ""}, {State::kSaid, "Son 20 grados."}};
  check(answer(question + "," + order + "," + question + "," + act("timer", "60")) == "Sala y Patio. Son 20 grados. Lo demás quedó hecho." &&
            s_timers == 2, "a question: the house's words, and the rest is done");
  s_house = {{State::kRefused, "No conozco esa luz"}, {State::kDone, ""}};
  check(answer(order + "," + order + "," + act("timer", "60")) == "No conozco esa luz. Lo demás no lo hice." && s_house.size() == 1 && s_timers == 2,
        "nothing goes on after a failure");
  const std::pair<State, const char*> failures[] = {
      {State::kPartly, "En la casa no todo hizo caso: Patio"}, {State::kUnsent, "Eso no lo puedo hacer."}, {State::kSilent, "Home Assistant no me contesta."},
      {State::kStrange, "Home Assistant no me contesta."}, {State::kUnset, "Eso no lo puedo hacer."},
      {State::kNoEntry, "Home Assistant no acepta mi clave. Mira la página Acciones."}};
  for (const auto& [state, words] : failures) {
    s_house = {{state, state == State::kPartly ? "Patio" : ""}};
    check(answer(order) == words, words);
  }
  // Each of these left something out: an answer, or that the reminder was already set.
  s_house = {{State::kSaid, "Sala encendida"}};
  check(answer(question + "," + act("forget", "99")) == "Sala encendida. " + cannot, "the answer stays");
  s_house = {{State::kDone, ""}};
  check(answer(order + "," + act("forget", "99")) == cannot + " Lo demás quedó hecho.", "what was done is told");
  answer(act("unremind", std::to_string(reminders_list().front().id)));
  s_house = {{State::kSilent, ""}};
  check(answer(act("reminder", "2026-12-31 12:00 z") + "," + order) ==
            "Home Assistant no me contesta. Lo demás quedó hecho.", "so nobody sets it twice");
  answer(act("unremind", std::to_string(reminders_list().front().id)));
  s_house = {{State::kSilent, ""}};
  check(answer(act("reminder", "2026-12-31 12:00 y") + "," + order + "," + act("timer", "600")) ==
            "Home Assistant no me contesta. De lo demás, hice solo una parte.", "some of it");
  notes_clear();
  s_house = {{State::kSilent, ""}};
  answer(order + "," + act("remember", "Tiene un gato."));
  check(notes_list().size() == 1, "a note does not depend on the house");
  s_orders.clear();
  s_house = {{State::kDone, ""}};
  check(answer(act("home", "abre el garaje")) == "Puertas, garajes y alarmas, mejor tú." && s_orders.empty(),
        "it does not reach the house");
  s_house = {{State::kRefused, ""}};
  check(answer(order) == cannot, "a refusal without words");
  s_house = {{State::kSaid, "Nada encendido"}};
  check(answer(act("remember", std::string(201, 'a')) + "," + question) == "Nada encendido. " + no, "the answer, and the note that did not fit");

  // Every name offered to Claude is one that is understood.
  for (const std::string& name : actions_names()) {
    const char* value = name == "clock" ? "on" : name == "reminder" ? "2026-12-30 08:00 x" : "1";
    cJSON* list = cJSON_Parse(("[" + act(name.c_str(), value) + "]").c_str());
    std::vector<Action> out;
    check(actions_parse(list, &out), name.c_str());
    cJSON_Delete(list);
  }
  std::printf(failed ? "%d FAILED\n" : "owner actions: all tests passed\n", failed);
  return failed != 0;
}
