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
  CHECK(set.add(100, 100, "x") == R::kPast && set.add(100, 5, "x") == R::kPast);
  for (const std::string& bad : {std::string(), std::string(" "), std::string("a\nb"), std::string("\xC3"),
                                 std::string(ReminderSet::kMaxText + 1, 'a')})
    CHECK(set.add(100, 200, bad) == R::kBad);
  CHECK(!set.due(199) && set.due(200));
  // A change that cannot be leaves the old one.
  CHECK(set.replace(2, 100, 50, "a") == R::kPast && set.replace(2, 100, 500, "") == R::kBad && set.size() == 2);
  CHECK(set.replace(9, 100, 500, "x") == R::kNotFound);
  CHECK(set.replace(2, 100, 500, "a") == R::kSaved && set.size() == 2 && set.when(1) == 500);
  while (set.size() < ReminderSet::kMax) CHECK(set.add(100, 1000 + set.size(), std::string(ReminderSet::kMaxText, 'z')) == R::kSaved);
  CHECK(set.add(100, 5000, "one more") == R::kFull);
  CHECK(set.replace(1, 100, 5000, "changed with no room") == R::kSaved && set.size() == ReminderSet::kMax);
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
static void tell(const Reminder& r, bool late) { s_told += r.text + (late ? " late|" : "|"); }
static int s_events = 0;
static void second() {
  g_timer.callback(nullptr);
  bus().pump();
}

static void through_a_day() {
  bus().subscribe("timer.reminder", [](const Event& ev) { s_events += ev.payload.empty(); });
  stub_psram = 0;
  reminders_load();
  CHECK(reminders_add(1, "a") == R::kNoClock);
  s_now = at("2026-12-29 12:00");
  CHECK(reminders_add(s_now + 1, "a") == R::kNotSaved);
  stub_psram = 1;
  // Flash that cannot be read is never written over.
  g_nvs["all"] = "1\n1 2026-12-29 20:00 de antes\n";
  g_nvs_blobs_broken = true;
  reminders_load();
  CHECK(reminders_add(s_now + 1, "a") == R::kNotSaved && g_nvs["all"].find("de antes") != std::string::npos);
  g_nvs_blobs_broken = false;
  reminders_load();
  CHECK(reminders_list().size() == 1);

  reminders_start(tell);
  second();
  CHECK(s_told.empty() && s_events == 0);
  CHECK(reminders_add(at("2026-12-29 20:00"), "a la vez") == R::kSaved);
  g_nvs_writes_left = 0;
  CHECK(reminders_add(at("2026-12-29 21:00"), "sin flash") == R::kNotSaved && reminders_list().size() == 2);
  CHECK(reminders_cancel(1) == R::kNotSaved && reminders_list().size() == 2);
  g_nvs_writes_left = 1000000;

  s_now = at("2026-12-29 19:59");
  second();
  CHECK(s_told.empty());
  s_now++;
  second();
  second();
  CHECK(s_told == "de antes|a la vez|" && s_events == 1 && g_nvs["all"] == "2\n" && reminders_list().empty());

  // Off at its hour: late, and only once it knows what time it is.
  s_told.clear();
  reminders_add(at("2026-12-30 08:00"), "tarde");
  s_now = 0;
  second();
  CHECK(s_told.empty());
  s_now = at("2026-12-31 09:00");
  second();
  CHECK(s_told == "tarde late|");

  // The event was lost: it asks again, and not every second.
  s_told.clear();
  s_events = 0;
  reminders_add(at("2026-12-31 10:00"), "perdido");
  s_now = at("2026-12-31 10:00");
  for (size_t i = 0; i < Bus::kMaxQueued; i++) bus().publish("full");
  g_timer.callback(nullptr);
  bus().pump();
  CHECK(s_told.empty());
  for (int i = 0; i < 12; i++) second();
  CHECK(s_told == "perdido|" && s_events == 1);

  // Flash that says no after telling it: not twice while it is on.
  s_told.clear();
  reminders_add(at("2026-12-31 11:00"), "una vez");
  s_now = at("2026-12-31 11:03");
  g_nvs_writes_left = 0;
  for (int i = 0; i < 30; i++) second();
  g_nvs_writes_left = 1000000;
  CHECK(s_told == "una vez|" && reminders_list().empty());

  // The room set aside for the prompt is enough: growing it takes twice as much.
  for (size_t i = 0; i < ReminderSet::kMax; i++)
    CHECK(reminders_add(s_now + 1 + i, std::string(ReminderSet::kMaxText, 'a')) == R::kSaved);
  std::string prompt;
  reminders_prompt(&prompt);
  CHECK(prompt.size() <= reminders_prompt_size());
  CHECK(prompt.find("2026-12-31 11:04 aaa") != std::string::npos);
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
