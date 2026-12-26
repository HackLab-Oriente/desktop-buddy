// Who may change the buddy. The guesses come from anyone on the network, so
// what matters is every way of getting in without the PIN or the password.
#include <cstdio>
#include <set>
#include <string>

#include "access.h"
#include "bus.h"
#include "nvs.h"

std::map<std::string, std::string> g_nvs;
int g_nvs_writes_left = 1000;
int64_t g_now_ms = 5000;
int64_t esp_timer_get_time() { return g_now_ms * 1000; }

namespace {
using namespace buddy;
using Answer = LoginAnswer;

int failed = 0;
void check(bool ok, const std::string& what) {
  printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
  if (!ok) failed++;
}

void test_pin() {
  AccessGate g;
  check(g.login_pin(1, "000000", "t") == Answer::kNoPin && g.login_pin(1, "", "t") == Answer::kNoPin,
        "no PIN asked for: nothing is the right one");
  check(g.show_pin(1, 7000042) && g.pin(1) == "000042", "six digits, with its zeros");
  check(g.show_pin(1000, 999999) && g.pin(1000) == "000042", "asking twice does not change what is being typed");
  check(g.pin(1000 + AccessGate::kPinMs - 1) == "000042" && g.pin(1000 + AccessGate::kPinMs).empty(),
        "good for two minutes since the last time");
  check(g.login_pin(1000 + AccessGate::kPinMs, "000042", "t") == Answer::kNoPin, "and not later");

  g.show_pin(200000, 123456);
  check(g.login_pin(200000, "12345", "t") == Answer::kWrong && g.login_pin(200000, "1234567", "t") == Answer::kWrong &&
            g.login_pin(200000, "", "t") == Answer::kWrong,
        "part of it, more than it, nothing");
  check(!g.session(200000, "t"), "a wrong one opens nothing");
  check(g.login_pin(200000, "123456", "t") == Answer::kIn && g.session(200000, "t"), "the right one");
  check(g.pin(200000).empty() && g.login_pin(200000, "123456", "u") == Answer::kNoPin, "only once");
  check(!g.session(200000, "u") && !g.session(200000, "") && !g.session(200000, "tt"), "other tokens are not in");
}

void test_guessing() {
  AccessGate g;
  int64_t now = 1;
  // A new PIN every time does not buy more guesses.
  for (int i = 1; i <= AccessGate::kTries; i++) {
    now += AccessGate::kPinMs;
    g.show_pin(now, 111111);
    check(g.login_pin(now, "222222", "t") == (i < AccessGate::kTries ? Answer::kWrong : Answer::kLocked),
          "wrong guess " + std::to_string(i));
  }
  check(g.pin(now).empty() && !g.show_pin(now, 1), "locked: the PIN is gone and there is no other");
  check(g.login_pin(now, "111111", "t") == Answer::kLocked &&
            g.login_password(now, "12345678", "12345678", "t") == Answer::kLocked,
        "nor is the right one any good");
  now += AccessGate::kLockMs;
  check(g.show_pin(now, 111111) && g.login_pin(now, "111111", "t") == Answer::kIn, "a minute later it is");

  g.revoke();
  for (int i = 1; i < AccessGate::kTries; i++) g.login_password(now, "no", "12345678", "t");
  g.revoke();
  check(g.login_password(now, "no", "12345678", "t") == Answer::kLocked, "revoking does not forget the guesses");
}

void test_sessions() {
  AccessGate g;
  const std::string pass = "contraseña";
  check(g.login_password(1, "", "", "t") != Answer::kIn && !g.session(1, "t"), "no password is not an empty password");
  check(g.login_password(1, pass, pass, "a") == Answer::kIn, "the password");
  int64_t now = 1;
  for (int i = 0; i < 3; i++) check(g.session(now += AccessGate::kIdleMs - 1, "a"), "in use, it stays");
  check(!g.session(now += AccessGate::kIdleMs, "a"), "an hour away, it does not");

  for (const char* t : {"a", "b", "c", "d"}) g.login_password(now++, pass, pass, t);
  g.session(now++, "a");
  g.login_password(now++, pass, pass, "e");
  check(g.session(now, "a") && !g.session(now, "b") && g.session(now, "e"), "the fifth takes the place of the idlest");
  g.revoke();
  check(!g.session(now, "a") && !g.session(now, "e"), "revoked");
}

std::string g_events;

void apply(const std::string& json) {
  ConfigChange change;
  std::string field;
  check(config_parse(json.data(), json.size(), &change, &field) && config_apply(change), json);
}

void test_modes() {
  const Config factory = {"buddy", "model", "", "pin", ""};
  config_start(factory);
  bus().subscribe("*", [](const Event& ev) { g_events += ev.name + "=" + ev.payload + ";"; });

  const auto mode = [](const char* m, const char* p) { return access_mode({"", "", "", m, p}); };
  check(mode("none", "") == AccessMode::kNone && mode("password", "12345678") == AccessMode::kPassword, "the modes");
  check(mode("", "") == AccessMode::kPin && mode("nonesuch", "") == AccessMode::kPin && mode("password", "") == AccessMode::kPin,
        "whatever is not clear asks for the PIN");

  std::string token;
  check(!access_granted("") && !access_granted("anything"), "from the factory, a stranger is out");
  check(access_show_pin(), "a PIN");
  const std::string pin = access_pin().digits;
  check(pin == "000004" && access_pin().ms_left == AccessGate::kPinMs, "for the face");
  bus().pump();
  check(g_events == "config.pin=;", "the bus hears that there is one, and not which");
  check(access_login("999999", &token) == Answer::kWrong && token.empty(), "no token for a wrong one");
  g_events.clear();
  check(access_login(pin, &token) == Answer::kIn && token.size() == 32 && access_granted(token), "in");
  bus().pump();
  check(g_events == "config.pin=;" && access_pin().digits.empty(), "and the face can have its place back");

  apply(R"({"auth":{"mode":"password","password":"una clave"}})");
  access_revoke();
  check(!access_granted(token), "a change of mode: everyone comes in again");
  check(access_login(pin, &token) == Answer::kWrong && access_login("una clave", &token) == Answer::kIn, "with the password");

  apply(R"({"auth":{"mode":"none"}})");
  check(access_granted(""), "none: anyone");
  config_start(factory);
  check(access_granted(""), "and it survives a restart");
}

}  // namespace

int main() {
  test_pin();
  test_guessing();
  test_sessions();
  test_modes();
  printf(failed ? "%d FAILED\n" : "access: all tests passed\n", failed);
  return failed != 0;
}
