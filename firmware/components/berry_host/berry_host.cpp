#include "berry_host.h"
#include "bus.h"

#include <unistd.h>

#include "esp_log.h"

static const char* TAG = "berry";

#ifndef HAVE_BERRY

namespace buddy {
bool berry_host_start(const std::string&, bool (*)(std::string*)) {
  ESP_LOGW(TAG, "Berry not compiled in (submodule missing) — using C reflexes");
  return false;
}
ReloadResult reflexes_replace(const std::function<bool()>&) {
  unlink(kStagedScript);
  return {ReloadStatus::kNoBerry, ""};
}
bool reflexes_switch(const std::string&, const std::function<bool()>& accept, std::string*) {
  return accept();
}
void reflexes_on_pack_load(void (*)(const std::string&)) {}
LastBoot reflexes_last_boot() { return LastBoot::kFine; }
}  // namespace buddy

#else  // HAVE_BERRY

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include <sys/stat.h>

#include "berry.h"
#include "esp_attr.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "pack_sandbox.h"
#include "vm_guard.h"

namespace buddy {
namespace {

bvm* s_vm = nullptr;

std::string s_main;                     // the bus task's, once it runs
bool (*s_save_to)(std::string*) = nullptr;
constexpr size_t kMaxErrorBytes = 256;
constexpr size_t kMaxEventName = 64;
constexpr size_t kMaxPayload = 1024;
constexpr int64_t kScriptBudgetUs = 500 * 1000;

// main.be is on trial from before it runs until 10 s after boot.ready, and the
// same around every reload. If it crashes or hangs the board in that time, the
// next boot leaves it out so that the web UI can come up to replace it.
// vm_guard catches most scripts sooner and with a better message; this one is
// for the ways of getting stuck that nobody has listed.
constexpr uint32_t kOnTrial = 0xB0071009;
constexpr uint32_t kHung = 0xB007DEAD;
RTC_NOINIT_ATTR uint32_t s_trial;
// Next to kOnTrial or kHung: the reflexes came with a pack that had just been
// chosen, so the next boot can go back to the one before.
constexpr uint32_t kNewPack = 0xB0079ACC;
RTC_NOINIT_ATTR uint32_t s_new_pack;
esp_timer_handle_t s_trial_timer;
volatile bool s_settling = false;
std::atomic<bool> s_restarting{false};   // decided: no trial and no upload undoes it

// An upload is being tried. What it publishes is held back until it is
// accepted, so that a refused one leaves no trace on the face.
volatile bool s_candidate = false;
// main.be asked for it, with buddy.pack_load(). If it takes the board down, the
// next boot must not run main.be, or it would ask again, for ever.
volatile bool s_asked_by_script = false;
std::vector<Event> s_held;

// Boot waits up to 15 s for the network.
constexpr int64_t kBootTrialUs = 60 * 1000 * 1000;
constexpr int64_t kReloadTrialUs = 10 * 1000 * 1000;
constexpr int64_t kSettleUs = 10 * 1000 * 1000;
constexpr int64_t kStuckRestartUs = 1000 * 1000;   // time for the answer to leave

void trial_expired(void*) {
  if (s_settling) {
    // Both: a later trial, in this same boot, is not about that pack any more.
    s_trial = s_new_pack = 0;
    return;
  }
  // A candidate is not main.be yet, or has just become it and has not failed:
  // either way the next boot must load main.be, unless it was main.be's idea.
  s_trial = s_candidate && !s_asked_by_script ? 0 : kHung;
  ESP_EARLY_LOGE(TAG, "reflexes hung the board — restarting without them");
  esp_restart();
}

void trial_begin(int64_t limit_us) {
  if (!s_trial_timer) {
    esp_timer_create_args_t args = {};
    args.name = "reflex_trial";
    args.callback = trial_expired;
    if (esp_timer_create(&args, &s_trial_timer) != ESP_OK) return;
  }
  esp_timer_stop(s_trial_timer);
  s_settling = false;
  s_trial = kOnTrial;
  esp_timer_start_once(s_trial_timer, limit_us);
}

// Nothing is stuck. Handlers of the first events may still crash, so the
// marker stays a little longer.
void trial_settle() {
  if (!s_trial_timer || s_trial != kOnTrial || s_restarting) return;
  esp_timer_stop(s_trial_timer);
  s_settling = true;
  esp_timer_start_once(s_trial_timer, kSettleUs);
}

// The candidate answers for itself: a crash while s_trial is 0 costs main.be
// nothing. One that main.be asked for is on its account.
struct Trial {
  uint32_t marker;
  bool settling;
};
Trial trial_begin_candidate() {
  const Trial before = {s_trial, s_settling};
  trial_begin(kReloadTrialUs);
  s_candidate = true;
  if (!s_asked_by_script) s_trial = 0;
  return before;
}

// Refused: main.be goes back to whatever was left of its own trial.
void trial_restore(const Trial& before) {
  if (!s_trial_timer) return;
  esp_timer_stop(s_trial_timer);
  s_trial = 0;
  if (before.marker != kOnTrial) return;
  if (before.settling) {
    s_trial = kOnTrial;
    trial_settle();
  } else {
    trial_begin(kBootTrialUs);
  }
}

// Read once, at boot. A reset that is nobody's fault (flashing, a factory
// reset, a brownout) must not cost the owner their reflexes.
bool trial_failed() {
  if (s_trial == kHung) return esp_reset_reason() == ESP_RST_SW;
  if (s_trial != kOnTrial) return false;
  switch (esp_reset_reason()) {
    case ESP_RST_PANIC:
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:
      return true;
    default:
      return false;
  }
}

LastBoot read_last_boot() {
  const bool failed = trial_failed();
  const bool new_pack = s_new_pack == kNewPack;
  s_trial = s_new_pack = 0;
  return !failed ? LastBoot::kFine : new_pack ? LastBoot::kNewPackFailed : LastBoot::kReflexesFailed;
}

// Prefixes a reflex may not publish into. The registry already assigns these
// to firmware and to the web UI; this makes the ownership rule something the
// code enforces rather than something a document asks for.
//
// touch.hold is reserved by its full name, unlike the rest of touch.*: it
// closes the provisioning portal, and a reflex emitting it at boot would shut
// the only door to a buddy with no network, on every boot.
//
// touch.down too: it means that somebody saw the reminder on the screen, which is then
// erased.
//
// voice.*: with voice.idle it could hide that the microphone is open.
bool firmware_only(const char* name) {
  static const char* kReserved[] = {"system.", "config.", "boot.", "pack.", "timer.", "voice."};
  for (const char* p : kReserved)
    if (strncmp(name, p, strlen(p)) == 0) return true;
  return strcmp(name, "touch.hold") == 0 || strcmp(name, "touch.down") == 0;
}

int native_emit(bvm* vm) {
  if (be_top(vm) >= 1 && be_isstring(vm, 1)) {
    const char* name = be_tostring(vm, 1);
    const char* payload = (be_top(vm) >= 2 && be_isstring(vm, 2)) ? be_tostring(vm, 2) : "";
    if (firmware_only(name)) {
      ESP_LOGW(TAG, "reflex may not publish %.*s", (int)kMaxEventName, name);
    } else if (strnlen(name, kMaxEventName + 1) > kMaxEventName) {
      ESP_LOGW(TAG, "event name too long — dropped");
    } else {
      // Truncated rather than dropped: a long say is still a say. Not inside a
      // character, because a speech provider refuses text that is not UTF-8.
      size_t len = strnlen(payload, kMaxPayload);
      if (len == kMaxPayload)
        while (len > 0 && (payload[len] & 0xC0) == 0x80) len--;
      Event ev{name, std::string(payload, len)};
      if (!s_candidate) {
        bus().publish(std::move(ev));
      } else if (s_held.size() < Bus::kMaxQueued) {
        s_held.push_back(std::move(ev));
      }
    }
  }
  be_return_nil(vm);
}

// All of dispatch(), not only the guarded call: pushing its arguments can run
// the garbage collector, and that runs a script's deinit().
std::atomic<bool> s_in_script{false};

// The pack a handler asked for. The last one asked for during an event wins, and
// it is only looked at when all of its handlers are done.
std::string s_wanted_pack;
void (*s_use_pack)(const std::string&) = nullptr;
int64_t s_switched_us = 0;
// Two packs that load each other when they hear pack.changed would never stop.
constexpr int64_t kSwitchPauseUs = 3 * 1000 * 1000;

int native_pack_load(bvm* vm) {
  if (be_top(vm) >= 1 && be_isstring(vm, 1)) {
    const char* id = be_tostring(vm, 1);
    if (!s_in_script)
      ESP_LOGW(TAG, "pack_load works inside a handler, not while main.be loads");
    else
      s_wanted_pack.assign(id, strnlen(id, kMaxEventName));
  }
  be_return_nil(vm);
}

int native_log(bvm* vm) {
  if (be_top(vm) >= 1) ESP_LOGI(TAG, "script: %.256s", be_tostring(vm, 1));
  be_return_nil(vm);
}

// Prelude: the `buddy` API surface, in Berry itself. Handlers live in a
// Berry-side list; C only ever calls _dispatch(name, payload).
//
// say goes to speech.say, not face.say: the words the buddy says out loud are
// not the same thing as text on its screen: with a speaker they are spoken too.
// hint is the screen-only one.
//
// line is a sentence the pack wrote (or Markov made out of them) for an
// expression, or for the face it is wearing when called with none.
//
// Naming rule, learned the hard way: a verb means the same thing in Berry as
// it does on the bus. `say` used to publish brain.ask while `show` published
// face.say -- so "say" meant utter-these-words at one layer and ask-the-model
// at the other, and whichever you learned first taught you the other one
// backwards. Now: say = these exact words come out; ask = the brain decides
// what comes out.
constexpr char kPrelude[] = R"(
_handlers = []
buddy = module('buddy')
buddy.on = def (pattern, fn) _handlers.push([pattern, fn]) end
buddy.emit = def (name, payload) bz_emit(name, str(payload)) end
buddy.led = module('led')
buddy.led.mood = def (m) bz_emit('led.mood', m) end
buddy.face = module('face')
buddy.face.emotion = def (e) bz_emit('face.emotion', e) end
buddy.face.look = def (x, y) x = int(x) y = int(y) if x != nil && y != nil bz_emit('face.look', str(x) + ',' + str(y)) end end
buddy.say = def (text) bz_emit('speech.say', str(text)) end
buddy.line = def (expression) bz_emit('speech.line', expression == nil ? '' : str(expression)) end
buddy.hint = def (text) bz_emit('face.say', str(text)) end
buddy.ask = def (prompt) bz_emit('brain.ask', prompt) end
buddy.pack_load = def (id) bz_pack_load(str(id)) end
buddy.log = def (msg) bz_log(str(msg)) end

def _match(pattern, name)
  if pattern == '*' return true end
  var n = size(pattern)
  # Compared by index, not by slicing: pattern[n-2..] built a throwaway string
  # for every handler on every event -- 7 allocations and 662 bytes to decide
  # that nothing matches, which was the whole GC load at rest.
  if n >= 2 && pattern[n-1] == '*' && pattern[n-2] == '.'
    var plen = n - 1
    if size(name) < plen return false end
    return name[0..plen-1] == pattern[0..plen-1]
  end
  return pattern == name
end

def _dispatch(name, payload)
  # One map per matching handler, built lazily. Hoisting it out of the loop
  # allocates for events that match nothing -- which is most of them, since the
  # host subscribes to '*' -- and hands one mutable map to every handler.
  for h : _handlers
    if _match(h[0], name)
      h[1]({'name': name, 'payload': payload})
    end
  end
end
)";

std::string read_file(const char* path) {
  FILE* f = fopen(path, "r");
  if (!f) return "";
  std::string out;
  char buf[256];
  size_t n;
  while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
    if (out.size() + n > kMaxScriptBytes) {
      ESP_LOGW(TAG, "%s is over %d bytes — ignored", path, (int)kMaxScriptBytes);
      fclose(f);
      return "";
    }
    out.append(buf, n);
  }
  fclose(f);
  return out;
}

