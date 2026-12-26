#pragma once
// What the portal's form says: the page of www/setup.html with a notice on top
// and the network name filled in. Pure, so the escaping runs on the host.

#include <string>
#include <string_view>

namespace buddy {

// Why the saved network never connected, as far as the driver can tell.
enum class JoinFailure { kUnknown, kPassword, kNotFound, kSecurity };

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
  return "No se pudo conectar a " + net + " la última vez. Revisa el nombre y la contraseña.";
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

}  // namespace buddy
