// #87: the portal restarted to find out whether a password was right, and the
// person typing it learned the answer 30 s later, behind a new QR.
#include "net_trial.h"

#undef NDEBUG
#include <cassert>
#include <iostream>

using buddy::JoinFailure;
using buddy::JoinTrial;
using A = JoinTrial::Action;

namespace {

// One tick every 200 ms, like net_task. Every attempt ends `takes` ms later
// with `why`, until `joins_at`, when one gets in.
struct Run {
  JoinTrial trial;
  int attempts = 0;
  int64_t ended = -1;
  A how = A::kNone;

  Run(JoinFailure why, int64_t takes, int64_t joins_at = INT64_MAX) {
    trial.start(0);
    int64_t drop_at = -1;
    for (int64_t now = 0; now < 10 * 60 * 1000; now += 200) {
      const bool dropped = drop_at >= 0 && now >= drop_at;
      if (dropped) drop_at = -1;
      const A a = trial.tick({now, now >= joins_at, dropped, why});
      if (a == A::kConnect) {
        assert(drop_at < 0);   // never two at once
        assert(ended < 0);
        attempts++;
        if (takes >= 0) drop_at = now + takes;
      } else if (a != A::kNone) {
        assert(ended < 0);     // one answer, once
        ended = now;
        how = a;
      }
    }
  }
};

void a_wrong_password_is_told_soon() {
  const Run r(JoinFailure::kPassword, 4000);
  assert(r.how == A::kFailed && r.trial.why() == JoinFailure::kPassword);
  assert(r.attempts == JoinTrial::kPasswordTries && r.ended < 20 * 1000);
}

void a_network_that_is_not_there_is_told_before_the_end() {
  const Run r(JoinFailure::kNotFound, 3000);
  assert(r.how == A::kFailed && r.trial.why() == JoinFailure::kNotFound);
  assert(r.ended < JoinTrial::kMaxMs / 2);
}

// Measured at a home whose password was right: 5 to 9 cut attempts, 33 s.
void a_slow_network_gets_its_time() {
  const Run r(JoinFailure::kUnknown, 3000, 45 * 1000);
  assert(r.how == A::kJoined && r.attempts > 5);
}

void it_always_ends() {
  const Run lost(JoinFailure::kUnknown, -1);   // the outcome never arrives
  assert(lost.how == A::kFailed && lost.attempts == 1 && lost.ended == JoinTrial::kMaxMs);
  const Run refused(JoinFailure::kUnknown, 0);   // esp_wifi_connect() says no at once
  assert(refused.how == A::kFailed && refused.attempts <= JoinTrial::kMaxMs / JoinTrial::kPauseMs);
}

// Out of 23 cuts with the right password, one was a handshake timeout.
void one_password_failure_blames_nobody() {
  JoinTrial t;
  t.start(0);
  t.tick({0, false, true, JoinFailure::kPassword});
  assert(t.tick({JoinTrial::kMaxMs, false, true, JoinFailure::kUnknown}) == A::kFailed);
  assert(t.why() == JoinFailure::kUnknown);

  t.start(0);
  t.tick({0, false, true, JoinFailure::kPassword});
  t.tick({200, false, true, JoinFailure::kPassword});
  t.tick({400, false, true, JoinFailure::kNotFound});
  assert(t.why() == JoinFailure::kPassword);
  t.start(1000);   // another network, or another password
  assert(t.why() == JoinFailure::kUnknown);
}

void stopped_means_stopped() {
  JoinTrial t;
  assert(t.tick({0, true, true, JoinFailure::kPassword}) == A::kNone);
  t.start(0);
  t.stop();
  assert(t.tick({JoinTrial::kMaxMs, true, true, JoinFailure::kPassword}) == A::kNone);
}

}  // namespace

int main() {
  a_wrong_password_is_told_soon();
  a_network_that_is_not_there_is_told_before_the_end();
  a_slow_network_gets_its_time();
  it_always_ends();
  one_password_failure_blames_nobody();
  stopped_means_stopped();
  std::cout << "All net_trial tests passed!" << std::endl;
}
