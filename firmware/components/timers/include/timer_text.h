#pragma once
// What the buddy says when a countdown is over: in the words of the pack, where
// {time} is "10:00", or in the firmware's own, in Spanish.

#include <cstdint>
#include <cstdio>
#include <string>

namespace buddy {

inline std::string timer_done_text(uint32_t seconds, std::string phrase = "") {
  if (!phrase.empty()) {
    const unsigned h = seconds / 3600, m = seconds / 60 % 60, s = seconds % 60;
    char time[40];
    if (h) snprintf(time, sizeof time, "%u:%02u:%02u", h, m, s);
    else snprintf(time, sizeof time, "%u:%02u", m, s);
    constexpr char kTime[] = "{time}";
    const size_t at = phrase.find(kTime);
    return at == std::string::npos ? phrase : phrase.replace(at, sizeof kTime - 1, time);
  }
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
