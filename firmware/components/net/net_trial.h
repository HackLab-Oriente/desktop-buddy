#pragma once
// Whether the network typed into the portal works: when to try it, how many
// times, and what to answer. Pure, like net_policy.h, so it runs on the host.
//
// A right password does not always get in at once: joins that took over 30 s
// and up to nine attempts have been measured. So one failure proves nothing,
// and only a reason that repeats ends the trial before its time.

#include "net.h"

#include <stdint.h>

namespace buddy {

class JoinTrial {
 public:
  static constexpr int64_t kMaxMs = 60 * 1000;
  // Between attempts the radio goes back to the AP, and the phone on it gets to
  // ask how this is going.
  static constexpr int64_t kPauseMs = 1000;
  static constexpr int kPasswordTries = 3;
  static constexpr int kOtherTries = 5;   // not found, or its security

  enum class Action { kNone, kConnect, kJoined, kFailed };

  struct Input {
    int64_t now_ms;
    bool has_ip;
    bool dropped;       // edge: an attempt ended without a connection
    JoinFailure why;    // of that attempt
  };

  void start(int64_t now_ms) {
    *this = JoinTrial();
    running_ = true;
    end_ms_ = now_ms + kMaxMs;
    next_ms_ = now_ms;
  }
  void stop() { running_ = false; }

  Action tick(const Input& in) {
    if (!running_) return Action::kNone;
    if (in.has_ip) {
      running_ = false;
      return Action::kJoined;
    }
    if (in.dropped) {
      attempting_ = false;
      next_ms_ = in.now_ms + kPauseMs;
      if (in.why != JoinFailure::kUnknown && in.why != JoinFailure::kPassword) other_ = in.why;
      const int seen = ++count_[static_cast<int>(in.why)];
      if ((in.why == JoinFailure::kPassword && seen >= kPasswordTries) ||
          (in.why != JoinFailure::kPassword && in.why != JoinFailure::kUnknown && seen >= kOtherTries))
        return fail();
    }
    if (in.now_ms >= end_ms_) return fail();
    if (attempting_ || in.now_ms < next_ms_) return Action::kNone;
    attempting_ = true;
    return Action::kConnect;
  }

  // The password only if it failed more than once: a right one, on the network
  // measured above, still timed out in the handshake 1 time in 23.
  JoinFailure why() const {
    return count_[static_cast<int>(JoinFailure::kPassword)] > 1 ? JoinFailure::kPassword : other_;
  }

 private:
  Action fail() {
    running_ = false;
    return Action::kFailed;
  }

  bool running_ = false;
  bool attempting_ = false;
  int64_t end_ms_ = 0;
  int64_t next_ms_ = 0;
  JoinFailure other_ = JoinFailure::kUnknown;   // the last one that is not the password
  int count_[4] = {};   // by JoinFailure
};

}  // namespace buddy
