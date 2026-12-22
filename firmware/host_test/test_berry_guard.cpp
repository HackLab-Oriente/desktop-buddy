// A main.be with 40 nested `if` blocks overflowed the bus task, and then the
// main task on every boot after it: a boot loop only reflashing cleared,
// reproduced on an S3 at 55e7418. The other cases are scripts the reviews of
// that fix found, which crashed or hung every boot some other way. Each one
// has to come back as an error, never as a crash or a hang.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

#include "berry.h"
#include "pack_sandbox.h"
#include "vm_guard.h"

namespace {

uintptr_t s_base = 0;
constexpr size_t kBudget = 256 * 1024;  // sanitizer frames are far larger

uintptr_t here() { return reinterpret_cast<uintptr_t>(__builtin_frame_address(0)); }

std::string rep(const std::string& s, int n) {
  std::string out;
  while (n-- > 0) out += s;
  return out;
}

// Same steps as run() in berry_host.cpp. Not executed unless asked to.
int load(const std::string& src, bool execute = false, std::string* error = nullptr) {
  bvm* vm = be_vm_new();
  s_base = here();
  buddy::vm_guard_attach(vm);
  pack_sandbox_init(vm);
  int err = buddy::vm_guard_load(src.c_str());
  if (err == 0 && execute) err = buddy::vm_guard_call(0, 200 * 1000);
  if (err != 0 && error) *error = buddy::vm_guard_error(err);
  buddy::vm_guard_attach(nullptr);
  be_vm_delete(vm);
  return err;
}

int run(const std::string& src, std::string* error = nullptr) {
  return load(src, true, error);
}

int failed = 0;
void check(bool ok, const char* what) {
  printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
  if (!ok) failed++;
}

}  // namespace

namespace buddy {
size_t stack_left() {
  const size_t used = s_base - here();
  return used < kBudget ? kBudget - used : 0;
}
int64_t now_us() {
  return std::chrono::duration_cast<std::chrono::microseconds>(
             std::chrono::steady_clock::now().time_since_epoch()).count();
}
}  // namespace buddy

