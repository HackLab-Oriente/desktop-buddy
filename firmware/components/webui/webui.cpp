#include "webui.h"
#include "access.h"
#include "brain.h"
#include "berry_host.h"
#include "bus.h"
#include "config.h"
#include "home.h"
#include "host_header.h"
#include "notes.h"
#include "pack.h"
#include "payload_parser.h"
#include "setup_page.h"
#include "reminders.h"
#include "timers.h"
#include "urldecode.h"
#include "utf8.h"
#include "net.h"
#include "voice.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctype.h>
#include <sys/stat.h>
#include <unistd.h>
#include <memory>
#include <mutex>

#include "cJSON.h"
#include "sdkconfig.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_system.h"
#include "lwip/sockets.h"

static const char* TAG = "webui";

namespace buddy {
namespace {

// The pages, from www/. In the app image and not in LittleFS because the portal
// has to exist on a blank board, and because that partition belongs to the
// pack: updating a page there would erase it.
#define WWW(sym)                                                 \
  extern const char sym##_start[] asm("_binary_" #sym "_start"); \
  extern const char sym##_end[] asm("_binary_" #sym "_end")
WWW(index_html_gz);
WWW(app_js_gz);
WWW(settings_html_gz);
WWW(settings_js_gz);
WWW(actions_html_gz);
WWW(actions_js_gz);
WWW(home_js_gz);
WWW(memory_html_gz);
WWW(memory_js_gz);
WWW(zone_js_gz);
WWW(clocks_js_gz);
WWW(cues_js_gz);
WWW(personality_html_gz);
WWW(personality_js_gz);
WWW(personality_css_gz);
WWW(packfile_js_gz);
WWW(packcheck_js_gz);
WWW(face_js_gz);
WWW(buddy_js_gz);
WWW(unlock_js_gz);
WWW(board_js_gz);
WWW(terminal_js_gz);
WWW(berry_js_gz);
WWW(program_js_gz);
WWW(blocks_js_gz);
WWW(blockdefs_js_gz);
WWW(style_css_gz);
WWW(blocks_css_gz);
WWW(favicon_svg_gz);
WWW(clock_woff2_gz);
WWW(mono_woff2_gz);
WWW(slab_woff2_gz);
WWW(cinzel_woff2_gz);
WWW(josefin_woff2_gz);
WWW(barlow_woff2_gz);
WWW(blockly_compressed_js_gz);
WWW(blocks_compressed_js_gz);
WWW(es_js_gz);
WWW(setup_html);
#undef WWW

// "no-cache": a new firmware brings a new page, and a cached half of the old one
// breaks it.
esp_err_t send_asset(httpd_req_t* req, const char* type, const char* start, const char* end,
                     const char* cache = "no-cache") {
  httpd_resp_set_type(req, type);
  httpd_resp_set_hdr(req, "Cache-Control", cache);
  return httpd_resp_send(req, start, end - start);
}

// Compressed when compiled, see CMakeLists.txt. Whole, style.css is twice what
// lwIP takes in one go, and a phone that walks away while it loads would hold
// the only httpd task until the send times out: up to 10 s. Blockly is too big
// for that in any case, but each browser asks for it once.
esp_err_t send_gzip(httpd_req_t* req, const char* type, const char* start, const char* end,
                    const char* cache = "no-cache") {
  httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
  return send_asset(req, type, start, end, cache);
}

// The address the client connected to, in network order. It tells the AP from
// the home LAN for good, which wifi_portal_up() cannot: httpd outlives both switches,
// so a request can be served in one mode after arriving in the other.
bool local_address(httpd_req_t* req, uint32_t* v4) {
  struct sockaddr_storage local = {};
  socklen_t len = sizeof(local);
  if (getsockname(httpd_req_to_sockfd(req), reinterpret_cast<struct sockaddr*>(&local), &len) != 0)
    return false;
  if (local.ss_family == AF_INET) {
    *v4 = reinterpret_cast<const struct sockaddr_in*>(&local)->sin_addr.s_addr;
  } else {
    // httpd listens on a dual-stack socket, so IPv4 arrives as ::ffff:a.b.c.d
    const auto* a = reinterpret_cast<const uint8_t*>(
        &reinterpret_cast<const struct sockaddr_in6*>(&local)->sin6_addr);
    memcpy(v4, a + 12, sizeof *v4);
  }
  return true;
}

// Two questions and not one negated, because they fail in opposite directions:
// when it cannot be told, /reflex must be refused and so must /setup.
//
// from_portal: could this have come over the AP? A POST /reflex queued behind a
// slow request would be served after the portal closed, and a reflex persists.
bool from_portal(httpd_req_t* req) {
  uint32_t v4 = 0;
  return wifi_portal_up() || !local_address(req, &v4) || v4 == htonl(kPortalAddress);
}

// surely_portal: did this certainly come over the AP? Otherwise any page open on
// the home LAN could loop POST /setup and win the moment BOOT opens the portal,
// moving the buddy to a network of its choosing.
bool surely_portal(httpd_req_t* req) {
  uint32_t v4 = 0;
  return wifi_portal_up() && local_address(req, &v4) && v4 == htonl(kPortalAddress);
}

// Everything that reads or changes what the owner has here: not from the
// provisioning AP, which is for whoever scanned the QR, and not through a name
// that is not ours. Answers for itself when it says no.
bool owner_only(httpd_req_t* req) {
  if (from_portal(req)) {
    httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Not in provisioning mode");
    return false;
  }
  char host[80] = {0};
  if (httpd_req_get_hdr_value_str(req, "Host", host, sizeof host) != ESP_OK || !host_ok(host)) {
    httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Open the buddy by its IP address or .local name");
    return false;
  }
  return true;
}

// For everything that changes something here: owner_only, and in the modes that
// ask for a PIN or a password, a browser that already gave it. Reading asks for
// nothing in any mode, except for the answers in GET /ask and
// what is in GET /notes and GET /reminders. The 401 says which mode, so that the page knows what to
// ask for.
bool may_change(httpd_req_t* req) {
  if (!owner_only(req)) return false;
  char token[40] = {0};
  size_t len = sizeof token;
  if (httpd_req_get_cookie_val(req, "buddy", token, &len) != ESP_OK) token[0] = '\0';
  if (access_granted(token)) return true;
  httpd_resp_set_status(req, "401 Unauthorized");
  httpd_resp_set_type(req, "text/plain; charset=utf-8");
  httpd_resp_sendstr(req, access_mode(config_get()) == AccessMode::kPassword ? "password" : "pin");
  return false;
}

// This origin can rewrite the reflexes and the config: no scripts from anywhere
// else, and no framing to trick a click out of the owner.
constexpr char kPolicy[] = "default-src 'self'; frame-ancestors 'none'";
// Blockly writes its own <style> and draws its arrows from a data: URI. Neither
// can run anything, and nothing here can be sent out through them.
constexpr char kBlocksPolicy[] =
    "default-src 'self'; style-src 'self' 'unsafe-inline'; img-src 'self' data:; frame-ancestors 'none'";

esp_err_t send_page(httpd_req_t* req, const char* start, const char* end, const char* policy = kPolicy) {
  httpd_resp_set_hdr(req, "Content-Security-Policy", policy);
  return send_gzip(req, "text/html; charset=utf-8", start, end);
}

esp_err_t get_root(httpd_req_t* req) {
  if (wifi_portal_up()) {
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/setup");
    return httpd_resp_send(req, nullptr, 0);
  }
  if (!owner_only(req)) return ESP_OK;
  return send_page(req, index_html_gz_start, index_html_gz_end, kBlocksPolicy);
}

esp_err_t get_settings(httpd_req_t* req) {
  if (!owner_only(req)) return ESP_OK;
  return send_page(req, settings_html_gz_start, settings_html_gz_end);
}

esp_err_t get_personality(httpd_req_t* req) {
  if (!owner_only(req)) return ESP_OK;
  return send_page(req, personality_html_gz_start, personality_html_gz_end);
}

esp_err_t get_actions(httpd_req_t* req) {
  if (!owner_only(req)) return ESP_OK;
  return send_page(req, actions_html_gz_start, actions_html_gz_end);
}

esp_err_t get_memory(httpd_req_t* req) {
  if (!owner_only(req)) return ESP_OK;
  return send_page(req, memory_html_gz_start, memory_html_gz_end);
}

// What a page loads. Static and the same for everyone: no guard.
struct Asset {
  const char* uri;
  const char* type;
  const char* start;
  const char* end;
  const char* cache = "no-cache";
};

constexpr char kJs[] = "text/javascript; charset=utf-8";
// Blockly is 200 KB and changes only with its version, which is in the path.
constexpr char kForever[] = "max-age=31536000, immutable";
#define BLOCKLY "/blockly-13.3.0/"
const Asset kAssets[] = {
    {"/app.js", kJs, app_js_gz_start, app_js_gz_end},
    {"/settings.js", kJs, settings_js_gz_start, settings_js_gz_end},
    {"/actions.js", kJs, actions_js_gz_start, actions_js_gz_end},
    {"/home.js", kJs, home_js_gz_start, home_js_gz_end},
    {"/memory.js", kJs, memory_js_gz_start, memory_js_gz_end},
    {"/zone.js", kJs, zone_js_gz_start, zone_js_gz_end},
    {"/clocks.js", kJs, clocks_js_gz_start, clocks_js_gz_end},
    {"/cues.js", kJs, cues_js_gz_start, cues_js_gz_end},
    {"/personality.js", kJs, personality_js_gz_start, personality_js_gz_end},
    {"/packfile.js", kJs, packfile_js_gz_start, packfile_js_gz_end},
    {"/packcheck.js", kJs, packcheck_js_gz_start, packcheck_js_gz_end},
    {"/face.js", kJs, face_js_gz_start, face_js_gz_end},
    {"/personality.css", "text/css; charset=utf-8", personality_css_gz_start, personality_css_gz_end},
    {"/buddy.js", kJs, buddy_js_gz_start, buddy_js_gz_end},
    {"/unlock.js", kJs, unlock_js_gz_start, unlock_js_gz_end},
    {"/board.js", kJs, board_js_gz_start, board_js_gz_end},
    {"/terminal.js", kJs, terminal_js_gz_start, terminal_js_gz_end},
    {"/berry.js", kJs, berry_js_gz_start, berry_js_gz_end},
    {"/style.css", "text/css; charset=utf-8", style_css_gz_start, style_css_gz_end},
    {"/program.js", kJs, program_js_gz_start, program_js_gz_end},
    {"/blocks.js", kJs, blocks_js_gz_start, blocks_js_gz_end},
    {"/blockdefs.js", kJs, blockdefs_js_gz_start, blockdefs_js_gz_end},
    {"/blocks.css", "text/css; charset=utf-8", blocks_css_gz_start, blocks_css_gz_end},
    {"/favicon.svg", "image/svg+xml", favicon_svg_gz_start, favicon_svg_gz_end},
    {"/clock.woff2", "font/woff2", clock_woff2_gz_start, clock_woff2_gz_end},
    {"/mono.woff2", "font/woff2", mono_woff2_gz_start, mono_woff2_gz_end},
    {"/slab.woff2", "font/woff2", slab_woff2_gz_start, slab_woff2_gz_end},
    {"/cinzel.woff2", "font/woff2", cinzel_woff2_gz_start, cinzel_woff2_gz_end},
    {"/josefin.woff2", "font/woff2", josefin_woff2_gz_start, josefin_woff2_gz_end},
    {"/barlow.woff2", "font/woff2", barlow_woff2_gz_start, barlow_woff2_gz_end},
    {BLOCKLY "blockly.js", kJs, blockly_compressed_js_gz_start, blockly_compressed_js_gz_end, kForever},
    {BLOCKLY "blocks.js", kJs, blocks_compressed_js_gz_start, blocks_compressed_js_gz_end, kForever},
    {BLOCKLY "es.js", kJs, es_js_gz_start, es_js_gz_end, kForever},
};
#undef BLOCKLY

esp_err_t get_asset(httpd_req_t* req) {
  const Asset& a = *static_cast<const Asset*>(req->user_ctx);
  return send_gzip(req, a.type, a.start, a.end, a.cache);
}

esp_err_t send_html(httpd_req_t* req, const std::string& page) {
  return send_asset(req, "text/html; charset=utf-8", page.data(), page.data() + page.size(), "no-store");
}

esp_err_t send_setup(httpd_req_t* req, std::string_view notice, std::string_view ssid) {
  const std::string page =
      setup_page({setup_html_start, static_cast<size_t>(setup_html_end - setup_html_start)}, notice, ssid);
  return send_html(req, page);
}

esp_err_t get_setup(httpd_req_t* req) {
  // Not wifi_portal_up(): while a network is tried, its LAN reaches us too.
  if (!surely_portal(req)) {
    return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Provisioning only allowed in AP mode");
  }
  // How the network somebody typed here is doing, or why it never connected.
  // Only by our address, which is where the portal sends every phone: the captive
  // DNS lends us every other name, so a page left open could read the answer.
  char host[80] = {0};
  if (httpd_req_get_hdr_value_str(req, "Host", host, sizeof host) != ESP_OK || !host_ok(host))
    return send_setup(req, "", "");

  const WifiTrial trial = wifi_trial();
  switch (trial.state) {
    case WifiTrial::State::kTrying:
      return send_html(req, trying_page(trial.ssid));
    case WifiTrial::State::kJoined: {
      const esp_err_t err = send_html(req, joined_page(trial.ssid));
      if (err == ESP_OK) wifi_trial_told();
      return err;
    }
    case WifiTrial::State::kFailed:
      return send_setup(req, join_failure_text(trial.why, trial.ssid, trial.has_password), trial.ssid);
    case WifiTrial::State::kError:
      return send_setup(req, "Buddy no pudo probar o guardar la red. Inténtalo otra vez.", trial.ssid);
    case WifiTrial::State::kNone:
      break;
  }
  if (const auto failed = wifi_failed_join())
    return send_setup(req, join_failure_text(failed->why, failed->ssid, failed->has_password),
                      failed->ssid);
  return send_setup(req, "", "");
}

// The whole body, for the small ones. Answers for itself when it fails.
bool read_body(httpd_req_t* req, char* buf) {
  size_t received = 0;
  int timeouts = 0;
  while (received < req->content_len) {
    const int ret = httpd_req_recv(req, buf + received, req->content_len - received);
    if (ret == HTTPD_SOCK_ERR_TIMEOUT) {
      // A pause is not an ending, but a client that announced N bytes and
      // then stops sending would park the only httpd task here for good.
      if (++timeouts < 3) continue;
      httpd_resp_send_err(req, HTTPD_408_REQ_TIMEOUT, "Request Timeout");
      return false;
    }
    if (ret <= 0) {
      httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad Request");
      return false;
    }
    received += ret;
  }
  return true;
}

esp_err_t post_setup(httpd_req_t* req) {
  if (!surely_portal(req)) {
    return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Provisioning only allowed in AP mode");
  }

  if (req->content_len > 255) {
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Payload too large");
  }

  char buf[256] = {0};
  if (!read_body(req, buf)) return ESP_FAIL;

  buddy::setup_payload_t payload;
  buddy::parse_setup_payload(buf, &payload);

  const NetworkChange network{payload.ssid, payload.pass};
  if (const char* wrong = network_error(network)) {
    httpd_resp_set_status(req, "400 Bad Request");
    if (strcmp(wrong, "wifi.psk") == 0)
      return send_setup(req, "La contraseña debe tener entre 8 y 63 caracteres.", payload.ssid);
    // Not echoed: too long, it arrives cut, maybe in the middle of a character.
    return send_setup(req, "El nombre de la red debe tener entre 1 y 32 caracteres.", "");
  }

  ESP_LOGI(TAG, "Captive portal received SSID: '%s' (len: %d)", payload.ssid, strlen(payload.ssid));
  ESP_LOGI(TAG, "Captive portal received Pass len: %d", strlen(payload.pass));

  // Only starts it: this is httpd's one task, and the page asks how it goes.
  wifi_try(network);
  httpd_resp_set_status(req, "303 See Other");
  httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/setup");
  return httpd_resp_send(req, nullptr, 0);
}

esp_err_t get_captive_portal(httpd_req_t* req) {
  if (wifi_portal_up()) {
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/setup");
    return httpd_resp_send(req, nullptr, 0);
  }
  return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Not Found");
}

esp_err_t get_reflex(httpd_req_t* req) {
  if (!owner_only(req)) return ESP_OK;

  // ESP-IDF's default response type is text/html, so a reflex containing a
  // <script> tag executes in the browser of whoever opens this URL.
  httpd_resp_set_type(req, "text/plain");
  httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
  FILE* f = fopen((pack_root() + "/reflexes/main.be").c_str(), "r");
  if (!f) {
    // Only "there is none" may look like a script: the editor lets the owner
    // save over whatever arrives here.
    if (errno == ENOENT) return httpd_resp_send(req, "# no script yet\n", HTTPD_RESP_USE_STRLEN);
    return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "fs");
  }
  char buf[512];
  size_t n;
  esp_err_t err = ESP_OK;
  while (err == ESP_OK && (n = fread(buf, 1, sizeof buf, f)) > 0)
    err = httpd_resp_send_chunk(req, buf, n);
  if (ferror(f)) err = ESP_FAIL;
  fclose(f);
  // Failing here drops the connection without the final chunk, so the browser
  // reports an error instead of showing half a script as the whole one.
  return err == ESP_OK ? httpd_resp_send_chunk(req, nullptr, 0) : ESP_FAIL;
}

// text/plain is on the CORS safelist, so a POST carrying it is a "simple
// request" and any page the owner visits can write here with no preflight and
// without reading the reply. Requiring a type that is NOT safelisted forces a
// preflight the device never answers.
bool content_type_ok(httpd_req_t* req) {
  char ct[64] = {0};
  if (httpd_req_get_hdr_value_str(req, "Content-Type", ct, sizeof ct) != ESP_OK)
    return false;
  return strncasecmp(ct, "application/json", 16) == 0;
}

esp_err_t send_text(httpd_req_t* req, const char* status, const char* text) {
  httpd_resp_set_status(req, status);
  httpd_resp_set_type(req, "text/plain; charset=utf-8");
  return httpd_resp_sendstr(req, text);
}

constexpr char kTooMany[] = "429 Too Many Requests";

// The content type here is so that a page from elsewhere cannot put a PIN where
// the face should be.
esp_err_t post_pin(httpd_req_t* req) {
  if (!owner_only(req)) return ESP_OK;
  if (!content_type_ok(req))
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "send content-type: application/json");
  if (access_mode(config_get()) != AccessMode::kPin) return send_text(req, "409 Conflict", "no pin here");
  switch (access_show_pin()) {
    case PinAnswer::kLocked: return send_text(req, kTooMany, "locked");
    case PinAnswer::kResting: return send_text(req, kTooMany, "wait");
    case PinAnswer::kShown: break;
  }
  return send_text(req, "200 OK", "shown");
}

