#pragma once
// Which names this buddy answers to. A page on the internet can point its own
// domain at an address of the home network, and then its requests to that
// domain arrive here as if they came from our page. An address or a .local
// name cannot be claimed that way.
#include <cstdlib>
#include <cstring>
#include <string>
#include <strings.h>

namespace buddy {

inline bool host_ok(const char* header) {
  std::string host = header;
  const size_t colon = host.find(':');
  if (colon != std::string::npos) host.resize(colon);

  constexpr char kLocal[] = ".local";
  constexpr size_t kLocalLen = sizeof kLocal - 1;
  if (host.size() > kLocalLen &&
      strcasecmp(host.c_str() + host.size() - kLocalLen, kLocal) == 0)
    return true;

  // Four numbers of one to three digits. Nobody can register 1.2.3.4 as a name.
  int parts = 0;
  size_t digits = 0;
  for (size_t i = 0; i <= host.size(); i++) {
    if (i == host.size() || host[i] == '.') {
      if (digits == 0 || digits > 3) return false;
      parts++;
      digits = 0;
    } else if (host[i] >= '0' && host[i] <= '9') {
      digits++;
    } else {
      return false;
    }
  }
  return parts == 4;
}

}  // namespace buddy
