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
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "vm_guard.h"

namespace buddy {
namespace {

bvm* s_vm = nullptr;

constexpr size_t kMaxScriptBytes = 32 * 1024;
constexpr size_t kMaxEventName = 64;
constexpr size_t kMaxPayload = 1024;
constexpr int64_t kScriptBudgetUs = 500 * 1000;

// Prefixes a reflex may not publish into. The registry already assigns these
// to firmware and to the web UI; this makes the ownership rule something the
// code enforces rather than something a document asks for. Notably system.* --
// a reflex emitting system.reload is an endless reload loop, which is the
// hazard #55 goes to real trouble to prevent for pack_load.
bool firmware_only(const char* name) {
  static const char* kReserved[] = {"system.", "config.", "boot.", "pack."};
  for (const char* p : kReserved)
    if (strncmp(name, p, strlen(p)) == 0) return true;
  return false;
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
bool load_vm() {
  std::string script = read_file("/flash/reflexes/main.be");
  bvm* vm = be_vm_new();
  if (!vm) { ESP_LOGE(TAG, "no memory for the VM"); return false; }

  bvm* previous = s_vm;
  s_vm = vm;
  vm_guard_attach(s_vm);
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
  if (script.empty())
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
  load_vm();
  bus().subscribe("system.reload", [](const Event&) { load_vm(); });
  bus().subscribe("*", [](const Event& ev) {
    if (ev.name != "system.reload") dispatch(ev);
  });
  return true;
}

}  // namespace buddy

#endif  // HAVE_BERRY