// The body is the PIN or the password as it was typed, and nothing else.
esp_err_t post_login(httpd_req_t* req) {
  if (!owner_only(req)) return ESP_OK;
  if (!content_type_ok(req))
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "send content-type: application/json");
  if (req->content_len == 0 || req->content_len > kMaxPassword)
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "body must be 1..64 bytes");
  std::string typed(req->content_len, '\0');
  if (!read_body(req, typed.data())) return ESP_FAIL;

  std::string token;
  switch (access_login(typed, &token)) {
    case LoginAnswer::kWrong: return send_text(req, "403 Forbidden", "wrong");
    case LoginAnswer::kNoPin: return send_text(req, "403 Forbidden", "no pin");
    case LoginAnswer::kLocked: return send_text(req, kTooMany, "locked");
    case LoginAnswer::kIn: break;
  }
  // Strict: no other site can have the browser send it. No Secure, because
  // there is no HTTPS here.
  const std::string cookie = "buddy=" + token + "; Path=/; HttpOnly; SameSite=Strict";
  httpd_resp_set_hdr(req, "Set-Cookie", cookie.c_str());
  return send_text(req, "200 OK", "in");
}

// ?id= and ?pack=, or empty. Too long to be one is empty as well, or it would be
// cut into the name of another.
std::string query_value(httpd_req_t* req, const char* key) {
  char query[112] = {0}, value[52] = {0};   // over kMaxName
  if (httpd_req_get_url_query_str(req, query, sizeof query) != ESP_OK ||
      httpd_query_key_value(query, key, value, sizeof value) != ESP_OK)
    return "";
  return value;
}

