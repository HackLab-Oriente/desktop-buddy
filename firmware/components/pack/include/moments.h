#pragma once
// The face a buddy wears while it listens and while it thinks, and the one it goes
// back to. Pure: it says which face to ask for, and main.cpp asks for it.
//
// Any other face that somebody asks for meanwhile (a reply, a reflex) stays: the
// moment is over for the face, and its end changes nothing.
#include <string>

namespace buddy {

class MomentFace {
 public:
  // A moment began and wants this face. One can follow another.
  void begin(const std::string& face) {
    if (!active_) before_ = now_;
    active_ = asked_ = true;
    own_ = face;
  }

  // Every face.emotion that is a face of the pack, ours included.
  void on_face(const std::string& face) {
    now_ = face;
    if (!active_) return;
    if (!asked_) active_ = false;
    else if (face == own_) asked_ = false;
    else before_ = face;   // it was in the queue before ours
  }

  // The moment ended. The face to go back to, or empty to leave the one there is.
  std::string end() {
    if (!active_) return "";
    active_ = asked_ = false;
    return before_;
  }

  const std::string& now() const { return now_; }

 private:
  std::string now_ = "neutral";
  std::string before_;
  std::string own_;
  bool active_ = false;
  bool asked_ = false;   // ours has not come through the bus yet
};

}  // namespace buddy
