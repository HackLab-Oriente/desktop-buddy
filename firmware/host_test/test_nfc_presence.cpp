// Host test for card arrivals and departures. Runs on a laptop:
//   c++ -std=c++17 -Wall -I../components/senses test_nfc_presence.cpp -o test_nfc_presence
#include "nfc_presence.h"

#include <cstdio>
#include <string>
#include <vector>

static int failures = 0;

// One poll per entry, "" for an empty reader. Returns the events, in order.
static std::string run(const std::vector<std::string>& polls) {
  buddy::NfcPresence p;
  std::string out;
  for (const auto& uid : polls) {
    const auto s = p.update(uid.empty() ? nullptr : uid.c_str());
    if (s.gone) out += "gone ";
    if (s.arrived) out += "tag:" + uid + " ";
  }
  return out;
}

static void check(const char* what, const std::string& got, const std::string& want) {
  const bool ok = got == want;
  printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
  if (!ok) { printf("       got \"%s\", want \"%s\"\n", got.c_str(), want.c_str()); failures++; }
}

int main() {
  const std::string A = "04a1b2c3d4e5f6", B = "04ffffffffffff";
  check("empty reader", run({"", "", "", ""}), "");
  check("a card held says so once", run(std::vector<std::string>(50, A)), "tag:" + A + " ");
  check("one or two missed polls are noise", run({A, "", A, "", "", A}), "tag:" + A + " ");
  check("three are a departure", run({A, "", "", "", ""}), "tag:" + A + " gone ");
  check("the same card can come back", run({A, "", "", "", A}), "tag:" + A + " gone tag:" + A + " ");
  check("a swap", run({A, B, B, B, B}), "tag:" + A + " gone tag:" + B + " ");
  check("two cards taking turns", run({A, B, A, B, A, B}), "tag:" + A + " ");
  check("and in runs of two", run({A, B, B, A, A, B, B, A}), "tag:" + A + " ");
  check("a gap in the middle of a swap", run({A, B, "", B, B}), "tag:" + A + " gone tag:" + B + " ");

  // A phone. The driver powers it down between polls, and every power-up is a
  // new UID starting with 08: this was a gone and a tag four times a second.
  std::vector<std::string> phone;
  for (int i = 0; i < 100; i++) {
    char uid[16];
    snprintf(uid, sizeof uid, "08%06x", (i * 7919 + 1) & 0xffffff);
    phone.push_back(uid);
  }
  check("a phone held is one card", run(phone), "tag:" + phone[0] + " ");

  // A card swapped for a phone fast enough: no UID ever repeats, and the card
  // must leave all the same.
  std::vector<std::string> swap{A, "", ""};
  swap.insert(swap.end(), phone.begin(), phone.end());
  check("a card swapped for a phone", run(swap), "tag:" + A + " gone tag:" + phone[0] + " ");
  check("a 7-byte UID starting with 08 is a real one",
        run({"08a1b2c3d4e5f6", "08ffffffffffff", "08ffffffffffff", "08ffffffffffff"}),
        "tag:08a1b2c3d4e5f6 gone tag:08ffffffffffff ");

  buddy::NfcPresence p;
  p.update(A.c_str());
  check("the reader failing takes the card with it", p.lost() ? "gone" : "", "gone");
  check("but only once", p.lost() ? "gone" : "", "");
  check("and it arrives again after", p.update(A.c_str()).arrived ? "tag" : "", "tag");

  if (failures) { printf("\nnfc presence: %d FAILED\n", failures); return 1; }
  printf("\nnfc presence: all tests passed\n");
  return 0;
}