// A page can stay open while another one, or a card, changes the pack. Saving
// then would write over a pack that its owner is not looking at.
bool other_pack(const std::string& pack) {
  return !pack.empty() && pack != pack_active();
}
constexpr char kConflict[] = "409 Conflict";

esp_err_t post_reflex(httpd_req_t* req) {
  if (!may_change(req)) return ESP_OK;

  if (!content_type_ok(req))
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "send content-type: application/json");
  // content_len is size_t and 0 for chunked transfers. Refusing both up front
  // is what keeps the truncation below from ever being reachable.
  if (req->content_len == 0 || req->content_len > kMaxScriptBytes)
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "body must be 1..32768 bytes");

  const std::string pack = query_value(req, "pack");

  // Never the real file. Opening that one with "w" truncated it before a single
  // byte arrived, so any interrupted upload -- or a Content-Length the size_t
  // conversion turned negative -- left the buddy with no reflexes at all,
  // reloaded it, and answered "ok".
  FILE* f = fopen(kStagedScript, "w");
  if (!f) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "fs");

  char buf[512];
  size_t remaining = req->content_len;
  bool ok = true;
  int timeouts = 0;
  while (remaining > 0) {
    const size_t want = remaining < sizeof buf ? remaining : sizeof buf;
    const int n = httpd_req_recv(req, buf, want);
    if (n == HTTPD_SOCK_ERR_TIMEOUT) {
      // A pause is not an ending, but a laptop that fell asleep mid-upload would
      // hold the only httpd task, and the portal could open with nobody serving.
      if (++timeouts < 3) continue;
      ok = false;
      break;
    }
    if (n <= 0) { ok = false; break; }
    if (fwrite(buf, 1, static_cast<size_t>(n), f) != static_cast<size_t>(n)) {
      ok = false;
      break;
    }
    remaining -= static_cast<size_t>(n);
  }
  if (fclose(f) != 0) ok = false;

  if (!ok || remaining != 0) {
    unlink(kStagedScript);
    return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "upload incomplete");
  }

  // Holds httpd's only task meanwhile. Every page waits, and none can start a
  // second upload over this one.
  const ReloadResult result = reflexes_replace([&] { return !other_pack(pack); });
  httpd_resp_set_type(req, "text/plain; charset=utf-8");
  httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
  switch (result.status) {
    case ReloadStatus::kLoaded:
      return httpd_resp_sendstr(req, pack_active().c_str());
    case ReloadStatus::kOtherPack:
      httpd_resp_set_status(req, kConflict);
      return httpd_resp_sendstr(req, "pack");
    case ReloadStatus::kRefused:
      httpd_resp_set_status(req, "422 Unprocessable Content");
      return httpd_resp_sendstr(req, result.error.c_str());
    case ReloadStatus::kBusy:
      httpd_resp_set_status(req, "503 Service Unavailable");
      return httpd_resp_sendstr(req, "busy");
    case ReloadStatus::kStuck:
      httpd_resp_set_status(req, "503 Service Unavailable");
      return httpd_resp_sendstr(req, "restarting");
    case ReloadStatus::kNoBerry:
      httpd_resp_set_status(req, "501 Not Implemented");
      return httpd_resp_sendstr(req, "built without Berry");
    case ReloadStatus::kNotSaved:
      break;
  }
  return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "not saved");
}

