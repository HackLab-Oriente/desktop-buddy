#pragma once
// The last pieces of sound, for what is said before anybody knows it will matter:
// as the button goes down, or in one breath with the wake word.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace buddy {

template <size_t kSamples, size_t kPieces>
class Recent {
 public:
  static constexpr size_t kSize = kSamples * kPieces;

  // Room for kSize samples. The owner of it frees it.
  void use(int16_t* room) { room_ = room; }

  // Where the next piece goes. It counts from keep() on.
  int16_t* next() { return room_ + next_ * kSamples; }
  void keep() {
    next_ = (next_ + 1) % kPieces;
    kept_ = std::min(kept_ + 1, kPieces);
  }
  // The one that was kept last.
  const int16_t* last() const { return room_ + (next_ + kPieces - 1) % kPieces * kSamples; }
  void clear() { kept_ = 0; }

  // Up to `pieces` of the last ones, the oldest first. Returns how many samples.
  size_t copy(int16_t* out, size_t pieces) const {
    pieces = std::min(pieces, kept_);
    for (size_t i = 0; i < pieces; i++)
      memcpy(out + i * kSamples, room_ + (next_ + kPieces - pieces + i) % kPieces * kSamples,
             kSamples * sizeof(int16_t));
    return pieces * kSamples;
  }

 private:
  int16_t* room_ = nullptr;
  size_t next_ = 0, kept_ = 0;
};

}  // namespace buddy