bool run(const char* code, const char* what, std::string* error) {
  int err = vm_guard_load(code);
  if (err == 0) err = vm_guard_call(0, kScriptBudgetUs);
  if (err != 0) {
    *error = vm_guard_error(err);
    if (error->size() > kMaxErrorBytes) {
      size_t n = kMaxErrorBytes;
      while (n > 0 && ((*error)[n] & 0xC0) == 0x80) n--;   // not mid-character
      error->resize(n);
    }
    ESP_LOGE(TAG, "%s failed: %s", what, error->c_str());
  }
  be_pop(s_vm, be_top(s_vm));
  return err == 0;
}

void use_vm(bvm* vm) {
  s_vm = vm;
  vm_guard_attach(vm);
}

// Makes a new VM the current one, without touching the one before. If it
// fails, the one before is current again.
bool load_vm(const std::string& script, std::string* error) {
  bvm* previous = s_vm;
  bvm* vm = be_vm_new();
  if (!vm) {
    *error = "no memory for the VM";
    ESP_LOGE(TAG, "%s", error->c_str());
    return false;
  }
  use_vm(vm);
  pack_sandbox_init(s_vm);
  be_regfunc(s_vm, "bz_emit", native_emit);
  be_regfunc(s_vm, "bz_log", native_log);
  be_regfunc(s_vm, "bz_pack_load", native_pack_load);

  if (run(kPrelude, "prelude", error) &&
      (script.empty() || run(script.c_str(), "main.be", error)))
    return true;

  be_vm_delete(vm);
  use_vm(previous);
  return false;
}