// Never the secrets: only whether there is one.
esp_err_t get_config(httpd_req_t* req) {
  if (!owner_only(req)) return ESP_OK;
  const Config config = config_get();
  const SavedNetwork wifi = wifi_saved();

  cJSON* root = cJSON_CreateObject();
  cJSON_AddNumberToObject(root, "schema", 1);
  cJSON* device = cJSON_AddObjectToObject(root, "device");
  cJSON_AddStringToObject(device, "name", config.device_name.c_str());
  cJSON* net = cJSON_AddObjectToObject(root, "wifi");
  cJSON_AddStringToObject(net, "ssid", wifi.ssid.c_str());
  cJSON_AddBoolToObject(net, "psk_set", wifi.has_password);
  cJSON* brain = cJSON_AddObjectToObject(root, "brain");
  cJSON_AddStringToObject(brain, "provider", "anthropic");
  cJSON_AddStringToObject(brain, "model", config.brain_model.c_str());
  cJSON_AddBoolToObject(brain, "api_key_set", !config.brain_api_key.empty());
  cJSON* auth = cJSON_AddObjectToObject(root, "auth");
  const AccessMode mode = access_mode(config);
  cJSON_AddStringToObject(auth, "mode", mode == AccessMode::kNone       ? "none"
                                        : mode == AccessMode::kPassword ? "password"
                                                                        : "pin");
  cJSON_AddBoolToObject(auth, "password_set", !config.auth_password.empty());
#if CONFIG_BUDDY_VOICE_ENABLED
  cJSON* voice = cJSON_AddObjectToObject(root, "voice");
  cJSON_AddStringToObject(voice, "stt", config.stt.c_str());
  cJSON_AddStringToObject(voice, "tts", config.tts.c_str());
  cJSON_AddStringToObject(voice, "follow_up", config.follow_up.c_str());
  cJSON_AddStringToObject(voice, "cues", config.voice_cues.c_str());
  cJSON_AddStringToObject(voice, "answers", config.voice_answers.c_str());
  const auto provider = [voice](const char* name, const std::string& key, const std::string& id,
                                const std::string& packs) {
    cJSON* item = cJSON_AddObjectToObject(voice, name);
    cJSON_AddBoolToObject(item, "api_key_set", !key.empty());
    cJSON_AddStringToObject(item, "voice", id.c_str());
    if (!packs.empty()) cJSON_AddStringToObject(item, "pack_voice", packs.c_str());
  };
  provider("elevenlabs", config.elevenlabs_key, config.elevenlabs_voice, pack_voice(VoiceOf::kElevenLabs));
  provider("openai", config.openai_key, config.openai_voice, pack_voice(VoiceOf::kOpenAi));
  if (const char* problem = voice_problem()) cJSON_AddStringToObject(voice, "problem", problem);
  if (voice_pack_refused()) cJSON_AddTrueToObject(voice, "pack_refused");
#endif
  cJSON* clock = cJSON_AddObjectToObject(root, "clock");
  cJSON_AddStringToObject(clock, "zone", config.clock_zone.c_str());
  cJSON_AddStringToObject(clock, "tz", config.clock_tz.c_str());
  cJSON_AddStringToObject(clock, "format", config.clock_format.c_str());
  cJSON_AddStringToObject(clock, "show", config.clock_show.c_str());
  cJSON_AddStringToObject(clock, "style", config.clock_style.c_str());
  cJSON* home = cJSON_AddObjectToObject(root, "home");
  cJSON_AddStringToObject(home, "address", config.home_address.c_str());
  cJSON_AddBoolToObject(home, "api_key_set", !config.home_key.empty());
  cJSON_AddStringToObject(home, "language", config.home_language.c_str());
  cJSON_AddStringToObject(home, "names", config.home_names.c_str());
  cJSON* pack = cJSON_AddObjectToObject(root, "pack");
  cJSON_AddStringToObject(pack, "active", pack_active().c_str());
  char* text = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  if (!text) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no memory");

  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  const esp_err_t err = httpd_resp_sendstr(req, text);
  cJSON_free(text);
  return err;
}

