#pragma once

#include <stdint.h>

namespace buddy {

class TouchGesturesFSM {
public:
  enum class Action {
    NONE,
    DOWN,
    PET,
    POKE,
    HOLD
  };

  // A hold is announced while the finger is still down and takes nothing away
  // from the release: touch.pet means "released after >= 400 ms", with no
  // upper bound, and packs and push-to-talk depend on every touch.down being
  // followed by a poke or a pet.
  static constexpr int64_t kHoldMs = 10000;

  explicit TouchGesturesFSM(uint32_t baseline)
      : baseline_(baseline),
        threshold_(threshold_for(baseline)),
        touching_(false),
        hold_fired_(false),
        confirm_(0),
        touch_start_ms_(0) {}

  Action update(uint32_t raw_val, int64_t current_ms) {
    const bool raw = raw_val > threshold_;

    if (raw == touching_) {
      confirm_ = 0;
      if (!touching_) {
        // Recalibrate baseline
        if (raw_val > baseline_) {
          baseline_ += (raw_val - baseline_ + 63) / 64;
        } else if (baseline_ > raw_val) {
          baseline_ -= (baseline_ - raw_val + 63) / 64;
        }
        if (baseline_ == 0) baseline_ = 1;
        threshold_ = threshold_for(baseline_);
      }
    } else if (++confirm_ >= 2) {
      confirm_ = 0;
      touching_ = raw;
      if (touching_) {
        touch_start_ms_ = current_ms;
        hold_fired_ = false;
        return Action::DOWN;
      } else {
        return (current_ms - touch_start_ms_ < 400) ? Action::POKE : Action::PET;
      }
    }

    if (touching_ && !hold_fired_ && (current_ms - touch_start_ms_ >= kHoldMs)) {
      hold_fired_ = true;
      return Action::HOLD;
    }

    return Action::NONE;
  }

  uint32_t get_baseline() const { return baseline_; }
  uint32_t get_threshold() const { return threshold_; }
  bool is_touching() const { return touching_; }

private:
  // A touch raises the reading on the S3, by 30% or more, so 15% is both
  // sensitive and noise-safe; the two-sample confirm guards the rest.
  static uint32_t threshold_for(uint32_t baseline) {
    return static_cast<uint32_t>(static_cast<uint64_t>(baseline) * 115 / 100);
  }

  uint32_t baseline_;
  uint32_t threshold_;
  bool touching_;
  bool hold_fired_;
  int confirm_;
  int64_t touch_start_ms_;
};

} // namespace buddy
