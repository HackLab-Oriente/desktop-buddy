#include "berry_host.h"
#include "bus.h"

#include "esp_log.h"

static const char* TAG = "berry";

#ifndef HAVE_BERRY

namespace buddy {
bool berry_host_start() {
  ESP_LOGW(TAG, "Berry not compiled in (submodule missing) — using C reflexes");
  return false;
}
}  // namespace buddy

#else  // HAVE_BERRY

#include <cstdio>
#include <cstdlib>
#include <string>

#include "berry.h"
#include "esp_attr.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "pack_sandbox.h"
#include "vm_guard.h"

namespace buddy {
namespace {

bvm* s_vm = nullptr;

constexpr size_t kMaxScriptBytes = 32 * 1024;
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
esp_timer_handle_t s_trial_timer;
volatile bool s_settling = false;

// Boot waits up to 25 s for the network.
constexpr int64_t kBootTrialUs = 60 * 1000 * 1000;
constexpr int64_t kReloadTrialUs = 10 * 1000 * 1000;
constexpr int64_t kSettleUs = 10 * 1000 * 1000;

void trial_expired(void*) {
  if (s_settling) {
    s_trial = 0;
    return;
  }
  s_trial = kHung;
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
  if (!s_trial_timer || s_trial != kOnTrial) return;
  esp_timer_stop(s_trial_timer);
  s_settling = true;
  esp_timer_start_once(s_trial_timer, kSettleUs);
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

// Prefixes a reflex may not publish into. The registry already assigns these
// to firmware and to the web UI; this makes the ownership rule something the
// code enforces rather than something a document asks for. Notably system.* --
// a reflex emitting system.reload is an endless reload loop, which is the
// hazard #55 goes to real trouble to prevent for pack_load.
//
// touch.hold is reserved by its full name, unlike the rest of touch.*: it
// closes the provisioning portal, and a reflex emitting it at boot would shut
// the only door to a buddy with no network, on every boot.
bool firmware_only(const char* name) {
  static const char* kReserved[] = {"system.", "config.", "boot.", "pack."};
  for (const char* p : kReserved)
    if (strncmp(name, p, strlen(p)) == 0) return true;
  return strcmp(name, "touch.hold") == 0;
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
      // Truncated rather than dropped: a long say is still a say.
      bus().publish(name, std::string(payload, strnlen(payload, kMaxPayload)));
    }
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
// not the same thing as text on its screen, and they stop being the same event
// the moment voice lands. hint is the screen-only one.
//
// Naming rule, learned the hard way: a verb means the same thing in Berry as
// it does on the bus. `say` used to publish brain.ask while `show` published
// face.say -- so "say" meant utter-these-words at one layer and ask-the-model
// at the other, and whichever you learned first taught you the other one
// backwards. Now: say = these exact words come out; ask = the brain decides
// what comes out. When voice lands, `say` grows to mean screen AND speaker,
// which is already what a reader expects it to mean.
constexpr char kPrelude[] = R"(
_handlers = []
buddy = module('buddy')
buddy.on = def (pattern, fn) _handlers.push([pattern, fn]) end
buddy.emit = def (name, payload) bz_emit(name, str(payload)) end
buddy.led = module('led')
buddy.led.mood = def (m) bz_emit('led.mood', m) end
buddy.face = module('face')
buddy.face.emotion = def (e) bz_emit('face.emotion', e) end
buddy.say = def (text) bz_emit('speech.say', str(text)) end
buddy.hint = def (text) bz_emit('face.say', str(text)) end
buddy.ask = def (prompt) bz_emit('brain.ask', prompt) end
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

bool run(const char* code, const char* what) {
  int err = vm_guard_load(code);
  if (err == 0) err = vm_guard_call(0, kScriptBudgetUs);
  if (err != 0)
    ESP_LOGE(TAG, "%s failed: %.256s", what, vm_guard_error(err).c_str());
  be_pop(s_vm, be_top(s_vm));
  return err == 0;
}

// The script runs in a new VM BEFORE the running one is touched. It used
// to be destroyed first, so a script that failed to compile -- or that
// registered two handlers and then threw -- left the reflex layer as a stump,
// silently, with no way back to what was working.
bool load_vm(bool with_script = true) {
  std::string script;
  if (with_script) script = read_file("/flash/reflexes/main.be");
  bvm* vm = be_vm_new();
  if (!vm) { ESP_LOGE(TAG, "no memory for the VM"); return false; }

  bvm* previous = s_vm;
  s_vm = vm;
  vm_guard_attach(s_vm);
  pack_sandbox_init(s_vm);
  be_regfunc(s_vm, "bz_emit", native_emit);
  be_regfunc(s_vm, "bz_log", native_log);

  bool ok = run(kPrelude, "prelude");
  if (ok && !script.empty()) ok = run(script.c_str(), "main.be");

  if (!ok) {
    be_vm_delete(s_vm);
    s_vm = previous;          // keep whatever was working
    vm_guard_attach(s_vm);
    ESP_LOGW(TAG, "keeping the previous reflexes");
    return false;
  }
  if (previous) be_vm_delete(previous);
  if (!with_script)
    ESP_LOGE(TAG, "main.be crashed or hung the last boot — skipped, upload another");
  else if (script.empty())
    ESP_LOGW(TAG, "no /flash/reflexes/main.be — upload one via the web UI");
  else
    ESP_LOGI(TAG, "reflexes loaded");
  return true;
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

bool berry_host_start() {
  // This first load is on the main task; every later one is on the bus task.
  // Safe only because the "*" subscription below does not exist yet.
  const bool failed = trial_failed();
  s_trial = 0;
  if (!failed) trial_begin(kBootTrialUs);
  load_vm(!failed);
  bus().subscribe("system.reload", [](const Event&) {
    trial_begin(kReloadTrialUs);
    load_vm();
    trial_settle();
  });
  bus().subscribe("*", [](const Event& ev) {
    if (ev.name != "system.reload") dispatch(ev);
    if (ev.name == "boot.ready") trial_settle();
  });
  return true;
}

}  // namespace buddy

#endif  // HAVE_BERRY