esp_err_t post_config(httpd_req_t* req) {
  if (!may_change(req)) return ESP_OK;
  if (!content_type_ok(req))
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "send content-type: application/json");
  constexpr size_t kMaxConfigBytes = 1024;
  if (req->content_len == 0 || req->content_len > kMaxConfigBytes)
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "body must be 1..1024 bytes");
  std::string body(req->content_len, '\0');
  if (!read_body(req, body.data())) return ESP_FAIL;

  ConfigChange change;
  std::string field;
  httpd_resp_set_type(req, "text/plain; charset=utf-8");
  if (!config_parse(body.data(), body.size(), &change, &field)) {
    httpd_resp_set_status(req, "422 Unprocessable Content");
    return httpd_resp_sendstr(req, field.c_str());
  }

  std::unique_lock<std::mutex> hold;
  if (change.wifi) {
    hold = wifi_hold();   // to the end, which is a restart
    if (from_portal(req))
      return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Not in provisioning mode");
  }

  if (!config_apply(change))
    return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "not saved");
  if (change.device_name) wifi_announce();
  if (!change.wifi) return httpd_resp_sendstr(req, "saved");

  // Answered first, unlike the portal: this answer travels over the very station
  // that has to stop. If saving fails, the restart brings the old network back.
  httpd_resp_sendstr(req, "restarting");
  vTaskDelay(pdMS_TO_TICKS(1000));   // the answer is still on its way
  wifi_save(*change.wifi);
  esp_restart();
  return ESP_OK;
}

// How long the bus may take to get to what a page asks of it.
constexpr int kBusWaitMs = 3000;

// For a call that writes a whole pack or runs its reflexes, and for the next one
// that finds the bus still at it.
constexpr int kPackWaitMs = 10000;

