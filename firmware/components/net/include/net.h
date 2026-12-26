#pragma once
// The network: joins WiFi and stays joined, opens the provisioning portal's
// access point when there is no other way in, and sets the clock.
//
// Emits: time.synced (—)
//        config.setup (AP ssid) · config.closed (—), the portal opened / closed
//        boot.status, while the clock is being set
// Consumes: touch.hold, only while the portal is open: it closes it
//
// The pages the portal shows are webui's. This knows nothing about HTTP.

#include "config.h"

#include <cstdint>
#include <mutex>
#include <optional>
#include <string>

namespace buddy {

// Starts WiFi and the task that looks after it for good: it retries a saved
// network forever, and opens the provisioning portal only when there is none,
// when wifi_portal_open() asks, or when the network typed into the portal
// never connected. The rules are in net_policy.h.
//
// Blocks up to 15 s for an address, plus 10 s for the clock. True when online.
// False is not final: the network may still arrive, so ask wifi_online().
bool wifi_start(const char* ssid, const char* pass);

// The radio and the TCP/IP stack came up in wifi_start. If not, this boot has no
// network at all, and opening a socket would crash.
bool wifi_ready();

// Has an address right now. Safe from any task.
bool wifi_online();

// Asks for the portal. Returns at once, and is safe before wifi_start.
void wifi_portal_open();

// The device name changed: answer to the new .local name. A call and not
// config.changed, which can be lost with the bus queue full.
void wifi_announce();

// The buddy is an access point right now, or is becoming one.
bool wifi_portal_up();

// Where the buddy is on its own access point: 192.168.4.1, host order.
constexpr uint32_t kPortalAddress = 0xC0A80401;

struct SavedNetwork {
  std::string ssid;   // empty: none
  bool has_password = false;
};
SavedNetwork wifi_saved();

// Why the saved network never connected, as far as the driver can tell.
enum class JoinFailure { kUnknown, kPassword, kNotFound, kSecurity };

struct FailedJoin {
  JoinFailure why;
  std::string ssid;
  bool has_password;
};
// The network somebody typed into the portal, if it has never connected.
std::optional<FailedJoin> wifi_failed_join();

// While this is held the portal neither opens nor closes, so wifi_portal_up()
// stays true or stays false. Closing the AP under a request that is saving a
// network would cut the answer off, or start the station halfway.
std::unique_lock<std::mutex> wifi_hold();

// Saves a network that network_error() accepts. Call it with wifi_hold(), and
// restart after a true without letting go: the new network is only used from
// the next boot.
//
// With the portal open, the AP stays up either way, to carry the answer. At
// home this takes the station down first, so answer before calling it, and
// restart after a false too: that brings the old network back.
bool wifi_save(const NetworkChange& change);

}  // namespace buddy
