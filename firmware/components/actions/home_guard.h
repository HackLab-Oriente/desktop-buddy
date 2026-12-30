#pragma once
// Which orders of Claude's never reach the house: the ones that could open or disarm
// something. A pack's character travels in the same question and could talk it into one, so
// the rule in the prompt is not enough. Not a lock: a gate that is called "Entrada" gets
// through, and what is not exposed to Assist cannot be reached at all.

#include <initializer_list>
#include <string>
#include <string_view>

namespace buddy {

inline bool home_allowed(std::string_view sentence) {
  // In lower case, without accents, and with each word between spaces, or more.
  std::string words = " ";
  for (size_t i = 0; i < sentence.size(); i++) {
    const unsigned char c = sentence[i];
    if (c == 0xC3 && i + 1 < sentence.size()) {
      const unsigned char d = static_cast<unsigned char>(sentence[++i]) | 0x20;   // Á and á
      words += d >= 0xA0 && d <= 0xA5 ? 'a' : d >= 0xA8 && d <= 0xAB ? 'e' : d >= 0xAC && d <= 0xAF ? 'i'
             : d == 0xB1 ? 'n' : d >= 0xB2 && d <= 0xB6 ? 'o' : d >= 0xB9 && d <= 0xBC ? 'u' : '?';
    } else if (c >= 0x80) {
      // Home Assistant reads any space as a space and joins loose accents, so a word written
      // with them has to be seen here too. What is not known here is refused.
      const std::string_view rest = sentence.substr(i);
      const auto is = [&rest](std::string_view what) { return rest.substr(0, what.size()) == what; };
      if (is("\xCC\x81") || is("\xCC\x83") || is("\xCC\x88")) {   // the accents of á, ñ and ü
        i += 1;
      } else if (is("\xC2\xBF") || is("\xC2\xA1") || is("\xC2\xA0") || is("\xC2\xBA") || is("\xC2\xAA")) {
        words += ' ';   // ¿ ¡, a no-break space, º ª
        i += 1;
      } else if (is("\xE2\x80") && rest.size() > 2 &&
                 (static_cast<unsigned char>(rest[2]) <= 0x8A ||   // spaces
                  (static_cast<unsigned char>(rest[2]) >= 0x90 && static_cast<unsigned char>(rest[2]) <= 0x9F))) {
        words += ' ';   // dashes and curly quotes
        i += 2;
      } else if (is("\xF0\x9F")) {   // most emoji
        words += ' ';
        i += 3;
      } else {
        return false;
      }
    } else if (c >= 'A' && c <= 'Z') {
      words += static_cast<char>(c + 32);
    } else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
      words += static_cast<char>(c);
    } else if (words.back() != ' ') {
      words += ' ';
    }
  }
  words += ' ';
  const auto has = [&words](std::initializer_list<std::string_view> starts) {
    for (const std::string_view start : starts)
      if (words.find(" " + std::string(start)) != words.npos) return true;
    return false;
  };
  if (has({"desbloque", "desarm", "unlock", "disarm"})) return false;
  const bool cover = has({"persiana", "cortina", "toldo", "blind", "curtain", "shade"});
  if (has({"abre", "abrir", "abra"}) && !cover) return false;   // also in "que abra el garaje"
  // With their accent: "que encienda el garaje" and "esta noche..." are orders.
  words.erase(0, words.find_first_not_of(' ') == words.npos ? 0 : words.find_first_not_of(' ') - 1);
  if (words.compare(0, 5, " que ") == 0 && sentence.find("u\xC3\xA9") != sentence.npos) return true;
  if (words.compare(0, 5, " esta") == 0 && sentence.find("st\xC3\xA1") != sentence.npos) return true;
  for (const std::string_view ask : {" cual", " cuantos ", " cuantas ", " hay ", " which ", " what ",
                                     " is ", " are ", " how "})
    if (words.compare(0, ask.size(), ask) == 0) return true;
  if (has({"open "}) && !cover) return false;
  if (has({"cerradura", "cerrojo", "candado", "seguro ", "alarma", "lock", "alarm"})) return false;
  // "Enciende el garaje" opens it: for Home Assistant, turning a door on is opening it.
  return !has({"puerta", "porton", "garaj", "cochera", "reja", "verja", "door", "gate", "garage"}) ||
         (!has({"y ", "and "}) && has({"luz", "luces", "lampara", "foco", "bombill", "light", "lamp"}));
}

}  // namespace buddy