// A body that may be big. Not a string: that would come out of the internal RAM
// that WiFi and TLS live on, and one that does not fit restarts the board.
// Answers for itself when it returns null.
using BigBody = std::unique_ptr<char, void (*)(void*)>;
BigBody read_big_body(httpd_req_t* req) {
  BigBody body(static_cast<char*>(heap_caps_malloc_prefer(req->content_len, 2, MALLOC_CAP_SPIRAM,
                                                          MALLOC_CAP_DEFAULT)),
               heap_caps_free);
  if (!body) send_text(req, "503 Service Unavailable", "busy");
  else if (!read_body(req, body.get())) body.reset();
  return body;
}

// 200 with the id of the pack, or 422 with what is wrong with it.
esp_err_t send_change(httpd_req_t* req, const PackChange& result) {
  switch (result.status) {
    case PackChange::Status::kSaved: return send_text(req, "200 OK", result.detail.c_str());
    case PackChange::Status::kWrong: {
      const std::string text = result.detail.empty() ? result.field : result.field + ("\n" + result.detail);
      return send_text(req, "422 Unprocessable Content", text.c_str());
    }
    case PackChange::Status::kFailed: break;
  }
  return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "not saved");
}

// The active pack as its files have it, with all the sentences, or the one in
// ?id=: "zero" is for bringing back what came with the firmware.
esp_err_t get_pack(httpd_req_t* req) {
  if (!owner_only(req)) return ESP_OK;
  const std::string id = query_value(req, "id");
  std::string text;
  if (!bus().call([&] { text = pack_export(id); }, kBusWaitMs))
    return send_text(req, "503 Service Unavailable", "busy");
  if (text.empty())
    return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no such pack in flash");
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
  return httpd_resp_send(req, text.data(), text.size());
}

// The parsing is on the bus task as well: it nests, and httpd's stack is short.
esp_err_t post_pack(httpd_req_t* req) {
  if (!may_change(req)) return ESP_OK;
  if (!content_type_ok(req))
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "send content-type: application/json");
  if (req->content_len == 0) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "empty body");
  if (req->content_len > pack_change_limit())
    return send_text(req, "422 Unprocessable Content", "lines.size");
  const BigBody body = read_big_body(req);
  if (!body) return ESP_FAIL;

  PackChange result{PackChange::Status::kFailed};
  const std::string pack = query_value(req, "pack");
  bool other = false;
  if (!bus().call([&] {
        other = other_pack(pack);
        if (!other) result = pack_change(body.get(), req->content_len);
      }, kBusWaitMs))
    return send_text(req, "503 Service Unavailable", "busy");
  if (other) return send_text(req, kConflict, "pack");
  if (result.status == PackChange::Status::kSaved) result.detail = pack_active();
  return send_change(req, result);
}

esp_err_t get_packs(httpd_req_t* req) {
  if (!owner_only(req)) return ESP_OK;
  std::string text;
  if (!bus().call([&] { text = pack_list(); }, kPackWaitMs))
    return send_text(req, "503 Service Unavailable", "busy");
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
  return httpd_resp_send(req, text.data(), text.size());
}

esp_err_t post_packs(httpd_req_t* req) {
  if (!may_change(req)) return ESP_OK;
  if (!content_type_ok(req))
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "send content-type: application/json");
  if (req->content_len == 0 || req->content_len > 512)
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "body must be 1..512 bytes");
  std::string body(req->content_len, '\0');
  if (!read_body(req, body.data())) return ESP_FAIL;
  PackChange result{PackChange::Status::kFailed};
  if (!bus().call([&] { result = pack_order(body); }, kPackWaitMs))
    return send_text(req, "503 Service Unavailable", "busy");
  return send_change(req, result);
}

// A whole pack, as pack_store.h writes it. The page makes the .zip out of it.
esp_err_t get_pack_file(httpd_req_t* req) {
  if (!owner_only(req)) return ESP_OK;
  const std::string id = query_value(req, "id");
  std::string image;
  if (!bus().call([&] { image = pack_file(id); }, kPackWaitMs))
    return send_text(req, "503 Service Unavailable", "busy");
  if (image.empty()) return send_text(req, "404 Not Found", "pack");
  httpd_resp_set_type(req, "application/octet-stream");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
  return httpd_resp_send(req, image.data(), image.size());
}

esp_err_t post_pack_file(httpd_req_t* req) {
  if (!may_change(req)) return ESP_OK;
  if (!content_type_ok(req))
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "send content-type: application/json");
  if (req->content_len == 0) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "empty body");
  if (req->content_len > pack_upload_limit())
    return send_text(req, "422 Unprocessable Content", "file.size");
  const BigBody body = read_big_body(req);
  if (!body) return ESP_FAIL;
  PackChange result{PackChange::Status::kFailed};
  if (!bus().call([&] { result = pack_install(body.get(), req->content_len); }, kPackWaitMs))
    return send_text(req, "503 Service Unavailable", "busy");
  return send_change(req, result);
}

esp_err_t post_try(httpd_req_t* req) {
  if (!may_change(req)) return ESP_OK;
  if (!content_type_ok(req))
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "send content-type: application/json");
  if (req->content_len == 0 || req->content_len > 2048)
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "body must be 1..2048 bytes");
  std::string body(req->content_len, '\0');
  if (!read_body(req, body.data())) return ESP_FAIL;
  const char* wrong = nullptr;
  if (!bus().call([&] { wrong = pack_try(body); }, kBusWaitMs))
    return send_text(req, "503 Service Unavailable", "busy");
  return wrong ? send_text(req, "422 Unprocessable Content", wrong) : send_text(req, "200 OK", "shown");
}

// A number and nothing else, or 0, which is no id.
uint32_t id_of(const std::string& text) {
  if (text.empty() || text.size() > 9) return 0;
  uint32_t n = 0;
  for (const char c : text) {
    if (c < '0' || c > '9') return 0;
    n = n * 10 + static_cast<uint32_t>(c - '0');
  }
  return n;
}

