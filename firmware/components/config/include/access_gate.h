#pragma once
// Who may change this buddy: the PIN, the wrong guesses and the browsers that
// already got in. Pure: no clock, no NVS, no random numbers of its own, so the
// rules run on the host. access.h is the one the firmware uses.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace buddy {

enum class LoginAnswer {
  kIn,
  kWrong,
  kNoPin,    // none was asked for, or it is no longer good
  kLocked,   // too many wrong ones: not even the right one counts now
};

enum class PinAnswer { kShown, kLocked, kResting };

class AccessGate {
 public:
  static constexpr int64_t kPinMs = 2 * 60 * 1000;
  // After one that nobody used. Asking needs no login, so without this anyone on
  // the network could keep a PIN where the face should be.
  static constexpr int64_t kRestMs = 30 * 1000;
  static constexpr int64_t kIdleMs = 60 * 60 * 1000;
  // Five guesses a minute at a million PINs is 0.7 % a day, with the PIN on the
  // screen all along. Anyone on the network can also use this up and keep the
  // owner out meanwhile; BOOT is still there.
  static constexpr int kTries = 5;
  static constexpr int64_t kLockMs = 60 * 1000;
  static constexpr size_t kSessions = 4;

  // Puts up a new one out of `random`, or leaves the one there is with the time
  // it has left.
  PinAnswer show_pin(int64_t now, uint32_t random) {
    if (locked(now)) return PinAnswer::kLocked;
    if (now < pin_until_) return PinAnswer::kShown;
    if (pin_until_ != 0 && now < pin_until_ + kRestMs) return PinAnswer::kResting;
    pin_.assign(6, '0');
    uint32_t n = random % 1000000;
    for (size_t i = 6; i-- > 0; n /= 10) pin_[i] = static_cast<char>('0' + n % 10);
    pin_until_ = now + kPinMs;
    return PinAnswer::kShown;
  }

  // Empty: none.
  std::string pin(int64_t now) const { return now < pin_until_ ? pin_ : std::string(); }

  // A PIN is good for one browser. `token` is what that one will show from now on.
  LoginAnswer login_pin(int64_t now, const std::string& typed, const std::string& token) {
    if (locked(now)) return LoginAnswer::kLocked;
    const std::string expected = pin(now);
    if (expected.empty()) return LoginAnswer::kNoPin;
    const LoginAnswer answer = login(now, typed, expected, token);
    if (answer != LoginAnswer::kWrong) pin_until_ = 0;
    return answer;
  }

  LoginAnswer login_password(int64_t now, const std::string& typed, const std::string& password,
                             const std::string& token) {
    // Without one nobody gets in, instead of anybody.
    if (locked(now) || password.empty()) return LoginAnswer::kLocked;
    return login(now, typed, password, token);
  }

  // Did this browser get in, less than an hour after it last asked?
  bool session(int64_t now, const std::string& token) {
    if (token.empty()) return false;
    for (Session& s : sessions_) {
      if (now >= s.until || !same(token, s.token)) continue;
      s.until = now + kIdleMs;
      return true;
    }
    return false;
  }

  // The mode or the password changed. The wrong guesses still count.
  void revoke() {
    sessions_ = {};
    pin_until_ = 0;
  }

 private:
  struct Session {
    std::string token;
    int64_t until = 0;
  };

  bool locked(int64_t now) const { return now < locked_until_; }

  // Takes as long whichever character is wrong.
  static bool same(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < a.size(); i++) diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    return diff == 0;
  }

  LoginAnswer login(int64_t now, const std::string& typed, const std::string& expected,
                    const std::string& token) {
    if (!same(typed, expected)) {
      if (++wrong_ < kTries) return LoginAnswer::kWrong;
      wrong_ = 0;
      locked_until_ = now + kLockMs;
      return LoginAnswer::kLocked;
    }
    wrong_ = 0;
    // A free place, or that of whoever has been away the longest.
    Session* place = &sessions_[0];
    for (Session& s : sessions_)
      if (s.until < place->until) place = &s;
    *place = {token, now + kIdleMs};
    return LoginAnswer::kIn;
  }

  std::string pin_;
  int64_t pin_until_ = 0;   // 0: none, or one that was used
  int wrong_ = 0;
  int64_t locked_until_ = 0;
  std::array<Session, kSessions> sessions_;
};

}  // namespace buddy
