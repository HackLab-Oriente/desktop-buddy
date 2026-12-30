#pragma once
// The network: joins WiFi and stays joined, opens the provisioning portal's
// access point when there is no other way in, and sets the clock.
//
// Emits: time.synced (—)
//        config.setup (AP ssid) · config.closed (—), the portal opened / closed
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
// when wifi_portal_open() asks, or when the network typed into the settings
// never connected. The rules are in net_policy.h.
//
// Blocks up to 15 s for an address. True when online.
// False is not final: the network may still arrive, so ask wifi_online().
bool wifi_start(const char* ssid, const char* pass);

// The radio and the TCP/IP stack came up in wifi_start. If not, this boot has no
// network at all, and opening a socket would crash.
bool wifi_ready();

// Has an address right now. Safe from any task.
bool wifi_online();

// How strong the signal of the network is, in dBm. 0 without one.
int wifi_rssi();

// Asks for the portal. Returns at once, and is safe before wifi_start.
void wifi_portal_open();

// The device name changed: answer to the new .local name. A call and not
// config.changed, which can be lost with the bus queue full.
void wifi_announce();

// The buddy is an access point right now, or is becoming one.
bool wifi_portal_up();

// The key of the buddy's own access point, for the QR; empty if the driver will
// not give it. Only means something from config.setup to config.closed. Whoever
// shows it asks here: an event would hand it to the packs, which hear the whole
// bus. Never log it.
std::string wifi_portal_password();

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
// The saved network, typed into the settings, if it has never connected.
std::optional<FailedJoin> wifi_failed_join();

// The network typed into the portal, tried while the AP stays up. Nothing is
// saved until it gives an address, so a typo costs neither a restart nor the
// network that was there before.
struct WifiTrial {
  enum class State {
    kNone,
    kTrying,
    kJoined,   // it works and is saved: the buddy restarts in a moment
    kFailed,
    kError,    // the radio or NVS refused, which says nothing about the network
  };
  State state = State::kNone;
  std::string ssid;
  bool has_password = false;
  JoinFailure why = JoinFailure::kUnknown;   // with kFailed
};

// Starts trying a network that network_error() accepts, instead of any other
// still being tried. Returns at once: ask wifi_trial() how it goes. Ignored
// without a portal, and once one has worked. If the portal closes first, the
// trial is over and the network from before comes back.
void wifi_try(const NetworkChange& change);
WifiTrial wifi_trial();

// Whoever typed the network has been sent kJoined. The restart waits for this,
// but not for long: the phone may have lost the AP, which has to follow the
// station to the channel of the new network.
void wifi_trial_told();

// While this is held the portal neither opens nor closes, so wifi_portal_up()
// stays true or stays false.
std::unique_lock<std::mutex> wifi_hold();

// Saves, untried, a network that network_error() accepts. Only at home: the
// portal has wifi_try(). Call it with wifi_hold(), and restart after it without
// letting go. It takes the station down first, so answer before calling it, and
// restart after a false too: that brings the old network back.
bool wifi_save(const NetworkChange& change);

}  // namespace buddy
