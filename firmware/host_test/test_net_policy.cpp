// #90: a router that took more than 15 s to come back turned the buddy into a
// QR code until somebody power-cycled it.
#include "net_policy.h"

#undef NDEBUG
#include <cassert>
#include <iostream>

using buddy::NetPolicy;
using A = NetPolicy::Action;
using S = NetPolicy::State;

namespace {

// A tiny world around the policy: carries out its actions the way net_task and
// portal_task do, one tick every 200 ms.
struct World {
  NetPolicy policy;
  int64_t now = 0;
  bool network = false;   // the router is up
  bool client = false;
  bool ap_works = true;
  bool close_works = true;
  bool portal = false;
  int opened = 0, closed = 0, online = 0, kicks = 0;

  World(bool creds, bool unproven) : policy(creds, unproven, 0) {}

  void tick(bool ask = false) {
    const A a = policy.tick({now, network && !portal, portal, portal && client, ask});
    if (a == A::kOpenPortal) { opened++; portal = ap_works; }
    if (a == A::kClosePortal) { closed++; if (close_works) portal = false; }
    if (a == A::kWentOnline) online++;
    if (a == A::kKickSta) kicks++;
    now += 200;
  }
  void run(int64_t ms) { for (const int64_t end = now + ms; now < end;) tick(); }
};

constexpr int64_t kMin = 60 * 1000;

void slow_router_never_opens_the_portal() {
  World w(true, false);
  w.run(24 * 60 * kMin);
  assert(w.opened == 0);
  assert(w.kicks > 0);
  w.network = true;
  w.run(1000);
  assert(w.online == 1 && w.policy.state() == S::kOnline);
}

void every_reconnection_is_reported() {
  World w(true, false);
  w.network = true;
  w.run(1000);
  w.network = false;
  w.run(60 * kMin);
  assert(w.opened == 0 && w.policy.state() == S::kJoining);
  w.network = true;
  w.run(1000);
  assert(w.online == 2);
}

void no_credentials_opens_at_once() {
  World w(false, false);
  w.tick();
  assert(w.opened == 1 && w.portal);
}

void a_typo_brings_the_portal_back_once() {
  World w(true, true);
  w.run(NetPolicy::kUnprovenMs);
  assert(w.opened == 0);
  w.run(1000);
  assert(w.opened == 1);
  // Nobody comes: it closes, and does not reopen by itself all night.
  w.run(8 * 60 * kMin);
  assert(w.opened == 1 && w.closed == 1 && !w.portal);
  assert(w.policy.state() == S::kJoining);
}

void connecting_once_proves_the_network() {
  World w(true, true);
  w.network = true;
  w.run(1000);
  w.network = false;
  w.run(60 * kMin);
  assert(w.opened == 0);
}

void the_button_opens_it_from_anywhere() {
  World online(true, false);
  online.network = true;
  online.run(1000);
  online.tick(true);
  assert(online.portal);

  World joining(true, false);
  joining.tick(true);
  assert(joining.portal);

  World idle(false, false);
  idle.run(11 * kMin);
  assert(idle.policy.state() == S::kIdle && !idle.portal);
  idle.run(60 * kMin);
  assert(idle.opened == 1);
  idle.tick(true);
  assert(idle.portal && idle.opened == 2);
}

void an_idle_portal_gives_the_network_back() {
  World w(true, false);
  w.network = true;
  w.run(1000);
  w.tick(true);
  w.run(NetPolicy::kPortalIdleMs - 1000);
  assert(w.portal);
  w.run(3000);
  assert(!w.portal && w.online == 2);
}

void a_client_keeps_it_open_but_not_forever() {
  World w(true, false);
  w.network = w.client = true;
  w.tick(true);
  w.run(29 * kMin);
  assert(w.portal);
  w.run(2 * kMin);
  assert(!w.portal && w.policy.state() == S::kOnline);
}

void asking_again_restarts_the_clock() {
  World w(true, false);
  w.tick(true);
  w.run(9 * kMin);
  w.tick(true);
  w.run(9 * kMin);
  assert(w.portal && w.opened == 1);
  w.run(2 * kMin);
  assert(!w.portal);
}

void the_gesture_closes_it_behind_our_back() {
  World w(true, true);
  w.tick(true);
  w.portal = false;   // portal_task closed it on touch.hold
  w.run(60 * kMin);
  assert(w.opened == 1 && w.closed == 0);
}

void a_refused_close_is_asked_again() {
  World w(true, false);
  w.close_works = false;
  w.tick(true);
  w.run(11 * kMin);
  assert(w.portal && w.closed > 1);
  // Pressed while closing: honoured once the old one is gone.
  w.tick(true);
  w.close_works = true;
  w.run(NetPolicy::kCloseRetryMs + 1000);
  assert(w.opened == 2 && w.portal);
}

void a_portal_that_cannot_open_goes_back_to_the_station() {
  World w(true, true);
  w.ap_works = false;
  w.run(5 * kMin);
  assert(w.opened == 1 && w.policy.state() == S::kJoining && w.kicks > 0);
}

// Boot of a new board, and esp_wifi_start() runs out of memory once.
void a_first_portal_that_fails_is_tried_again() {
  World w(false, false);
  w.ap_works = false;
  w.run(5 * kMin);
  assert(w.opened > 1 && !w.portal);
  w.ap_works = true;
  w.run(NetPolicy::kKickMs + 1000);
  assert(w.portal);
  // Once it has been up, closing it is final.
  w.run(60 * kMin);
  assert(!w.portal && w.closed == 1);
}

// #63: a wrong password was a loop of attempts for the life of the buddy. The
// first fix backed off at once, so a hotspot that came back 20 s after the
// restart was missed and the portal opened again, and a network that needs seven
// attempts took even longer: they stay back to back for two minutes.
void failed_attempts_slow_down() {
  constexpr int64_t kFails = 3000;   // how long one takes
  buddy::JoinBackoff backoff;
  int64_t last = 0;
  int later = 0;
  for (int64_t now = 0; now < 60 * kMin; now += 200) {
    if ((now > 0 && now < last + kFails) || !backoff.ready(now)) continue;
    backoff.tried(now);
    if (now < buddy::JoinBackoff::kEagerMs) assert(now - last <= kFails);
    else later++;
    last = now;
  }
  assert(last > 59 * kMin);   // slower, but never given up
  assert(later <= 60 * 60 / 15 + 2);
  // A network lost after being online is looked for at once.
  backoff.reset();
  assert(backoff.ready(0));
}

}  // namespace

int main() {
  slow_router_never_opens_the_portal();
  every_reconnection_is_reported();
  no_credentials_opens_at_once();
  a_typo_brings_the_portal_back_once();
  connecting_once_proves_the_network();
  the_button_opens_it_from_anywhere();
  an_idle_portal_gives_the_network_back();
  a_client_keeps_it_open_but_not_forever();
  asking_again_restarts_the_clock();
  the_gesture_closes_it_behind_our_back();
  a_refused_close_is_asked_again();
  a_portal_that_cannot_open_goes_back_to_the_station();
  a_first_portal_that_fails_is_tried_again();
  failed_attempts_slow_down();
  std::cout << "All net_policy tests passed!" << std::endl;
}
