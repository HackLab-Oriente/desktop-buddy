// What the owner asked to be told. The date comes from a model, the words too, and both
// are read from flash at every boot.
#include <cstdio>
#include <cstring>
#include <string>

#include "bus.h"
#include "clock.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "nvs.h"
#include "reminder_set.h"
#include "reminder_text.h"
#include "reminders.h"

using namespace buddy;
using R = ReminderResult;

std::map<std::string, std::string> g_nvs;
int g_nvs_writes_left = 1000000;
FakeTimer g_timer;
int64_t esp_timer_get_time() { return 0; }

static WallMinutes s_now = 0;   // 0: it does not know
bool buddy::clock_local(struct tm* out) {
  *out = wall_tm(s_now);
  return s_now != 0;
}

static int failed = 0;
#define CHECK(c) do { if (!(c)) { failed++; std::printf("FAIL %d  %s\n", __LINE__, #c); } } while (0)

static WallMinutes at(const char* s) {
  WallMinutes out = 0;
  if (!wall_parse(s, &out)) { failed++; std::printf("FAIL not a time: %s\n", s); }
  return out;
}

static void calendar() {
  CHECK(at("2026-12-30 08:00") == static_cast<WallMinutes>(1798617600 / 60));
  const struct tm t = wall_tm(at("2028-02-29 23:59"));
  CHECK(t.tm_year == 128 && t.tm_mon == 1 && t.tm_mday == 29 && t.tm_hour == 23 && t.tm_min == 59 && t.tm_wday == 2);
  // Every day there can be, against the C library.
  for (WallMinutes m = at("2024-01-01 00:00"); m < at("2099-12-31 00:00"); m += 1440) {
    const time_t s = static_cast<time_t>(m) * 60;
    struct tm c;
    gmtime_r(&s, &c);
    const struct tm ours = wall_tm(m);
    if (ours.tm_year != c.tm_year || ours.tm_mon != c.tm_mon || ours.tm_mday != c.tm_mday ||
        ours.tm_wday != c.tm_wday || wall_minutes(ours) != m || at(wall_text(m).c_str()) != m) {
      CHECK(!"a day");
      break;
    }
  }
  WallMinutes out;
  for (const char* bad : {"", "2026-12-30", "2026-12-30T08:00", "2026-12-30 8:00", "2026-02-30 08:00",
                          "2027-02-29 08:00", "2026-13-01 08:00", "2026-00-10 08:00", "2026-01-00 08:00",
                          "2026-12-30 24:00", "2026-12-30 08:60", "1999-12-30 08:00", "2100-01-01 08:00",
                          "2026-12-30 08:00 ", "2026-12-3a 08:00", "-026-12-30 08:00", "+20            "})
    CHECK(!wall_parse(bad, &out));
}

static void the_set() {
  ReminderSet set;
  CHECK(set.add(100, 300, " b\n") == R::kSaved && set.add(100, 200, "a") == R::kSaved);
  CHECK(set.size() == 2 && std::string(set.text(0)) == "a" && std::string(set.text(1)) == "b" && set.id(0) == 2);
  CHECK(set.add(100, 200, "a") == R::kSaved && set.size() == 2);   // not twice
  CHECK(set.add(100, 98, "x") == R::kPast && set.add(100, 5, "x") == R::kPast);
  for (const std::string& bad : {std::string(), std::string(" "), std::string("a\nb"), std::string("\xC3"),
                                 std::string(ReminderSet::kMaxText + 1, 'a')})
    CHECK(set.add(100, 200, bad) == R::kBad);
  CHECK(set.due(199) == 2 && set.due(200) == 0);
  set.tell(0);   // and it stays, without hiding the next one
  CHECK(set.due(299) == 2 && set.due(300) == 1 && set.size() == 2 && set.told(0) && !set.told(1));
  CHECK(set.add(100, 200, "a") == R::kSaved && set.size() == 3 && set.cancel(3) == R::kSaved);   // again, after it was told
  CHECK(set.change({9}, 100, {}) == R::kNotFound && set.change({9}, 100, {{500, "c"}}) == R::kSaved);
  CHECK(set.change({4}, 100, {{50, "c"}}) == R::kPast);
  while (set.size() < ReminderSet::kMax) CHECK(set.add(100, 1000 + set.size(), std::string(ReminderSet::kMaxText, 'z')) == R::kSaved);
  CHECK(set.add(100, 5000, "one more") == R::kFull);
  CHECK(set.change({1}, 100, {{5000, "changed with no room"}}) == R::kSaved && set.size() == ReminderSet::kMax);
  CHECK(set.cancel(77) == R::kNotFound && set.cancel(0) == R::kNotFound);
}

