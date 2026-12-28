#pragma once
// The face a buddy wears while it listens and while it thinks, and the one it goes
// back to. Pure: it says which face to ask for, and main.cpp asks for it.
//
// Any other face that somebody asks for meanwhile (a reply, a reflex) stays: the
// moment is over for the face, and its end changes nothing.
#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace buddy {

// kTimer is not one to come back from: a countdown is over, and its face stays like
// that of a reply. MomentFace never sees it.
enum class Moment { kThinking, kListening, kTimer };

class MomentFace {
 public:
  // A moment began and wants this face. One can follow another.
  void begin(Moment moment, const std::string& face) {
    if (!active_) before_ = now_;
    active_ = true;
    moment_ = moment;
    asked_.push_back(face);
  }

  // Every face.emotion that is a face of the pack, ours included.
  void on_face(const std::string& face) {
    now_ = face;
    // Up to it: the bus drops events when it is full, and one of ours that never
    // comes must not hide the ones after it.
    const auto ours = std::find(asked_.begin(), asked_.end(), face);
    if (ours != asked_.end()) asked_.erase(asked_.begin(), ours + 1);
    else if (asked_.empty()) active_ = false;
    else before_ = face;   // it was in the queue before ours
  }

  // The moment ended. The face to go back to, or empty to leave the one there is.
  std::string end() {
    return std::exchange(active_, false) ? before_ : "";
  }
  // Only if it is this one: a question nobody said out loud can end while somebody
  // is talking.
  std::string end(Moment moment) { return moment == moment_ ? end() : ""; }

  const std::string& now() const { return now_; }

 private:
  std::string now_ = "neutral";
  std::string before_;
  std::vector<std::string> asked_;   // ours that have not come through the bus yet
  Moment moment_ = Moment::kListening;
  bool active_ = false;
};

}  // namespace buddy
