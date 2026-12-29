// Replacing main.be from the web. Saving a script before running it left a
// buddy with no reflexes at the next restart (#65), and the first fix let a
// script block its own replacement: with a deinit() that crashes or hangs, or
// by flooding the bus so that the order to replace it was dropped. Both could
// only be cleared by reflashing.
#include <signal.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/wait.h>

#include <atomic>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <thread>

#define HAVE_BERRY 1
#define BUDDY_FLASH "reflex_flash"
#include "../components/berry_host/berry_host.cpp"

FakeTimer g_timer;
int g_wait_divisor = 1;
esp_reset_reason_t g_reason = ESP_RST_POWERON;
bool g_restarted = false;
esp_reset_reason_t esp_reset_reason() { return g_reason; }
void esp_restart() { g_restarted = true; }
int64_t esp_timer_get_time() {
  return std::chrono::duration_cast<std::chrono::microseconds>(
             std::chrono::steady_clock::now().time_since_epoch()).count();
}
// Sanitizer frames are far larger than the board's: give each thread plenty.
uint8_t* pxTaskGetStackStart(void*) {
  thread_local uint8_t* start = nullptr;
  uint8_t here;
  if (!start) start = &here - 1024 * 1024;
  return start;
}

namespace {
using namespace buddy;

constexpr char kMainScript[] = BUDDY_FLASH "/reflexes/main.be";

int failed = 0;
void check(bool ok, const std::string& what) {
  printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
  if (!ok) failed++;
}

std::string slurp(const char* path) {
  std::ifstream f(path);
  std::stringstream s;
  s << f.rdbuf();
  return s.str();
}
void put(const char* path, const std::string& text) { std::ofstream(path) << text; }

std::string says(const std::string& word) {
  return "buddy.on('touch.down', def (ev) buddy.say('" + word + "') end)\n";
}

std::string s_said, s_face;

// The bus task, for as long as the call waits for it.
ReloadResult upload(const std::string& script) {
  put(kStagedScript, script);
  std::atomic<bool> done{false};
  std::thread bus_task([&] {
    while (!done) if (!bus().pump()) std::this_thread::yield();
  });
  ReloadResult r = reflexes_replace();
  done = true;
  bus_task.join();
  return r;
}

std::string touched() {
  for (int i = 0; i < 5; i++) bus().pump();
  s_said.clear();
  bus().publish("touch.down");
  for (int i = 0; i < 5; i++) bus().pump();
  return s_said;
}

// In a child, because the old script takes the process down.
void survives_old_script(const char* what, const std::string& old) {
  put(kMainScript, old);
  fflush(stdout);
  const pid_t pid = fork();
  if (pid == 0) {
    const rlimit no_core = {0, 0};
    setrlimit(RLIMIT_CORE, &no_core);
    freopen("/dev/null", "w", stderr);
    berry_host_start(kMainScript);
    alarm(3);
    upload(says("new"));
    _exit(0);
  }
  int status = 0;
  waitpid(pid, &status, 0);
  check(!(WIFEXITED(status) && WEXITSTATUS(status) == 0), std::string(what) + " takes the board down");
  check(slurp(kMainScript) == says("new"), "and the next boot finds the new script");
}

// Comparing nested lists that share their parts takes exponential time inside
// one native call, where vm_guard has no say. From the event after boot.ready
// it blocked every upload, at every boot.
constexpr char kStuckInCall[] =
    "var a = [1], b = [1]\n"
    "for i: 1..6 var x = [], y = [] for j: 1..64 x.push(a) y.push(b) end a = x b = y end\n"
    "buddy.on('boot.ready', def (ev) buddy.emit('x.go', '') end)\n"
    "buddy.on('x.go', def (ev) var c = a == b end)\n";
// Here the host's own be_pushstring runs the collector, outside vm_guard. When it
// runs depends on the size of the heap: if this test fails after the prelude grew,
// change the size of `pad`.
constexpr char kStuckInDeinit[] =
    "class A def deinit() while true end end end\n"
    "var pad = 'x' for i: 1..10 pad += pad end\n"
    "buddy.on('boot.ready', def (ev) A() buddy.emit('x.go', '') end)\n"
    "buddy.on('x.go', def (ev) buddy.emit('x.go', pad) end)\n";

// main.be asks for a pack that takes the board down: the next boot must not run
// main.be, or it would ask again, for ever.
void asked_for_it() {
  put(kMainScript, "buddy.on('boot.ready', def (ev) buddy.pack_load('b') end)\n");
  put(BUDDY_FLASH "/b.be", "class A def deinit() while true end end end\na = A()\nraise 'x', 'y'\n");
  fflush(stdout);
  const pid_t pid = fork();
  if (pid == 0) {
    alarm(20);
    reflexes_on_pack_load([](const std::string&) {
      std::string e;
      reflexes_switch(BUDDY_FLASH "/b.be", [] { return true; }, &e);
    });
    berry_host_start(kMainScript);
    bus().publish("boot.ready");
    std::thread([] { while (true) bus().pump(); }).detach();
    std::this_thread::sleep_for(std::chrono::seconds(2));
    if (!s_candidate) _exit(1);
    trial_expired(nullptr);
    g_reason = ESP_RST_SW;
    _exit(g_restarted && trial_failed() ? 0 : 2);
  }
  int status = 0;
  waitpid(pid, &status, 0);
  check(WIFEXITED(status) && WEXITSTATUS(status) == 0, "a pack that main.be asked for hangs: main.be is left out");
}

// How the next boot sees it: `then` runs in a child after another pack was chosen.
void new_pack(const char* what, LastBoot expected, void (*then)()) {
  put(kMainScript, says("old"));
  put(BUDDY_FLASH "/b.be", says("b"));
  fflush(stdout);
  const pid_t pid = fork();
  if (pid == 0) {
    alarm(20);
    berry_host_start(kMainScript);
    std::string e;
    if (!reflexes_switch(BUDDY_FLASH "/b.be", [] { return true; }, &e)) _exit(100);
    g_reason = ESP_RST_PANIC;
    then();
    // reflexes_last_boot() answers once for each boot, and this process had one.
    _exit(static_cast<int>(read_last_boot()));
  }
  int status = 0;
  waitpid(pid, &status, 0);
  check(WIFEXITED(status) && WEXITSTATUS(status) == static_cast<int>(expected), what);
}

void replaces_stuck_script(const char* what, const char* script) {
  put(kMainScript, script);
  fflush(stdout);
  const pid_t pid = fork();
  if (pid == 0) {
    alarm(20);
    g_wait_divisor = 20;
    static std::atomic<int> events{0};
    bus().subscribe("*", [](const Event&) { events++; });
    berry_host_start(kMainScript);
    bus().publish("boot.ready");
    std::thread([] { while (true) bus().pump(); }).detach();
    for (int before = -1; before != events || !s_settling;) {
      before = events;
      std::this_thread::sleep_for(std::chrono::milliseconds(300));
    }
    trial_expired(nullptr);   // it settles, as if nothing were wrong
    put(kStagedScript, says("new"));
    if (reflexes_replace().status != ReloadStatus::kStuck) _exit(1);
    if (!g_timer.armed) _exit(2);
    // Decided: neither another upload nor a late boot.ready calls it off.
    put(kStagedScript, "nope(");
    if (reflexes_replace().status != ReloadStatus::kStuck) _exit(4);
    trial_settle();
    if (s_settling) _exit(5);
    trial_expired(nullptr);
    g_reason = ESP_RST_SW;
    _exit(g_restarted && trial_failed() ? 0 : 3);
  }
  int status = 0;
  waitpid(pid, &status, 0);
  check(WIFEXITED(status) && WEXITSTATUS(status) == 0, std::string(what) + ": left out of the next boot");
}

}  // namespace