// The owner talks to the buddy: the body is the question as it was typed. The
// answer takes seconds and this is httpd's one task, so what comes back is a number
// to ask for it with.
esp_err_t post_ask(httpd_req_t* req) {
  if (!may_change(req)) return ESP_OK;
  if (!content_type_ok(req))
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "send content-type: application/json");
  if (req->content_len == 0 || req->content_len > 500)
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "body must be 1..500 bytes");
  std::string text(req->content_len, '\0');
  if (!read_body(req, text.data())) return ESP_FAIL;
  uint32_t id = 0;
  if (const char* reason = brain_ask_owner(text, &id)) return send_text(req, "503 Service Unavailable", reason);
  return send_text(req, "202 Accepted", std::to_string(id).c_str());
}

// Reading, but not like the rest: what somebody asked is not for everyone on the
// network, so it wants the same as asking.
esp_err_t get_ask(httpd_req_t* req) {
  if (!may_change(req)) return ESP_OK;
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
  const OwnerAnswer answer = brain_owner_answer(id_of(query_value(req, "id")));
  switch (answer.state) {
    case OwnerAnswer::State::kWaiting: return send_text(req, "202 Accepted", "");
    case OwnerAnswer::State::kSaid: return send_text(req, "200 OK", answer.text.c_str());
    case OwnerAnswer::State::kFailed: return send_text(req, "502 Bad Gateway", answer.text.c_str());
    case OwnerAnswer::State::kUnknown: break;
  }
  return send_text(req, "404 Not Found", "id");
}

esp_err_t send_json(httpd_req_t* req, cJSON* json) {
  char* text = cJSON_PrintUnformatted(json);
  cJSON_Delete(json);
  if (!text) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no memory");
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  const esp_err_t err = httpd_resp_sendstr(req, text);
  cJSON_free(text);
  return err;
}

// A sentence for the owner's house, as it was typed and not by way of Claude. It is done
// for real. Holds httpd's one task for as long as home_try() may take.
esp_err_t post_home(httpd_req_t* req) {
  if (!may_change(req)) return ESP_OK;
  if (!content_type_ok(req))
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "send content-type: application/json");
  if (req->content_len == 0 || req->content_len > kMaxHomeOrder)
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "body must be 1..200 bytes");
  std::string text(req->content_len, '\0');
  if (!read_body(req, text.data())) return ESP_FAIL;
  if (!plain_line(text, kMaxHomeOrder)) return send_text(req, "422 Unprocessable Content", "text");
  const HomeAnswer answer = home_try(text);
  const char* state = "";
  switch (answer.state) {
    case HomeAnswer::State::kDone: state = "done"; break;
    case HomeAnswer::State::kSaid: state = "said"; break;
    case HomeAnswer::State::kPartly: state = "partly"; break;
    case HomeAnswer::State::kRefused: state = "refused"; break;
    case HomeAnswer::State::kSilent: state = "silent"; break;
    case HomeAnswer::State::kUnsent: state = "unsent"; break;
    case HomeAnswer::State::kNoEntry: state = "key"; break;
    case HomeAnswer::State::kStrange: state = "strange"; break;
    case HomeAnswer::State::kUnset: state = "unset"; break;
  }
  cJSON* out = cJSON_CreateObject();
  cJSON_AddStringToObject(out, "state", state);
  cJSON_AddStringToObject(out, "text", answer.text.c_str());
  return send_json(req, out);
}

// How long they are and nothing else, so open like every other reading.
esp_err_t get_timers(httpd_req_t* req) {
  if (!owner_only(req)) return ESP_OK;
  std::string text = "[";
  for (const TimerInfo& t : timers_list()) {
    char one[64];
    snprintf(one, sizeof one, "%s{\"id\":%u,\"total\":%u,\"left\":%u}", text.size() > 1 ? "," : "",
             static_cast<unsigned>(t.id), static_cast<unsigned>(t.total_s), static_cast<unsigned>(t.left_s));
    text += one;
  }
  text += "]";
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  return httpd_resp_send(req, text.data(), text.size());
}

// {"cancel": id}. An object and not the bare id: one day there will be a way to add.
// `out` is 0 when it is not one, and then the answer is out.
esp_err_t read_cancel(httpd_req_t* req, uint32_t* out) {
  *out = 0;
  if (!may_change(req)) return ESP_OK;
  if (!content_type_ok(req))
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "send content-type: application/json");
  if (req->content_len == 0 || req->content_len > 64)
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "body must be 1..64 bytes");
  std::string body(req->content_len, '\0');
  if (!read_body(req, body.data())) return ESP_FAIL;
  cJSON* order = cJSON_ParseWithLength(body.data(), body.size());
  const cJSON* cancel = cJSON_GetObjectItemCaseSensitive(order, "cancel");
  // cJSON cuts a number to an int by itself, so anything else is just no id.
  *out = cJSON_IsNumber(cancel) && cancel->valueint > 0 ? static_cast<uint32_t>(cancel->valueint) : 0;
  cJSON_Delete(order);
  return *out ? ESP_OK : send_text(req, "422 Unprocessable Content", "cancel");
}

esp_err_t post_timers(httpd_req_t* req) {
  uint32_t id;
  const esp_err_t err = read_cancel(req, &id);
  if (!id) return err;
  return timers_cancel(id) ? send_text(req, "200 OK", "cancelled") : send_text(req, "404 Not Found", "id");
}

// 500 and not 404 when the flash said no: it will still be told.
esp_err_t post_reminders(httpd_req_t* req) {
  uint32_t id;
  const esp_err_t err = read_cancel(req, &id);
  if (!id) return err;
  switch (reminders_change({id}, {})) {
    case ReminderResult::kSaved:
      // It is still in what was said, and from there Claude could set it again.
      brain_new_talk();
      return send_text(req, "200 OK", "cancelled");
    case ReminderResult::kNotFound: return send_text(req, "404 Not Found", "id");
    default: return send_text(req, "500 Internal Server Error", "not saved");
  }
}

// In the owner's words, so not for everyone on the network.
esp_err_t get_reminders(httpd_req_t* req) {
  if (!may_change(req)) return ESP_OK;
  cJSON* list = cJSON_CreateArray();
  for (const Reminder& reminder : reminders_list()) {
    cJSON* one = cJSON_CreateObject();
    cJSON_AddNumberToObject(one, "id", reminder.id);
    cJSON_AddStringToObject(one, "at", wall_text(reminder.when).c_str());
    cJSON_AddStringToObject(one, "text", reminder.text.c_str());
    cJSON_AddBoolToObject(one, "told", reminder.told);
    cJSON_AddItemToArray(list, one);
  }
  return send_json(req, list);
}

