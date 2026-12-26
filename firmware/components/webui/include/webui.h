#pragma once
// Web UI: serves the reflex editor (text or blocks), the settings page and the
// form of the WiFi portal. The network itself is in net.h.
//
// v1 grows a pack manager here, and the terminal grows a chat and the events.

namespace buddy {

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
// Needs wifi_start first, which is what brings the TCP/IP stack up: without it
// this returns false.
bool webui_start();

}  // namespace buddy
