#pragma once
// What the portal says: its form, which is www/setup.html with a notice on top
// and the network name filled in, and how the trial of a network goes. Pure, so the escaping runs on the host.

#include "net.h"

#include <string>
#include <string_view>

namespace buddy {

inline std::string html_escape(std::string_view text) {
  std::string out;
  for (const char c : text) {
    switch (c) {
      case '&': out += "&amp;"; break;
      case '<': out += "&lt;"; break;
      case '>': out += "&gt;"; break;
      case '"': out += "&quot;"; break;
      case '\'': out += "&#39;"; break;
      default: out += c;
    }
  }
  return out;
}

// The driver reports a missing password, and one typed for an open network, the
// same way as a security it does not support: hence has_password.
inline std::string join_failure_text(JoinFailure why, std::string_view ssid, bool has_password) {
  const std::string net = "«" + std::string(ssid) + "»";
  switch (why) {
    case JoinFailure::kPassword:
      return "No se pudo conectar a " + net + ". Lo más probable es que la contraseña esté mal escrita.";
    case JoinFailure::kNotFound:
      return "No se encontró la red " + net +
             ". Revisa el nombre, y que la red sea de 2,4 GHz: Buddy no ve las de 5 GHz.";
    case JoinFailure::kSecurity:
      return has_password ? "La red " + net +
                                " no tiene contraseña, o usa un tipo de seguridad que Buddy no acepta."
                          : "La red " + net + " pide una contraseña.";
    case JoinFailure::kUnknown:
      break;
  }
  return "No se pudo conectar a " + net + ". Revisa el nombre y la contraseña, y vuelve a intentarlo.";
}

// notice and ssid are plain text; an empty notice shows no box.
inline std::string setup_page(std::string_view html, std::string_view notice, std::string_view ssid) {
  constexpr std::string_view kNotice = "<!--notice-->";
  constexpr std::string_view kSsid = "<!--ssid-->";
  // Both found before anything is inserted, so what was typed is never searched.
  const size_t n = html.find(kNotice);
  const size_t s = html.find(kSsid);
  if (n == html.npos || s == html.npos || s < n) return std::string(html);

  std::string out(html.substr(0, n));
  if (!notice.empty())
    out += "<p role='alert' style='background:#fdecea;color:#8a1c12;padding:0.75em;border-radius:4px;overflow-wrap:anywhere'>" +
           html_escape(notice) + "</p>";
  out += html.substr(n + kNotice.size(), s - n - kNotice.size());
  out += html_escape(ssid);
  out += html.substr(s + kSsid.size());
  return out;
}

inline std::string plain_page(std::string_view head, std::string_view title, std::string_view text) {
  std::string out = "<!doctype html><meta charset='utf-8'>"
                    "<meta name='viewport' content='width=device-width, initial-scale=1.0'>";
  out += head;
  out += "<title>" + std::string(title) + "</title>"
         "<body style='font-family:sans-serif;text-align:center;margin:2em 1em;overflow-wrap:anywhere'><h2>" +
         std::string(title) + "</h2><p>" + html_escape(text) + "</p></body>";
  return out;
}

// It keeps asking, and turns into whatever page comes next. Not a plain
// reload: the phone can lose the AP for a while, when it moves to the channel
// of the new network, and a browser that reloads then is left on its own error
// page. The mark is a tag, which no network name can write.
inline std::string trying_page(std::string_view ssid) {
  return plain_page(
      "<meta name='buddy-trying'>"
      "<noscript><meta http-equiv='refresh' content='3'></noscript>"
      "<script>"
      "function ask(){"
      "var c=new AbortController(),t=setTimeout(function(){c.abort()},4000);"
      "fetch('/setup',{cache:'no-store',signal:c.signal})"
      ".then(function(r){return r.text()})"
      ".then(function(h){"
      "if(h.indexOf(\"<meta name='buddy-trying'>\")>=0)throw 0;"
      "clearTimeout(t);document.open();document.write(h);document.close()})"
      ".catch(function(){clearTimeout(t);setTimeout(ask,1500)})}"
      "setTimeout(ask,1500)"
      "</script>",
      "Probando la conexión…",
      "Buddy está probando la red «" + std::string(ssid) +
          "». Puede tardar hasta un minuto. Si el teléfono sale de la red de Buddy, vuelve a unirte.");
}

inline std::string joined_page(std::string_view ssid) {
  return plain_page("", "¡Conectado!",
                    "Buddy entró a «" + std::string(ssid) +
                        "» y guardó la red. Ahora se reinicia, y su red del código QR desaparece.");
}

}  // namespace buddy
