#pragma once
// What the buddy says when a countdown is over. In Spanish, like the rest of what
// the firmware itself puts on the screen.

#include <cstdint>
#include <string>

namespace buddy {

inline std::string timer_done_text(uint32_t seconds) {
  std::string parts;
  uint32_t passed = 0;
  const auto add = [&](uint32_t n, const char* one, const char* many) {
    if (!n) return;
    if (!parts.empty()) parts += " y ";
    parts += n == 1 ? one : std::to_string(n) + many;
    passed += n;
  };
  add(seconds / 3600, "1 hora", " horas");
  add(seconds / 60 % 60, "1 minuto", " minutos");
  // After an hour nobody counts them.
  if (seconds < 3600) add(seconds % 60, "1 segundo", " segundos");
  if (parts.empty()) return "¡Tiempo!";
  return std::string("¡Tiempo! ") + (passed == 1 ? "Pasó " : "Pasaron ") + parts + ".";
}

}  // namespace buddy