int main() {
  alarm(90);   // a lost wake-up would wait for ever
  mkdir(BUDDY_FLASH, 0755);
  mkdir(BUDDY_FLASH "/reflexes", 0755);

  survives_old_script("deinit() that raises", "class A def deinit() raise 'x', 'y' end end\na = A()\n");
  survives_old_script("deinit() that never ends", "class A def deinit() while true end end end\na = A()\n");
  replaces_stuck_script("stuck in a native call", kStuckInCall);
  replaces_stuck_script("stuck in a deinit() run by the collector", kStuckInDeinit);

  asked_for_it();

  new_pack("a pack that crashes right after it is chosen", LastBoot::kNewPackFailed, [] {});
  new_pack("one that hangs", LastBoot::kNewPackFailed, [] {
    s_settling = false;
    trial_expired(nullptr);
    g_reason = ESP_RST_SW;
  });
  new_pack("a crash once it settled is not its fault", LastBoot::kFine, [] { trial_expired(nullptr); });
  new_pack("nor is the owner restarting the board", LastBoot::kFine, [] { g_reason = ESP_RST_SW; });
  new_pack("reflexes uploaded to it answer for themselves", LastBoot::kReflexesFailed, [] { upload(says("c")); });
  // It blamed the pack in use, hours later, and went back to the one before it.
  new_pack("one that settled and then asks for a bad one", LastBoot::kReflexesFailed, [] {
    trial_expired(nullptr);
    s_asked_by_script = true;
    trial_begin_candidate();
  });
  new_pack("one that settled and is stuck when its reflexes are replaced", LastBoot::kReflexesFailed, [] {
    trial_expired(nullptr);
    trial_begin(kStuckRestartUs);
  });
  new_pack("but not the ones it refused", LastBoot::kNewPackFailed, [] { upload("nope("); });

  bus().subscribe("speech.say", [](const Event& ev) { s_said += ev.payload; });
  bus().subscribe("face.emotion", [](const Event& ev) { s_face = ev.payload; });
  put(kMainScript, says("A"));
  put(kStagedScript, "left over");
  berry_host_start(kMainScript);
  check(access(kStagedScript, F_OK) != 0, "a left-over upload is removed at boot");
  check(touched() == "A", "boot script runs");
  ReloadResult r = upload("nope(");
  check(r.status == ReloadStatus::kRefused && s_trial == kOnTrial && !s_settling && g_timer.armed,
        "a refusal before boot.ready keeps the boot trial");
  bus().publish("boot.ready");
  bus().pump();
  trial_expired(nullptr);

  r = upload(says("B"));
  check(r.status == ReloadStatus::kLoaded && touched() == "B" && slurp(kMainScript) == says("B"),
        "a good script replaces the old one");

  // Refused within B's own trial: B still has to answer for a crash.
  r = upload("def x(");
  check(r.status == ReloadStatus::kRefused && r.error.rfind("string:1: ", 0) == 0, "syntax error: " + r.error);
  check(s_trial == kOnTrial && g_timer.armed, "a refusal keeps the previous trial");
  trial_expired(nullptr);
  check(s_trial == 0 && !g_restarted, "and it settles");

  std::string long_text = "a";
  for (int i = 0; i < 300; i++) long_text += "ñ";
  const std::string bad[] = {
      "x = 1\nnope()", "raise 'x', 'boom'", "while true end", "import nothere",
      "buddy.face.emotion('angry')\nraise 'x', 'after acting'",
      "for i: 0..99 buddy.emit('x.y', '') end\nraise 'x', 'after a flood'",
      "raise 'x', '" + long_text + "'",
  };
  for (const std::string& script : bad) {
    r = upload(script);
    check(r.status == ReloadStatus::kRefused && !r.error.empty() && touched() == "B" &&
              slurp(kMainScript) == says("B") && s_trial == 0 && !g_timer.armed &&
              access(kStagedScript, F_OK) != 0,
          "refused: " + r.error.substr(0, 60));
  }
  check(r.error.size() == 255, "a long error is cut between characters");
  check(s_face.empty(), "a refused script does not reach the face");

  r = upload(std::string("\0", 1) + says("Z"));
  check(r.status == ReloadStatus::kRefused && touched() == "B", "a NUL byte");
  r = upload(std::string(kMaxScriptBytes + 1, '#'));
  check(r.status == ReloadStatus::kNotSaved && touched() == "B", "over the limit");
  r = upload("for i: 0..99 buddy.emit('x.y', '') end\n" + says("C"));
  check(r.status == ReloadStatus::kLoaded && touched() == "C", "a script that floods while loading");
  check(s_face.empty(), "nor when the next one is accepted");
  r = upload("buddy.face.emotion('happy')\n" + says("C"));
  touched();
  check(s_face == "happy", "an accepted script does");

  // Every event fills the queue, so the wake-up is usually dropped.
  r = upload("buddy.on('*', def (ev) for i: 1..64 buddy.emit('x.y', '') end end)\n");
  check(r.status == ReloadStatus::kLoaded, "a script that floods the bus for good");
  bus().publish("touch.down");
  int replaced = 0;
  for (int i = 0; i < 20; i++) {
    r = upload("buddy.on('*', def (ev) for i: 1..64 buddy.emit('x.y', '') end end)\n");
    replaced += r.status == ReloadStatus::kLoaded;
  }
  check(replaced == 20, "is replaced every time");
  check(upload(says("D")).status == ReloadStatus::kLoaded && touched() == "D", "and for a quiet one");

  // The filesystem fails after the script ran.
  unlink(kMainScript);
  mkdir(kMainScript, 0755);
  r = upload(says("E"));
  check(r.status == ReloadStatus::kNotSaved && touched() == "D", "not saved means not running");
  rmdir(kMainScript);

  // The buddy changed its pack while the upload was on its way.
  put(kStagedScript, says("W"));
  {
    std::atomic<bool> done{false};
    std::thread bus_task([&] { while (!done) if (!bus().pump()) std::this_thread::yield(); });
    r = reflexes_replace([] { return false; });
    done = true;
    bus_task.join();
  }
  check(r.status == ReloadStatus::kOtherPack && touched() == "D" && access(kStagedScript, F_OK) != 0,
        "an upload for another pack");

  // An accepted upload goes where save_to says, and from then on that is the one.
  static bool nowhere = true;
  s_save_to = [](std::string* to) { *to = BUDDY_FLASH "/own/main.be"; return !nowhere; };
  put(kMainScript, says("D"));
  r = upload(says("E"));
  check(r.status == ReloadStatus::kNotSaved && touched() == "D", "nowhere to save it: not running");
  nowhere = false;
  r = upload(says("E"));
  check(r.status == ReloadStatus::kLoaded && touched() == "E" && slurp(kMainScript) == says("D") &&
            slurp(BUDDY_FLASH "/own/main.be") == says("E") && s_main == BUDDY_FLASH "/own/main.be",
        "saved in the owner's pack, and the factory one untouched");
  r = upload("nope(");
  check(r.status == ReloadStatus::kRefused && touched() == "E", "a refusal asks for no place");
  check(upload(says("D")).status == ReloadStatus::kLoaded, "back to D");

  // Nobody pumps: the upload is withdrawn and cannot be applied later.
  g_wait_divisor = 100;
  put(kStagedScript, says("F"));
  check(reflexes_replace().status == ReloadStatus::kBusy && touched() == "D", "busy bus: withdrawn");
  g_wait_divisor = 1;

  // Taken in time, but slower than the wait: the answer is still the real one.
  g_wait_divisor = 40;
  r = upload("while true end");
  check(r.status == ReloadStatus::kRefused && r.error == "ran too long", "waits for a job that started");
  g_wait_divisor = 1;
  r = upload("nope(");
  check(r.error.rfind("string:1: ", 0) == 0, "and the next answer is its own");

  // The reflexes every board ships with, when the brain does not answer.
  std::string line;
  bus().subscribe("speech.line", [&line](const Event& ev) { line = "<" + ev.payload + ">"; });
  check(upload("buddy.line('sad')\nbuddy.line()\n" + says("H")).status == ReloadStatus::kLoaded, "buddy.line");
  touched();
  check(line == "<>", "with no name it is for the face it is wearing");
  r = upload(slurp("../../packs/zero/reflexes/main.be"));
  check(r.status == ReloadStatus::kLoaded, "packs/zero loads " + r.error);
  auto after = [&](std::vector<Event> events) {
    s_said.clear(); s_face.clear(); line.clear();
    for (Event& ev : events) bus().publish(std::move(ev));
    for (int i = 0; i < 5; i++) bus().pump();
    return s_face + line + s_said;
  };
  check(after({{"touch.pet", ""}, {"brain.error", "offline"}}) == "happy<happy>", "a caress is answered in character");
  check(after({{"touch.pet", ""}, {"brain.error", "no_key"}}) == "sleepyTodavía no tengo cerebro.", "without a key it says so");
  check(after({{"touch.pet", ""}, {"brain.error", "auth"}}) == "sadMi clave no sirve.", "nor hides a bad key");
  // And its text is only shown: a stranger wrote it, and saying it is paid for.
  check(after({{"nfc.text", "hola"}, {"brain.error", "offline"}}) == "sadNo pude pensar eso.", "a card gets an explanation");
  check(after({{"touch.poke", ""}, {"touch.poke", ""}, {"touch.poke", ""}}) == "angry<angry>", "three pokes");

  // Another pack: its reflexes, only if they load and the rest of it is accepted.
  const auto load = [](const std::string& script, bool accepted, std::string* error) {
    put(BUDDY_FLASH "/other.be", script);
    return reflexes_switch(BUDDY_FLASH "/other.be", [=] { return accepted; }, error);
  };
  std::string error;
  check(upload(says("P")).status == ReloadStatus::kLoaded && touched() == "P", "a pack with its reflexes");
  const std::string its_main = s_main;
  check(!load("nope(", true, &error) && !error.empty() && touched() == "P", "a pack that does not load: " + error);
  check(!load("while true end", true, &error) && error == "ran too long" && touched() == "P", "one that hangs");
  check(!load(std::string(kMaxScriptBytes + 1, '#'), true, &error) && !error.empty(), "one too big");
  s_face.clear();
  check(!load("buddy.face.emotion('angry')\n" + says("Q"), false, &error) && error.empty() && touched() == "P" &&
            s_face != "angry" && s_main == its_main,
        "one that is not accepted leaves no trace");
  check(load(says("Q"), true, &error) && touched() == "Q" && s_main == BUDDY_FLASH "/other.be", "one that is");
  check(upload(says("R")).status == ReloadStatus::kLoaded, "an upload goes on working");
  unlink(BUDDY_FLASH "/none.be");
  check(reflexes_switch(BUDDY_FLASH "/none.be", [] { return true; }, &error) && touched().empty(),
        "a pack without reflexes does not keep the old ones");

  std::string look;
  bus().subscribe("face.look", [&look](const Event& ev) { look += ev.payload + ";"; });
  check(upload("buddy.face.look(40.7, -80)\nbuddy.face.look('x', nil)\nbuddy.face.look(nil, 5)\n" + says("L")).status == ReloadStatus::kLoaded,
        "buddy.face.look");
  touched();
  check(look == "40,-80;", "two whole numbers or nothing: " + look);
  check(upload(slurp("../../packs/zero/reflexes/main.be")).status == ReloadStatus::kLoaded, "zero again");
  check(after({{"pack.failed", "x"}}) == "sadNo pude con ese pack.", "and it says when a pack failed");

  // buddy.pack_load: once per event, after all of its handlers, and never in a loop.
  static std::string loads, script_of_next;
  static int in_script = 0;
  reflexes_on_pack_load([](const std::string& id) {
    in_script += s_in_script;
    loads += id + ".";
    put(BUDDY_FLASH "/next.be", script_of_next);
    std::string e;
    if (reflexes_switch(BUDDY_FLASH "/next.be", [] { return true; }, &e)) bus().publish("pack.changed", id);
  });
  const auto asks = [&](const std::string& next, const std::string& script) {
    loads.clear();
    script_of_next = next;
    std::string e;
    put(BUDDY_FLASH "/first.be", script);
    check(reflexes_switch(BUDDY_FLASH "/first.be", [] { return true; }, &e), "loads " + e);
    s_switched_us = 0;
    const std::string said = touched();
    for (int i = 0; i < 5; i++) bus().pump();
    return said;
  };
  const std::string twice = "buddy.on('touch.down', def (ev) buddy.pack_load('a') buddy.pack_load('b') end)\n" + says("after");
  check(asks(says("new"), twice) == "after" && loads == "b." && in_script == 0, "the last one asked for, after the handlers");
  check(touched() == "new", "and its reflexes answer the next event");
  const std::string loop = "buddy.on('pack.changed', def (ev) buddy.pack_load('c') end)\n";
  asks(loop, "buddy.on('touch.down', def (ev) buddy.pack_load('c') end)\n");
  check(loads == "c.", "packs that load each other stop");
  asks("", "buddy.pack_load('x')\nbuddy.pack_load(nil)\n");
  check(loads.empty(), "not while main.be loads");
  asks("", "buddy.on('touch.down', def (ev) buddy.pack_load('d') raise 'x', 'y' end)\n");
  check(loads == "d.", "also from a handler that then fails");
  asks("", "buddy.on('touch.down', def (ev) buddy.emit('pack.changed', 'x') buddy.emit('pack.failed', 'x') end)\n"
           "buddy.on('pack.*', def (ev) buddy.pack_load('e') end)\n");
  check(loads.empty(), "and pack.* is not a script's to say");
  // It would say that somebody saw the reminder on the screen, which is then erased.
  asks("", "buddy.on('nfc.tag', def (ev) buddy.pack_load('f') end)\n"
           "buddy.on('touch.down', def (ev) buddy.emit('touch.hold', '') buddy.emit('voice.thinking', '') end)\n"
           "buddy.on('touch.hold', def (ev) buddy.pack_load('e') end)\n"
           "buddy.on('voice.*', def (ev) buddy.pack_load('e') end)\n");
  check(loads.empty(), "nor a finger or a voice");

  // A hang while a candidate runs is not main.be's fault; after that, it is.
  trial_begin_candidate();
  g_reason = ESP_RST_PANIC;
  check(!trial_failed(), "nor is a crash");
  trial_expired(nullptr);
  check(g_restarted && s_trial == 0, "a candidate that hangs does not condemn main.be");
  s_candidate = false;
  upload(says("G"));
  g_reason = ESP_RST_PANIC;
  check(trial_failed(), "a crash after it was accepted does");

  printf(failed ? "%d FAILED\n" : "reflex replace: all tests passed\n", failed);
  return failed != 0;
}