// Puts `script` in the place of the reflexes there are. `accept` saves whatever
// makes it the one of the next boot. False: nothing changed, and `error` is empty
// if it was `accept` that refused.
//
// The order is the point. The script runs before it is saved: saved first, a
// broken one worked until the next restart and then left no reflexes at all.
// And it is saved before the old VM goes: deleting that one runs its deinit()
// unguarded, so it can crash or hang the board, and the next boot has to find
// the new script or the old one could never be replaced.
bool swap_vm(const std::string& script, bool new_pack, const std::function<bool()>& accept,
             std::string* error) {
  if (script.find('\0') != std::string::npos) {   // Berry would stop reading there
    *error = "the script contains a NUL byte";
    return false;
  }
  bvm* previous = s_vm;
  const Trial trial = trial_begin_candidate();
  bool ok = load_vm(script, error);
  if (ok && !accept()) {
    be_vm_delete(s_vm);
    use_vm(previous);
    ok = false;
  }
  if (!ok) {
    trial_restore(trial);
    s_candidate = false;
    s_held.clear();
    return false;
  }

  s_asked_by_script = false;   // the next boot has the new one, which did nothing yet
  s_trial = 0;
  if (previous) be_vm_delete(previous);
  s_new_pack = new_pack ? kNewPack : 0;   // not before: that was the old one's deinit()
  s_trial = kOnTrial;
  trial_settle();
  s_candidate = false;
  for (Event& ev : s_held) bus().publish(std::move(ev));
  s_held.clear();
  return true;
}

