#pragma once
// The BOOT button's two meanings, by how long it is held: 3 s opens the WiFi
// portal, 10 s is the factory reset. Both fire while the button is still down,
// so the QR appearing at 3 s is the cue to let go. Pure, for the host tests.

namespace buddy {

class BootButton {
 public:
  enum class Action { kNone, kPortal, kFactoryReset };

  static constexpr int kPortalMs = 3000;
  static constexpr int kResetMs = 10000;

  // Each action fires once per press, however long it lasts.
  Action update(bool down, int elapsed_ms) {
    if (!down) {
      held_ms_ = 0;
      return Action::kNone;
    }
    if (held_ms_ >= kResetMs) return Action::kNone;
    const int before = held_ms_;
    held_ms_ += elapsed_ms;
    if (held_ms_ >= kResetMs) return Action::kFactoryReset;
    if (before < kPortalMs && held_ms_ >= kPortalMs) return Action::kPortal;
    return Action::kNone;
  }

 private:
  int held_ms_ = 0;
};

}  // namespace buddy
