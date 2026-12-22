#include "boot_button.h"

#undef NDEBUG
#include <cassert>
#include <iostream>

using buddy::BootButton;
using A = BootButton::Action;

struct Seen { int portal = 0, reset = 0; };

static Seen hold(BootButton& b, int ms) {
  Seen s;
  for (int t = 0; t < ms; t += 100) {
    const A a = b.update(true, 100);
    s.portal += a == A::kPortal;
    s.reset += a == A::kFactoryReset;
  }
  return s;
}

int main() {
  BootButton b;
  Seen s = hold(b, 2900);
  assert(s.portal == 0 && s.reset == 0);
  assert(b.update(false, 100) == A::kNone);   // letting go starts over

  s = hold(b, 3000);
  assert(s.portal == 1 && s.reset == 0);
  s = hold(b, 6900);                          // still the same press
  assert(s.portal == 0 && s.reset == 0);
  s = hold(b, 100);
  assert(s.reset == 1);
  // A failed erase must not repeat itself, nor open the portal, while the
  // finger is still there.
  s = hold(b, 60000);
  assert(s.portal == 0 && s.reset == 0);

  b.update(false, 100);
  s = hold(b, 10000);
  assert(s.portal == 1 && s.reset == 1);
  std::cout << "All boot_button tests passed!" << std::endl;
}
