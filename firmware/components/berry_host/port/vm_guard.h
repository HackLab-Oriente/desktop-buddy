#pragma once
// Keeps a pack script from taking the task down with it. main.be runs at every
// boot, before the web UI can replace it, so a script that overflows the stack
// or never returns there is a board only reflashing recovers.
#include <cstddef>
#include <cstdint>
#include <string>

#include "berry.h"

namespace buddy {

// Guards this VM from now on; null stops guarding. One VM at a time.
void vm_guard_attach(bvm* vm);

// Compile, and be_pcall within budget_us. Both return Berry's error code. A
// script cannot catch running out of time, but one slow native call is not
// interrupted, and neither is a deinit() that runs outside vm_guard_call().
int vm_guard_load(const char* code);
int vm_guard_call(int argc, int64_t budget_us);

// What went wrong, for the log. Never runs script code, unlike be_tostring on
// a raised instance, which calls its tostring() outside any protected call.
std::string vm_guard_error(int err);

// Supplied by berry_host.cpp on the board and by the test on the host.
size_t stack_left();
int64_t now_us();

// Covers the frames between two checks and the error path itself.
constexpr size_t kMinStackLeft = 1536;

}  // namespace buddy