static void saved() {
  const WallMinutes now = at("2026-12-29 12:00");
  ReminderSet set, back;
  set.add(now, at("2026-12-30 08:00"), "Llamar a mamá");
  set.add(now, at("2026-12-29 20:00"), "7 cosas");
  CHECK(set.save() == "2\n2 2026-12-29 20:00 7 cosas\n1 2026-12-30 08:00 Llamar a mamá\n");
  back.load(set.save());
  CHECK(back.save() == set.save());
  for (const std::string& odd : {std::string(), std::string("x"), std::string("5"), std::string(4000, '9'), std::string(4000, '\n'),
                                 std::string("1\n1 2026-12-30 08:00"), std::string("1\n1 2026-12-30 08:00 "),
                                 std::string("1\n1 2026-02-30 08:00 a"), std::string("1\n0 2026-12-30 08:00 a"),
                                 std::string("1\n1 2026-12-30 08:00 \xC3\n"), std::string("1\n1  2026-12-30 08:00 a")}) {
    back.load(odd);
    CHECK(back.size() == 0);
  }
  std::string many = "1\n";
  for (int i = 1; i < 60; i++) many += std::to_string(i) + " 2026-12-30 08:00 a" + std::to_string(i) + "\n";
  back.load(many);
  CHECK(back.size() == ReminderSet::kMax);
}

static std::string s_told;
static std::string s_gone;
static uint32_t s_id = 0;
static bool s_cancel_it = false;
static void tell(const Reminder& r, bool late) {
  s_told += r.text + (late ? " late|" : "|");
  s_id = r.id;
  if (s_cancel_it) reminders_change({r.id}, {});
  s_cancel_it = false;
}
static void gone(uint32_t id) { s_gone += std::to_string(id) + "|"; }
static R add(WallMinutes when, const std::string& text) { return reminders_change({}, {{when, text}}); }
static std::string prompt() {
  std::string out;
  reminders_prompt(&out);
  CHECK(out.size() <= reminders_prompt_size());   // growing it takes twice as much
  return out;
}
static bool has(const std::string& all, const char* part) { return all.find(part) != std::string::npos; }
static int s_events = 0;
static void second() {
  g_timer.callback(nullptr);
  bus().pump();
}