int main() {
  const std::string pre = "var f, x, buddy\n";
  const int kDeep = 5000;

  struct { const char *name, *open, *mid, *close; } counted[] = {
      {"if", "if true\n", "x = 1\n", "end\n"},
      {"try", "try\n", "x = 1\n", "except .. as e\nend\n"},
      {"parentheses", "(", "1", ")"},
      {"list", "[", "1", "]"},
      {"unary", "!", "true", ""},
      {"ternary", "1 ? 1 : ", "1", ""},
      {"lambda", "/-> ", "1", ""},
  };
  for (const auto& c : counted) {
    const bool stmt = std::string(c.open).find('\n') != std::string::npos;
    const std::string lead = pre + (stmt ? "" : "x = ");
    check(load(lead + rep(c.open, 5) + c.mid + rep(c.close, 5) + "\n") == 0,
          (std::string("5 nested, accepted: ") + c.name).c_str());
    for (int n : {13, 40, kDeep})
      check(load(lead + rep(c.open, n) + c.mid + rep(c.close, n) + "\n") == BE_EXCEPTION,
            (std::to_string(n) + " nested, refused: " + c.name).c_str());
  }

  // Not counted by BE_MAX_PARSER_DEPTH, so only the guard stops them.
  struct { const char *name, *open, *close; } uncounted[] = {
      {"def", "def f()\n", "end\n"},
      {"while", "while true\n", "end\n"},
      {"for", "for i : 0..1\n", "end\n"},
      {"class with a method", "class A\ndef m()\n", "end\nend\n"},
  };
  for (const auto& c : uncounted) {
    check(load(rep(c.open, 4) + rep(c.close, 4)) == 0,
          (std::string("4 nested, accepted: ") + c.name).c_str());
    check(load(rep(c.open, kDeep) + rep(c.close, kDeep)) == BE_EXCEPTION,
          (std::string("deep, refused: ") + c.name).c_str());
  }
  // The lexer rewrites an f-string and parses it from another buffer.
  check(load("var x = f\"{def () " + rep("while 1 ", kDeep) + rep("end ", kDeep) + "end}\"\n") ==
            BE_EXCEPTION,
        "deep, refused: while inside an f-string");
  std::string statics = "class A\n";
  for (int i = 0; i < kDeep; i++) statics += "static class B" + std::to_string(i) + "\n";
  check(load(statics + rep("end\n", kDeep + 1)) == BE_EXCEPTION, "deep, refused: static class");

  // The parser is also reachable at run time, through compile().
  const std::string build = "var s = ''\nfor i : 0..5000 s += 'def f() ' end\n";
  check(run(build + "compile(s)\n") == BE_EXCEPTION, "deep compile(), refused");
  check(run(build + "for i : 0..3 try compile(s) except .. as e end end\n") == 0,
        "deep compile(), refused every time a script catches it");
  check(run("import json\nvar s = ''\nfor i : 0..5000 s += '[' end\njson.load(s)\n") ==
            BE_EXCEPTION,
        "deep json.load(), refused");

  std::string error;
  check(run("while true end\n", &error) == BE_EXIT && error == "ran too long",
        "endless loop, stopped");
  check(run("while true\ntry\nwhile true end\nexcept .. as e\nend\nend\n") == BE_EXIT,
        "endless loop that catches everything, stopped");
  // The timeout lands in a deinit() that the GC runs while compile() parses.
  check(run("var on = true\nclass A def deinit() while on end end end\n"
            "var src = 'x = [' for k : 0..9000 src += '1,' end src += '1]'\nvar x\n"
            "for k : 0..50 A() end\nwhile true\ntry\nwhile true compile(src) end\n"
            "except .. as e\non = false\nend\nend\n") == BE_EXIT,
        "timeout swallowed by compile(), stopped at the next check");

  // Logging the error used to call the raised object's tostring(), unprotected.
  check(run("class A def tostring() raise 'e' end end\nraise 'x', A()\n", &error) ==
            BE_EXCEPTION && error == "raised something that is not text",
        "raised object whose tostring() raises, no abort");
  check(run("class A def tostring() while true end end end\nraise 'x', A()\n") == BE_EXCEPTION,
        "raised object whose tostring() never ends, no hang");
  check(run("raise 'x', 'why'\n", &error) == BE_EXCEPTION && error == "why",
        "an ordinary message still gets through");
  check(!buddy::vm_guard_error(BE_MALLOC_FAIL).empty(), "out of memory reads nothing");

  // Ways a script could read memory that is not its own. The first two read a
  // test key back on the host; the rest crash under ASan without the checks.
  for (const char* src : {
           "bytes(-16)._buffer()", "class B : bytes end", "compile('return bytes(4)')()()",
           "list.iter(5)()", "list.iter({1: 2})()", "map.iter([1, 2])()", "map.keys([1, 2])()",
           "class X def member(n) return 5 end end list.iter(X())()",
           "var l = [1] l.('.p') = 5",
           "import json var m = {} m.('.p') = 1234567 json.dump(m)",
           "var r = 0..5 r.__lower__ = [1] r.__incr__ = 64 r.iter()()",
           "open('/etc/hosts')", "compile('/etc/hosts', 'file')",
       })
    check(run(src) == BE_EXCEPTION, (std::string("refused: ") + src).c_str());
  check(run("import string var z = string.char(0) for i : 0..8 z += z end\n"
            "for c : 0..size(z)-1 if string.toupper(z)[c] != string.char(0) raise 'leak' end end\n") == 0,
        "string.toupper() returns no leftover memory");
  check(run("var m = {} for i : 0..3 m[i] = i end var it = m.iter() it()\n"
            "for i : 0..300 m[str(i)] = i end while true it() end\n") == BE_EXCEPTION,
        "a map that grows while it is iterated ends the loop");
  check(run("var m = {} class E def tostring() for i : 0..99 m[str(i)] = i end return 'e' end end\n"
            "for i : 0..3 m[i] = E() end str(m)\n") == 0,
        "a map that grows while it is printed");
  check(run("for i : [1, 2] end for i : {1: 2} end for k : {1: 2}.keys() end\n"
            "class L : list end for i : L() end for i : 0..2 end\n"
            "class P var v end var p = P() p.v = 1 p.('v') = 2 if compile('return 3')() != 3 raise 'x' end\n") == 0,
        "ordinary iteration still works");

  std::ifstream file("../../packs/zero/reflexes/main.be");
  std::stringstream zero;
  zero << file.rdbuf();
  check(!zero.str().empty() && load(pre + zero.str()) == 0, "packs/zero compiles");

  printf("%s\n", failed ? "FAILED" : "all passed");
  return failed ? 1 : 0;
}
