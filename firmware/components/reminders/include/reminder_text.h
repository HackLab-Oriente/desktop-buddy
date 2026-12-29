#pragma once
// What the buddy says when a reminder is due: in the words of the pack, where {text}
// is what to remember and {time} its hour, or in the firmware's own, in Spanish.

#include <string>
#include <string_view>

namespace buddy {

// Each one once, where the phrase has it: what the owner wrote can have braces too. A
// phrase without {text} would keep the reminder to itself, so the text goes after it.
inline std::string reminder_text(const std::string& text, const std::string& time, bool late,
                                 std::string phrase = "") {
  constexpr std::string_view kText = "{text}", kTime = "{time}";
  if (phrase.empty()) phrase = late ? "Aviso atrasado, {time}: {text}" : "Recuerda: {text}";
  if (phrase.find(kText) == std::string::npos) phrase += " {text}";
  std::string out;
  for (size_t i = 0; i < phrase.size();) {
    if (phrase.compare(i, kText.size(), kText) == 0) {
      out += text;
      i += kText.size();
    } else if (phrase.compare(i, kTime.size(), kTime) == 0) {
      out += time;
      i += kTime.size();
    } else {
      out += phrase[i++];
    }
  }
  return out;
}

}  // namespace buddy