ReloadResult replace_main() {
  const std::string script = read_file(kStagedScript);
  if (script.empty()) return {ReloadStatus::kNotSaved, ""};
  std::string error;
  const bool ok = swap_vm(script, false, [] {
    std::string to = s_main;
    if (s_save_to && !s_save_to(&to)) return false;
    mkdir(to.substr(0, to.rfind('/')).c_str(), 0755);
    if (rename(kStagedScript, to.c_str()) != 0) return false;
    s_main = std::move(to);
    return true;
  }, &error);
  if (ok) {
    ESP_LOGI(TAG, "reflexes replaced");
    return {ReloadStatus::kLoaded, ""};
  }
  ESP_LOGW(TAG, "upload refused, keeping the previous reflexes");
  return {error.empty() ? ReloadStatus::kNotSaved : ReloadStatus::kRefused, error};
}

// The one upload in progress. Only the bus task takes it from kPending.
enum class Job : uint8_t { kIdle, kPending, kRunning };
std::mutex s_job_mu;
Job s_job = Job::kIdle;
ReloadResult s_job_result;
const std::function<bool()>* s_job_still = nullptr;   // the caller's, who waits
SemaphoreHandle_t s_job_done;
constexpr int kJobWaitMs = 8 * 1000;

// Called for every event, not just system.reload: with the queue full the
// wake-up is dropped, and then any other event does.
void run_pending_job() {
  {
    std::lock_guard<std::mutex> lock(s_job_mu);
    if (s_job != Job::kPending) return;
    s_job = Job::kRunning;
  }
  ReloadResult result = {ReloadStatus::kOtherPack, ""};
  if (!*s_job_still || (*s_job_still)()) result = replace_main();
  unlink(kStagedScript);
  {
    std::lock_guard<std::mutex> lock(s_job_mu);
    s_job_result = std::move(result);
    s_job = Job::kIdle;
  }
  xSemaphoreGive(s_job_done);
}

void switch_if_asked() {
  if (s_wanted_pack.empty()) return;
  const std::string id = std::move(s_wanted_pack);
  s_wanted_pack.clear();
  if (!s_use_pack) return;
  if (s_switched_us && esp_timer_get_time() - s_switched_us < kSwitchPauseUs) {
    ESP_LOGW(TAG, "pack_load too soon after the last one — ignored");
    return;
  }
  s_asked_by_script = true;
  s_use_pack(id);
  s_asked_by_script = false;
  s_switched_us = esp_timer_get_time();   // also one that failed: it costs the same
}

