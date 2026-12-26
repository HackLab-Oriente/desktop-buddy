#pragma once
// Web UI: serves the reflex editor (text or blocks), the personality page, the
// settings page and the form of the WiFi portal. The network itself is in net.h.
//
// v1 grows a pack manager here, and the terminal grows a chat and the events.

namespace buddy {

// GET  /        → editor page for the reflexes, embedded from www/
// GET  /reflex  → the active pack's reflexes/main.be, as text/plain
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
// GET  /personality → the page for what follows
// GET  /pack     → {id, manifest, expressions, lines}: pack.json and the
//                  expression map as text, and the sentences of each one.
//                  /pack?id=zero is the pack that came with the firmware.
// POST /pack     → one change, see docs/config-api.md: 200 "saved" and in use, 422
//                  with the name of what is wrong, 503 when the bus is busy.
// POST /pack/try → {"expression", "text"}: shows it on the screen, saves nothing
//                  Both with the content-type of /reflex.
//
// Every POST but the next two answers 401 with "pin" or "password" to a browser
// that has not given it, in the modes that ask for one:
// POST /pin      → puts a PIN on the screen
// POST /login    → the PIN or the password as the whole body: 200 and a cookie,
//                  403 when wrong, 429 after too many. Same content-type.
//
// GET, POST /setup and the captive-portal probes answer only while the portal
// is open.
//
// Started whether or not the join succeeded: the portal can open later.
// Needs wifi_start first, which is what brings the TCP/IP stack up: without it
// this returns false.
bool webui_start();

}  // namespace buddy
