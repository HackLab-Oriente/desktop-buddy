#include "vm_guard.h"

#include <cstring>

namespace buddy {
namespace {

bvm* s_vm = nullptr;
int64_t s_deadline_us = 0;

// be_exit and not be_raise: `except` catches a raise, and a loop that catches
// its own timeout never ends. The deadline stays expired for the same reason:
// compile() turns a be_exit that lands inside it into a catchable error.
void on_observe(bvm* vm, int event, ...) {
  if (event != BE_OBS_VM_HEARTBEAT) return;
  if (s_deadline_us && now_us() > s_deadline_us) be_exit(vm, 1);
}

}  // namespace

void vm_guard_attach(bvm* vm) {
  s_vm = vm;
  if (vm) be_set_obs_hook(vm, on_observe);
}

int vm_guard_load(const char* code) { return be_loadstring(s_vm, code); }

int vm_guard_call(int argc, int64_t budget_us) {
  s_deadline_us = now_us() + budget_us;
  const int err = be_pcall(s_vm, argc);
  s_deadline_us = 0;
  return err;
}

std::string vm_guard_error(int err) {
  if (err == BE_EXIT) return "ran too long";
  if (err == BE_MALLOC_FAIL) return "out of memory";  // leaves nothing to read
  if (be_top(s_vm) > 0 && be_isstring(s_vm, -1)) return be_tostring(s_vm, -1);
  return "raised something that is not text";
}

}  // namespace buddy

// Berry's parser recurses once per nested block. BE_MAX_PARSER_DEPTH counts
// only some of them -- not def, class, while or for -- and json counts none.
// Both files are built with -finstrument-functions, so this runs on entry to
// every function in them, also when a script calls compile(). Raising from
// here skips the lexer's cleanup and leaks its buffers, once per refusal.
extern "C" void __cyg_profile_func_enter(void*, void*) {
  if (buddy::s_vm && buddy::stack_left() < buddy::kMinStackLeft)
    be_raise(buddy::s_vm, "syntax_error", "nested too deeply");
}

extern "C" void __cyg_profile_func_exit(void*, void*) {}