static void through_a_day() {
  bus().subscribe("timer.reminder", [](const Event& ev) { s_events += ev.payload.empty(); });
  stub_psram = 0;
  reminders_load();
  CHECK(add(1, "a") == R::kNoClock);
  s_now = at("2026-12-29 12:00");
  CHECK(add(s_now + 1, "a") == R::kNotSaved);
  stub_psram = 1;
  // Flash that cannot be read is never written over.
  g_nvs["all"] = "1\n1 2026-12-29 20:00 de antes\n";
  g_nvs_blobs_broken = true;
  reminders_load();
  CHECK(add(s_now + 1, "a") == R::kNotSaved && g_nvs["all"].find("de antes") != std::string::npos);
  g_nvs_blobs_broken = false;
  reminders_load();
  CHECK(reminders_list().size() == 1);

  reminders_start(tell, gone);
  second();
  CHECK(s_told.empty() && s_events == 0);
  CHECK(add(at("2026-12-29 20:00"), "a la vez") == R::kSaved);
  g_nvs_writes_left = 0;
  CHECK(add(at("2026-12-29 21:00"), "sin flash") == R::kNotSaved && reminders_list().size() == 2);
  CHECK(reminders_change({1}, {}) == R::kNotSaved && reminders_list().size() == 2);
  g_nvs_writes_left = 1000000;

  s_now = at("2026-12-29 19:59");
  second();
  CHECK(s_told.empty());
  s_now++;
  second();
  second();
  CHECK(s_told == "de antes|a la vez|" && s_events == 1);
  // Told is not seen: erased at its hour, one that a restart took off the screen was lost.
  CHECK(reminders_list().size() == 2 && reminders_list()[0].told && has(g_nvs["all"], "de antes"));
  CHECK(has(prompt(), "de antes (told just now, and not seen yet)"));
  reminders_seen(1);
  reminders_seen(1);
  CHECK(!has(g_nvs["all"], "de antes") && has(g_nvs["all"], "a la vez") && s_gone.empty());
  CHECK(has(prompt(), "set a new one: de antes"));   // "again in ten minutes"
  s_now += 16;
  CHECK(!has(prompt(), "de antes"));
  // A change that fails does not tell the others again.
  CHECK(reminders_change({2}, {{5, "x"}}) == R::kPast);
  second();
  CHECK(s_told == "de antes|a la vez|" && s_events == 1);
  // Cancelled in the page while it is on the screen.
  CHECK(reminders_change({2}, {}) == R::kSaved && s_gone == "2|" && g_nvs["all"] == "2\n");

  // The same, in the instant between the hour and the screen.
  s_gone.clear();
  s_cancel_it = true;
  CHECK(add(s_now, "a la vez que suena") == R::kSaved);
  second();
  CHECK(!s_gone.empty() && reminders_list().empty());

  // "In a minute", and the minute turned while Claude thought.
  s_told.clear();
  CHECK(add(s_now - 1, "ya") == R::kSaved);
  second();
  CHECK(s_told == "ya|");
  reminders_seen(s_id);
  s_events = 0;

  // Off at its hour: late, and only once it knows what time it is.
  s_told.clear();
  add(at("2026-12-30 08:00"), "tarde");
  s_now = 0;
  second();
  CHECK(s_told.empty());
  s_now = at("2026-12-31 09:00");
  second();
  CHECK(s_told == "tarde late|");
  reminders_seen(s_id);

  // The event was lost: it asks again, and not every second.
  s_told.clear();
  s_events = 0;
  add(at("2026-12-31 10:00"), "perdido");
  s_now = at("2026-12-31 10:00");
  for (size_t i = 0; i < Bus::kMaxQueued; i++) bus().publish("full");
  g_timer.callback(nullptr);
  bus().pump();
  CHECK(s_told.empty());
  for (int i = 0; i < 12; i++) second();
  CHECK(s_told == "perdido|" && s_events == 1);
  reminders_seen(s_id);

  // Flash that says no when it is seen: not twice while it is on, and again after that.
  s_told.clear();
  add(at("2026-12-31 11:00"), "una vez");
  s_now = at("2026-12-31 11:03");
  g_nvs_writes_left = 0;
  for (int i = 0; i < 30; i++) second();
  reminders_seen(s_id);
  for (int i = 0; i < 30; i++) second();
  g_nvs_writes_left = 1000000;
  CHECK(s_told == "una vez|" && reminders_list().empty() && has(g_nvs["all"], "una vez"));

  // The room set aside for the prompt is enough, full and with all of them told.
  for (size_t i = 0; i < ReminderSet::kMax; i++)
    CHECK(add(s_now + 1 + i, std::string(ReminderSet::kMaxText, 'a')) == R::kSaved);
  CHECK(has(prompt(), "2026-12-31 11:04 aaa"));
  s_now += 60;
  second();
  CHECK(has(prompt(), "aaa (told just now"));
}

int main() {
  calendar();
  the_set();
  saved();
  through_a_day();
  CHECK(reminder_text("llamar", "8:00", false) == "Recuerda: llamar");
  CHECK(reminder_text("llamar", "8:00", true) == "Aviso atrasado, 8:00: llamar");
  CHECK(reminder_text("a {time} {text}", "8:00", false, "{text} ({time})") == "a {time} {text} (8:00)");
  CHECK(reminder_text("llamar", "8:00", false, "¡Ey!") == "¡Ey! llamar");
  std::printf(failed ? "%d FAILED\n" : "reminders: all tests passed\n", failed);
  return failed != 0;
}
