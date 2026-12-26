#pragma once
// When the provisioning portal opens, when it closes, and what happens in
// between. Pure: no WiFi, no clock, no tasks, so the rules run on the host.
//
// The rule it exists for (#90): a network that is merely slow or down must
// never turn the buddy into a QR code. The portal opens for three reasons:
//   - there is no saved network at all
//   - someone asked for it (BOOT held 3 s)
//   - the network typed into the settings has never once connected: a typo
// In every other case the station keeps retrying behind the creature's back.

#include <stdint.h>

namespace buddy {

// How long the station waits between attempts to join. For the first two
// minutes, nothing: a network that is slow to appear has to be caught before the
// portal opens (kUnprovenMs), and a real one was measured taking 5 to 9 attempts,
// up to 45 s and more. After that a wrong password or a router that is
// down gets four attempts a minute, and not the radio busy for as long as the
// buddy is plugged in.
class JoinBackoff {
 public:
  static constexpr int64_t kEagerMs = 2 * 60 * 1000;
  static constexpr int64_t kMinMs = 4 * 1000;   // an attempt takes about 3 s to fail
  static constexpr int64_t kMaxMs = 15 * 1000;

  bool ready(int64_t now_ms) const { return now_ms >= next_ms_; }

  // Call it as the attempt starts.
  void tried(int64_t now_ms) {
    if (first_ms_ < 0) first_ms_ = now_ms;
    if (now_ms - first_ms_ < kEagerMs) return;
    next_ms_ = now_ms + wait_ms_;
    wait_ms_ = wait_ms_ * 2 < kMaxMs ? wait_ms_ * 2 : kMaxMs;
  }

  void reset() { *this = JoinBackoff(); }

 private:
  int64_t first_ms_ = -1;
  int64_t next_ms_ = 0;
  int64_t wait_ms_ = kMinMs;
};

class NetPolicy {
 public:
  enum class State { kIdle, kJoining, kOnline, kPortal };
  enum class Action {
    kNone,
    kOpenPortal,
    kClosePortal,  // a request: the portal is gone when portal_up says so
    kWentOnline,
    kKickSta,      // still offline: make sure the station is really running
  };

  struct Input {
    int64_t now_ms;
    bool has_ip;       // the station has an address
    bool portal_up;    // the AP and its task are alive
    bool has_client;   // somebody has joined the AP
    bool open_asked;   // edge, not level: true for the one tick it happened in
  };

  static constexpr int64_t kUnprovenMs = 30 * 1000;
  static constexpr int64_t kKickMs = 30 * 1000;
  // Also with no saved network: the QR is on a screen anyone can read, and BOOT
  // or a reboot brings it back.
  static constexpr int64_t kPortalIdleMs = 10 * 60 * 1000;
  // Even with someone joined. A phone left on the AP would otherwise keep a
  // buddy with a good network offline for good.
  static constexpr int64_t kPortalMaxMs = 30 * 60 * 1000;
  static constexpr int64_t kCloseRetryMs = 5 * 1000;

  // unproven: the saved network came from the settings and never connected yet.
  NetPolicy(bool has_creds, bool unproven, int64_t now_ms)
      : has_creds_(has_creds),
        unproven_(has_creds && unproven),
        want_open_(!has_creds),
        state_(has_creds ? State::kJoining : State::kIdle),
        since_ms_(now_ms),
        kick_ms_(now_ms) {}

  Action tick(const Input& in) {
    if (in.open_asked) want_open_ = true;

    if (state_ == State::kPortal) {
      if (!in.portal_up) {
        // Closed by the gesture, by us, or it never came up. Either way it had
        // its chance: a typo gets the QR once per boot, not on a loop.
        unproven_ = false;
        closing_ = false;
        retry_open_ = !has_creds_ && !came_up_;
        state_ = has_creds_ ? State::kJoining : State::kIdle;
        since_ms_ = kick_ms_ = in.now_ms;
        return Action::kNone;
      }
      came_up_ = true;
      if (closing_) {
        if (in.now_ms - asked_ms_ < kCloseRetryMs) return Action::kNone;
        asked_ms_ = in.now_ms;
        return Action::kClosePortal;
      }
      if (want_open_) {  // already open: asking again restarts its clocks
        want_open_ = false;
        since_ms_ = active_ms_ = in.now_ms;
      }
      if (in.has_client) active_ms_ = in.now_ms;
      if (in.now_ms - active_ms_ >= kPortalIdleMs ||
          in.now_ms - since_ms_ >= kPortalMaxMs) {
        closing_ = true;
        asked_ms_ = in.now_ms;
        return Action::kClosePortal;
      }
      return Action::kNone;
    }

    if (want_open_) return open(in.now_ms);
    // With no network there is nothing else to fall back on.
    if (retry_open_ && in.now_ms - since_ms_ >= kKickMs) return open(in.now_ms);

    if (state_ == State::kOnline && !in.has_ip) {
      state_ = State::kJoining;
      since_ms_ = kick_ms_ = in.now_ms;
      return Action::kNone;
    }
    if (state_ == State::kJoining) {
      if (in.has_ip) {
        state_ = State::kOnline;
        unproven_ = false;
        return Action::kWentOnline;
      }
      if (unproven_ && in.now_ms - since_ms_ >= kUnprovenMs) return open(in.now_ms);
      if (in.now_ms - kick_ms_ >= kKickMs) {
        kick_ms_ = in.now_ms;
        return Action::kKickSta;
      }
    }
    return Action::kNone;
  }

  State state() const { return state_; }

 private:
  Action open(int64_t now_ms) {
    want_open_ = retry_open_ = came_up_ = false;
    state_ = State::kPortal;
    since_ms_ = active_ms_ = now_ms;
    return Action::kOpenPortal;
  }

  bool has_creds_;
  bool unproven_;
  bool want_open_;
  bool closing_ = false;
  bool came_up_ = false;    // this portal was seen alive at least once
  bool retry_open_ = false;
  State state_;
  int64_t since_ms_;       // entered this state
  int64_t kick_ms_;
  int64_t active_ms_ = 0;  // last time the portal had a client
  int64_t asked_ms_ = 0;
};

}  // namespace buddy