void dispatch(const Event& ev) {
  if (!s_vm) return;
  be_getglobal(s_vm, "_dispatch");
  if (!be_isfunction(s_vm, -1)) {   // a script can overwrite the global
    be_pop(s_vm, be_top(s_vm));
    return;
  }
  be_pushstring(s_vm, ev.name.c_str());
  be_pushstring(s_vm, ev.payload.c_str());
  const int err = vm_guard_call(2, kScriptBudgetUs);
  if (err != 0)
    ESP_LOGE(TAG, "dispatch error: %.256s", vm_guard_error(err).c_str());
  be_pop(s_vm, be_top(s_vm));
}

}  // namespace

size_t stack_left() {
  const uint8_t here = 0;
  return static_cast<size_t>(&here - pxTaskGetStackStart(nullptr));
}

int64_t now_us() { return esp_timer_get_time(); }

LastBoot reflexes_last_boot() {
  static const LastBoot answer = read_last_boot();
  return answer;
}

bool berry_host_start(const std::string& main_script, bool (*save_to)(std::string*)) {
  s_main = main_script;
  s_save_to = save_to;
  // This first load is on the main task; every later one is on the bus task.
  // Safe only because the "*" subscription below does not exist yet.
  const bool failed = reflexes_last_boot() == LastBoot::kReflexesFailed;
  if (!failed) trial_begin(kBootTrialUs);
  unlink(kStagedScript);   // an upload that took the board down
  const std::string script = failed ? "" : read_file(s_main.c_str());
  if (failed)
    ESP_LOGE(TAG, "main.be crashed or hung the last boot — skipped, upload another");
  else if (script.empty())
    ESP_LOGW(TAG, "no %s — upload one via the web UI", s_main.c_str());
  std::string error;   // already logged, and at boot nobody is waiting for it
  if (load_vm(script, &error) && !script.empty()) ESP_LOGI(TAG, "reflexes loaded");
  s_job_done = xSemaphoreCreateBinary();
  bus().subscribe("*", [](const Event& ev) {
    run_pending_job();
    if (ev.name != "system.reload") {
      s_in_script = true;
      dispatch(ev);
      s_in_script = false;
      switch_if_asked();
    }
    if (ev.name == "boot.ready") trial_settle();
  });
  return true;
}

bool reflexes_switch(const std::string& main_script, const std::function<bool()>& accept,
                     std::string* error) {
  error->clear();
  if (s_restarting) return false;   // a new trial would call that off
  const std::string script = read_file(main_script.c_str());
  struct stat st;
  if (script.empty() && stat(main_script.c_str(), &st) == 0 && st.st_size > 0) {
    *error = "main.be is too big or cannot be read";
    return false;
  }
  if (!swap_vm(script, true, accept, error)) return false;
  s_main = main_script;
  s_switched_us = esp_timer_get_time();
  ESP_LOGI(TAG, "reflexes of another pack: %s", s_main.c_str());
  return true;
}

void reflexes_on_pack_load(void (*use)(const std::string&)) { s_use_pack = use; }

ReloadResult reflexes_replace(const std::function<bool()>& still) {
  if (!s_job_done) return {ReloadStatus::kBusy, ""};
  {
    std::lock_guard<std::mutex> lock(s_job_mu);
    if (s_restarting) {
      unlink(kStagedScript);
      return {ReloadStatus::kStuck, ""};
    }
    if (s_job != Job::kIdle) return {ReloadStatus::kBusy, ""};
    s_job = Job::kPending;
    s_job_still = &still;
  }
  bus().publish("system.reload");
  if (xSemaphoreTake(s_job_done, pdMS_TO_TICKS(kJobWaitMs)) != pdTRUE) {
    std::unique_lock<std::mutex> lock(s_job_mu);
    if (s_job == Job::kPending) {
      s_job = Job::kIdle;   // withdrawn, so "nothing changed" stays true
      unlink(kStagedScript);
      if (!s_in_script || !s_trial_timer) return {ReloadStatus::kBusy, ""};
      // One event has kept the script busy for the whole wait, in something
      // vm_guard cannot interrupt: a native call, or a deinit(). No upload
      // would ever get in, so restart without main.be, as for a script that
      // hangs at boot.
      trial_begin(kStuckRestartUs);
      s_restarting = true;
      return {ReloadStatus::kStuck, ""};
    }
    lock.unlock();
    // Already running. It ends, or the trial timer restarts the board.
    xSemaphoreTake(s_job_done, portMAX_DELAY);
  }
  std::lock_guard<std::mutex> lock(s_job_mu);
  return std::move(s_job_result);
}

}  // namespace buddy

#endif  // HAVE_BERRY
