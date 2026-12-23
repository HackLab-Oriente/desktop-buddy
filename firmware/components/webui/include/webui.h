#pragma once
// Web UI: join WiFi, serve the reflex editor (text or blocks) and the settings page.
//
// Emits: time.synced (—)
//        config.setup (AP ssid) · config.closed (—), the portal opened / closed
// Consumes: touch.hold, only while the portal is open: it closes it
//
// v1 grows a pack manager here, and the terminal grows a chat and the events.
// The WiFi half belongs in a `net` component of its own — see #63.

namespace buddy {

// Starts WiFi and the task that looks after it for good: it retries a saved
// network forever, and opens the provisioning portal only when there is none,
// when wifi_portal_open() asks, or when the network typed into the portal
// never connected. The rules are in net_policy.h.
//
// Blocks up to 15 s for an address, plus 10 s for the clock. True when online.
// False is not final: the network may still arrive, so ask wifi_online().
bool wifi_start(const char* ssid, const char* pass);

// Has an address right now. Safe from any task.
bool wifi_online();

// Asks for the portal. Returns at once, and is safe before wifi_start.
void wifi_portal_open();

// GET  /        → editor page for /flash/reflexes/main.be, embedded from www/
// GET  /reflex  → that file, as text/plain
//                 A program made with blocks ends in a `# blocks:1:…` line,
//                 a comment to Berry, which is how the page draws it again:
//                 see docs/pack-format.md.
// POST /reflex  → try the script and answer how it went: 200 running and saved,
//                 422 with Berry's message, 5xx otherwise. Unless it is 200,
//                 nothing changed; except 503 "restarting", when main.be was
//                 stuck and the board restarts without it.
//                 Requires content-type: application/json — text/plain is on
//                 the CORS safelist and would let any page write here.
//
// GET  /settings → the page for what follows
// GET  /config   → the settings as JSON; of a secret, only whether it is set
// POST /config   → change some of them: 200 "saved", or "restarting" when the
//                  network changes; 422 with the name of the wrong field.
//                  Same content-type as /reflex. See docs/config-api.md.
//
// GET, POST /setup and the captive-portal probes answer only while the portal
// is open.
//
// Started whether or not the join succeeded: the portal can open later.
// Needs wifi_start first, which is what brings the TCP/IP stack up.
bool webui_start();

}  // namespace buddy