// What the buddy knows about its owner. Not for everyone on the network either.
esp_err_t get_notes(httpd_req_t* req) {
  if (!may_change(req)) return ESP_OK;
  cJSON* list = cJSON_CreateArray();
  for (const Note& note : notes_list()) {
    cJSON* one = cJSON_CreateObject();
    cJSON_AddNumberToObject(one, "id", note.id);
    cJSON_AddStringToObject(one, "text", note.text.c_str());
    cJSON_AddItemToArray(list, one);
  }
  return send_json(req, list);
}

// The body is the note as it was typed: a new one, or in place of the one that ?id=
// says. With no body that one is forgotten, or every one with ?id=all.
esp_err_t post_notes(httpd_req_t* req) {
  if (!may_change(req)) return ESP_OK;
  if (!content_type_ok(req))
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "send content-type: application/json");
  if (req->content_len > 500)
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "body must be 0..500 bytes");
  std::string text(req->content_len, '\0');
  if (!read_body(req, text.data())) return ESP_FAIL;
  const std::string which = query_value(req, "id");
  const uint32_t id = id_of(which);
  NoteResult result;
  if (which.empty()) result = notes_add(text);
  else if (!text.empty()) result = notes_replace(id, text);
  else if (which == "all") result = notes_clear();
  else result = notes_forget(id);
  // What was taken back is still in the conversation, and from there Claude would
  // say it again, or note it again.
  if (!which.empty() && result == NoteResult::kSaved) brain_new_talk();
  switch (result) {
    case NoteResult::kSaved: return send_text(req, "200 OK", "saved");
    case NoteResult::kBad: return send_text(req, "422 Unprocessable Content", "text");
    case NoteResult::kFull: return send_text(req, "422 Unprocessable Content", "full");
    case NoteResult::kNotFound: return send_text(req, "404 Not Found", "id");
    case NoteResult::kNotSaved: break;
  }
  return send_text(req, "500 Internal Server Error", "not saved");
}

struct Route {
  const char* uri;
  httpd_method_t method;
  esp_err_t (*fn)(httpd_req_t*);
};

constexpr Route kRoutes[] = {
    {"/", HTTP_GET, get_root},
    {"/settings", HTTP_GET, get_settings},
    {"/personality", HTTP_GET, get_personality},
    {"/actions", HTTP_GET, get_actions},
    {"/memory", HTTP_GET, get_memory},
    {"/notes", HTTP_GET, get_notes},
    {"/notes", HTTP_POST, post_notes},
    {"/ask", HTTP_GET, get_ask},
    {"/ask", HTTP_POST, post_ask},
    {"/home", HTTP_POST, post_home},
    {"/timers", HTTP_GET, get_timers},
    {"/timers", HTTP_POST, post_timers},
    {"/reminders", HTTP_GET, get_reminders},
    {"/reminders", HTTP_POST, post_reminders},
    {"/pack", HTTP_GET, get_pack},
    {"/pack", HTTP_POST, post_pack},
    {"/pack/try", HTTP_POST, post_try},
    {"/packs", HTTP_GET, get_packs},
    {"/packs", HTTP_POST, post_packs},
    {"/packs/file", HTTP_GET, get_pack_file},
    {"/packs/file", HTTP_POST, post_pack_file},
    {"/config", HTTP_GET, get_config},
    {"/config", HTTP_POST, post_config},
    {"/pin", HTTP_POST, post_pin},
    {"/login", HTTP_POST, post_login},
    {"/setup", HTTP_GET, get_setup},
    {"/setup", HTTP_POST, post_setup},
    {"/reflex", HTTP_GET, get_reflex},
    {"/reflex", HTTP_POST, post_reflex},
    {"/hotspot-detect.html", HTTP_GET, get_captive_portal},
    {"/generate_204", HTTP_GET, get_captive_portal},
    {"/generate_204", HTTP_HEAD, get_captive_portal},
    {"/*", HTTP_GET, get_captive_portal},   // last: the first match wins
};

}  // namespace

bool webui_start() {
  if (!wifi_ready()) {
    ESP_LOGE(TAG, "no web ui without a network stack");
    return false;
  }
  httpd_handle_t server = nullptr;
  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
  // Without this, idle sockets take every slot and never yield one.
  cfg.lru_purge_enable = true;
  // The default 4096 left 924 bytes free on a board, after GET /reflex.
  cfg.stack_size = 5120;
  // Of lwIP's sockets (CONFIG_LWIP_MAX_SOCKETS) three are httpd's own, the brain
  // keeps one open, voice up to three and the last is for the portal's DNS or, without
  // the portal, for Home Assistant. Too
  // many here and an accept() fails while httpd still sees a free slot, so the
  // LRU purge never runs.
  cfg.max_open_sockets = 5;
  cfg.max_uri_handlers = sizeof kAssets / sizeof *kAssets + sizeof kRoutes / sizeof *kRoutes;
  cfg.uri_match_fn = httpd_uri_match_wildcard;

  const esp_err_t err = httpd_start(&server, &cfg);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "no web ui: %s", esp_err_to_name(err));
    return false;
  }
  const auto add = [&](const httpd_uri_t& u) {
    const esp_err_t e = httpd_register_uri_handler(server, &u);
    if (e != ESP_OK) ESP_LOGE(TAG, "route %s: %s", u.uri, esp_err_to_name(e));
  };
  for (const Asset& a : kAssets) add({a.uri, HTTP_GET, get_asset, const_cast<Asset*>(&a)});
  for (const Route& r : kRoutes) add({r.uri, r.method, r.fn, nullptr});   // after: it ends in /*
  ESP_LOGI(TAG, "web ui up — open http://<device-ip>/");
  return true;
}

}  // namespace buddy
