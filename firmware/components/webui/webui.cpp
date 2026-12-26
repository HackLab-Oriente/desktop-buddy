#include "webui.h"
#include "berry_host.h"
#include "bus.h"
#include "config.h"
#include "host_header.h"
#include "payload_parser.h"
#include "setup_page.h"
#include "urldecode.h"
#include "dns_parser.h"
#include "net_policy.h"

#include <atomic>
#include <cerrno>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <ctype.h>
#include <sys/stat.h>
#include <unistd.h>
#include <mutex>

#include "bootloader_random.h"
#include "cJSON.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "nvs.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "mdns.h"
#include "lwip/sockets.h"

static const char* TAG = "webui";

namespace buddy {
namespace {

EventGroupHandle_t s_wifi_events;
constexpr int kOnline = BIT0;   // has an address, and SNTP has been started
constexpr int kPortal = BIT1;   // the first portal is up
std::atomic<bool> s_ap_mode{false};   // read by httpd, wifi events and the portal task
std::atomic<bool> s_close_asked{false};
std::atomic<bool> s_open_asked{false};
std::atomic<bool> s_portal_alive{false};  // portal_task exists, or is about to
std::atomic<bool> s_has_ip{false};
std::atomic<bool> s_need_connect{false};
std::atomic<bool> s_sta_started{false};
bool s_has_creds = false;             // written once, before the net task exists
char s_ssid[33] = {};                 // likewise: the network this boot tries to join
bool s_has_pass = false;              // likewise
std::atomic<JoinFailure> s_join_failure{JoinFailure::kUnknown};

// Held by whoever is changing what the radio does: opening the portal, closing
// it, or saving a network. That last one, from POST /setup or POST /config,
// lets go only if saving fails; otherwise it ends in a restart. Closing the AP
// under it would cut the answer off, or start the station halfway.
std::mutex s_portal_mu;

// The name changed and net_task has to announce it: mdns is not safe to use
// from httpd while the portal opens or closes.
std::atomic<bool> s_announce{false};

JoinFailure join_failure(uint8_t reason) {
  switch (reason) {
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_AUTH_FAIL:
      return JoinFailure::kPassword;
    case WIFI_REASON_NO_AP_FOUND:
      return JoinFailure::kNotFound;
    case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
    case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:
      return JoinFailure::kSecurity;
    default:
      return JoinFailure::kUnknown;
  }
}

// Only takes notes; net_task acts on them. Reconnecting from here meant that one
// esp_wifi_connect() returning an error ended the retries until the next boot.
void wifi_handler(void*, esp_event_base_t base, int32_t id, void* data) {
  if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
    s_sta_started = true;
    s_need_connect = true;
  } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
    if (s_has_ip.exchange(false)) ESP_LOGW(TAG, "wifi lost, retrying");
    // One attempt can miss a network that is there. One that got as far as the
    // password says more, so nothing later replaces it.
    const JoinFailure why = join_failure(static_cast<wifi_event_sta_disconnected_t*>(data)->reason);
    if (why != JoinFailure::kUnknown && s_join_failure != JoinFailure::kPassword) s_join_failure = why;
    s_need_connect = true;
  } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_STOP) {
    s_sta_started = false;
    s_has_ip = false;
  } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    auto* ev = static_cast<ip_event_got_ip_t*>(data);
    ESP_LOGI(TAG, "got ip: " IPSTR, IP2STR(&ev->ip_info.ip));
    s_has_ip = true;
  } else if (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP) {
    s_has_ip = false;   // still associated: the lease ran out
  }
}

// "This network came from the portal and has not connected yet." It is what
// tells a typo, which needs the QR back, from a router that is down, which
// does not. Losing the mark is harmless: BOOT still opens the portal.
constexpr char kNvsNamespace[] = "buddy";
constexpr char kNvsUnproven[] = "wifi.unproven";

bool load_unproven() {
  nvs_handle_t h;
  if (nvs_open(kNvsNamespace, NVS_READONLY, &h) != ESP_OK) return false;
  uint8_t v = 0;
  nvs_get_u8(h, kNvsUnproven, &v);
  nvs_close(h);
  return v != 0;
}

esp_err_t save_unproven(bool on) {
  nvs_handle_t h;
  esp_err_t err = nvs_open(kNvsNamespace, NVS_READWRITE, &h);
  if (err == ESP_OK) {
    err = nvs_set_u8(h, kNvsUnproven, on);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
  }
  if (err != ESP_OK) ESP_LOGW(TAG, "wifi mark not saved: %s", esp_err_to_name(err));
  return err;
}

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
WWW(buddy_js_gz);
WWW(board_js_gz);
WWW(terminal_js_gz);
WWW(berry_js_gz);
WWW(program_js_gz);
WWW(blocks_js_gz);
WWW(blockdefs_js_gz);
WWW(style_css_gz);
WWW(blocks_css_gz);
WWW(favicon_svg_gz);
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
// the home LAN for good, which s_ap_mode cannot: httpd outlives both switches,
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

constexpr uint32_t kApAddress = 0xC0A80401;   // 192.168.4.1, host order

// Two questions and not one negated, because they fail in opposite directions:
// when it cannot be told, /reflex must be refused and so must /setup.
//
// from_portal: could this have come over the AP? A POST /reflex queued behind a
// slow request would be served after the portal closed, and a reflex persists.
bool from_portal(httpd_req_t* req) {
  uint32_t v4 = 0;
  return s_ap_mode || !local_address(req, &v4) || v4 == htonl(kApAddress);
}

// surely_portal: did this certainly come over the AP? Otherwise any page open on
// the home LAN could loop POST /setup and win the moment BOOT opens the portal,
// moving the buddy to a network of its choosing.
bool surely_portal(httpd_req_t* req) {
  uint32_t v4 = 0;
  return s_ap_mode && local_address(req, &v4) && v4 == htonl(kApAddress);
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
  if (s_ap_mode) {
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
    {"/buddy.js", kJs, buddy_js_gz_start, buddy_js_gz_end},
    {"/board.js", kJs, board_js_gz_start, board_js_gz_end},
    {"/terminal.js", kJs, terminal_js_gz_start, terminal_js_gz_end},
    {"/berry.js", kJs, berry_js_gz_start, berry_js_gz_end},
    {"/style.css", "text/css; charset=utf-8", style_css_gz_start, style_css_gz_end},
    {"/program.js", kJs, program_js_gz_start, program_js_gz_end},
    {"/blocks.js", kJs, blocks_js_gz_start, blocks_js_gz_end},
    {"/blockdefs.js", kJs, blockdefs_js_gz_start, blockdefs_js_gz_end},
    {"/blocks.css", "text/css; charset=utf-8", blocks_css_gz_start, blocks_css_gz_end},
    {"/favicon.svg", "image/svg+xml", favicon_svg_gz_start, favicon_svg_gz_end},
    {BLOCKLY "blockly.js", kJs, blockly_compressed_js_gz_start, blockly_compressed_js_gz_end, kForever},
    {BLOCKLY "blocks.js", kJs, blocks_compressed_js_gz_start, blocks_compressed_js_gz_end, kForever},
    {BLOCKLY "es.js", kJs, es_js_gz_start, es_js_gz_end, kForever},
};
#undef BLOCKLY

esp_err_t get_asset(httpd_req_t* req) {
  const Asset& a = *static_cast<const Asset*>(req->user_ctx);
  return send_gzip(req, a.type, a.start, a.end, a.cache);
}

esp_err_t send_setup(httpd_req_t* req, std::string_view notice, std::string_view ssid) {
  const std::string page =
      setup_page({setup_html_start, static_cast<size_t>(setup_html_end - setup_html_start)}, notice, ssid);
  return send_asset(req, "text/html; charset=utf-8", page.data(), page.data() + page.size());
}

esp_err_t get_setup(httpd_req_t* req) {
  if (!s_ap_mode) {
    return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Provisioning only allowed in AP mode");
  }
  // The mark is still there: the network somebody typed here never connected.
  // Only by our address, which is where the portal sends every phone: the captive
  // DNS lends us every other name, so a page left open could read the answer.
  char host[80] = {0};
  if (s_has_creds && httpd_req_get_hdr_value_str(req, "Host", host, sizeof host) == ESP_OK &&
      host_ok(host) && load_unproven())
    return send_setup(req, join_failure_text(s_join_failure, s_ssid, s_has_pass), s_ssid);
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

// Call it with s_portal_mu held and a mode that includes the station. Never
// ESP_ERROR_CHECK: what it saves was typed by somebody, and NVS can be full.
// The network is new until it connects: if it never does, the portal opens by
// itself.
esp_err_t save_network(wifi_config_t* cfg) {
  wifi_config_t before = {};
  const bool can_undo = esp_wifi_get_config(WIFI_IF_STA, &before) == ESP_OK;
  esp_err_t err = esp_wifi_set_storage(WIFI_STORAGE_FLASH);
  if (err == ESP_OK) err = esp_wifi_set_config(WIFI_IF_STA, cfg);
  // After the credentials: the other way round, a rejected password would leave
  // the mark on the old network, which did work. Without the mark a typo never
  // brings the QR back, so that counts as not saved too.
  if (err == ESP_OK) err = save_unproven(true);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "network not saved: %s", esp_err_to_name(err));
    if (can_undo) esp_wifi_set_config(WIFI_IF_STA, &before);
  }
  return err;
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

  if (const char* wrong = network_error({payload.ssid, payload.pass})) {
    httpd_resp_set_status(req, "400 Bad Request");
    if (strcmp(wrong, "wifi.psk") == 0)
      return send_setup(req, "La contraseña debe tener entre 8 y 63 caracteres.", payload.ssid);
    // Not echoed: too long, it arrives cut, maybe in the middle of a character.
    return send_setup(req, "El nombre de la red debe tener entre 1 y 32 caracteres.", "");
  }

  ESP_LOGI(TAG, "Captive portal received SSID: '%s' (len: %d)", payload.ssid, strlen(payload.ssid));
  ESP_LOGI(TAG, "Captive portal received Pass len: %d", strlen(payload.pass));

  wifi_config_t cfg = {};
  memcpy(cfg.sta.ssid, payload.ssid, strlen(payload.ssid));
  strlcpy(reinterpret_cast<char*>(cfg.sta.password), payload.pass, sizeof(cfg.sta.password));
  
  std::lock_guard<std::mutex> lock(s_portal_mu);   // once saved, held until the restart
  if (!surely_portal(req)) {
    return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Provisioning only allowed in AP mode");
  }

  // Saved before answering, so the page never promises what did not happen. The
  // AP has to stay up to carry that answer; the station is only there because
  // the driver refuses its config without it, and net_task does not connect it
  // while the portal is open.
  esp_err_t err = esp_wifi_set_mode(WIFI_MODE_APSTA);
  if (err == ESP_OK) err = save_network(&cfg);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "portal stays open: %s", esp_err_to_name(err));
    esp_wifi_set_mode(WIFI_MODE_AP);
    httpd_resp_set_status(req, "500 Internal Server Error");
    return send_setup(req, "Buddy no pudo guardar la red. Inténtalo otra vez.", payload.ssid);
  }

  httpd_resp_set_type(req, "text/html; charset=utf-8");
  httpd_resp_sendstr(req,
                     "<!doctype html><meta charset='utf-8'><title>Probando la conexión</title>"
                     "<meta name='viewport' content='width=device-width, initial-scale=1.0'>"
                     "<body style='font-family:sans-serif;text-align:center;margin:2em 1em'>"
                     "<h2>Probando la conexión…</h2>"
                     "<p>Buddy se reinicia y prueba la red. Si no lo consigue, en medio minuto vuelve a "
                     "mostrar el código QR, y esta página dirá qué falló.</p></body>");
  vTaskDelay(pdMS_TO_TICKS(1000));   // the answer is still on its way
  esp_restart();
  return ESP_OK;
}

esp_err_t get_captive_portal(httpd_req_t* req) {
  if (s_ap_mode) {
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
  FILE* f = fopen("/flash/reflexes/main.be", "r");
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

esp_err_t post_reflex(httpd_req_t* req) {
  if (!owner_only(req)) return ESP_OK;

  if (!content_type_ok(req))
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "send content-type: application/json");
  // content_len is size_t and 0 for chunked transfers. Refusing both up front
  // is what keeps the truncation below from ever being reachable.
  if (req->content_len == 0 || req->content_len > kMaxScriptBytes)
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "body must be 1..32768 bytes");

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
  const ReloadResult result = reflexes_replace();
  httpd_resp_set_type(req, "text/plain; charset=utf-8");
  httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
  switch (result.status) {
    case ReloadStatus::kLoaded:
      return httpd_resp_sendstr(req, "loaded");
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

// The .local name, while on the home network. The portal has its own, "config",
// and takes the responder down when it closes; hence every time, and not once.
// Only from net_task, which is also the one that opens the portal.
// False when some of it did not go in: the responder refuses while its queue is
// full, which happens during a TLS handshake. Then it has to be asked again.
bool announce() {
  return mdns_init() == ESP_OK &&
         mdns_hostname_set(config_get().device_name.c_str()) == ESP_OK &&
         mdns_instance_name_set("Desktop Buddy") == ESP_OK &&
         (mdns_service_exists("_http", "_tcp", nullptr) ||
          mdns_service_add(nullptr, "_http", "_tcp", 80, nullptr, 0) == ESP_OK);
}

// Never the secrets: only whether there is one.
esp_err_t get_config(httpd_req_t* req) {
  if (!owner_only(req)) return ESP_OK;
  const Config config = config_get();
  wifi_config_t wifi = {};
  esp_wifi_get_config(WIFI_IF_STA, &wifi);
  char ssid[sizeof wifi.sta.ssid + 1] = {};   // 32 bytes come without a NUL
  memcpy(ssid, wifi.sta.ssid, sizeof wifi.sta.ssid);

  cJSON* root = cJSON_CreateObject();
  cJSON_AddNumberToObject(root, "schema", 1);
  cJSON* device = cJSON_AddObjectToObject(root, "device");
  cJSON_AddStringToObject(device, "name", config.device_name.c_str());
  cJSON* net = cJSON_AddObjectToObject(root, "wifi");
  cJSON_AddStringToObject(net, "ssid", ssid);
  cJSON_AddBoolToObject(net, "psk_set", wifi.sta.password[0] != 0);
  cJSON* brain = cJSON_AddObjectToObject(root, "brain");
  cJSON_AddStringToObject(brain, "provider", "anthropic");
  cJSON_AddStringToObject(brain, "model", config.brain_model.c_str());
  cJSON_AddBoolToObject(brain, "api_key_set", !config.brain_api_key.empty());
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
  if (!owner_only(req)) return ESP_OK;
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

  std::unique_lock<std::mutex> lock(s_portal_mu, std::defer_lock);
  if (change.wifi) {
    lock.lock();   // to the end, which is a restart: see s_portal_mu
    if (from_portal(req))
      return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Not in provisioning mode");
  }

  if (!config_apply(change))
    return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "not saved");
  if (change.device_name) s_announce = true;
  if (!change.wifi) return httpd_resp_sendstr(req, "saved");

  wifi_config_t cfg = {};
  memcpy(cfg.sta.ssid, change.wifi->ssid.data(), change.wifi->ssid.size());
  memcpy(cfg.sta.password, change.wifi->psk.data(), change.wifi->psk.size());
  // Answered first, unlike the portal: this answer travels over the very station
  // that has to stop. If saving fails, the restart brings the old network back.
  httpd_resp_sendstr(req, "restarting");
  vTaskDelay(pdMS_TO_TICKS(1000));   // the answer is still on its way
  esp_wifi_stop();
  save_network(&cfg);
  esp_restart();
  return ESP_OK;
}

struct Route {
  const char* uri;
  httpd_method_t method;
  esp_err_t (*fn)(httpd_req_t*);
};

constexpr Route kRoutes[] = {
    {"/", HTTP_GET, get_root},
    {"/settings", HTTP_GET, get_settings},
    {"/config", HTTP_GET, get_config},
    {"/config", HTTP_POST, post_config},
    {"/setup", HTTP_GET, get_setup},
    {"/setup", HTTP_POST, post_setup},
    {"/reflex", HTTP_GET, get_reflex},
    {"/reflex", HTTP_POST, post_reflex},
    {"/hotspot-detect.html", HTTP_GET, get_captive_portal},
    {"/generate_204", HTTP_GET, get_captive_portal},
    {"/generate_204", HTTP_HEAD, get_captive_portal},
    {"/*", HTTP_GET, get_captive_portal},   // last: the first match wins
};

// Takes the AP down and goes back to being a creature. With saved credentials
// the station keeps retrying (net_task reconnects on every drop); without them
// the radio stays off until BOOT is held or the next boot. Returns false if the
// portal is still open, in which case the QR must stay up too.
bool close_portal() {
  std::unique_lock<std::mutex> lock(s_portal_mu, std::try_to_lock);
  if (!lock.owns_lock()) return false;   // credentials are being saved

  // Never ESP_ERROR_CHECK here: a gesture must not be able to reboot the buddy.
  esp_err_t err = esp_wifi_stop();
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "portal still open: %s", esp_err_to_name(err));
    return false;
  }
  // Only after the AP is gone. Requests it already delivered are still queued
  // in httpd; from_portal() is what keeps those away from /reflex.
  s_ap_mode = false;
  mdns_free();

  err = esp_wifi_set_mode(WIFI_MODE_STA);
  if (err == ESP_OK && s_has_creds) err = esp_wifi_start();
  if (err != ESP_OK) ESP_LOGE(TAG, "no station: %s", esp_err_to_name(err));
  ESP_LOGI(TAG, "portal closed, %s", s_has_creds ? "retrying wifi" : "no network saved");
  bus().publish("config.closed");
  return true;
}

int open_dns_socket() {
  int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
  if (sock < 0) {
    ESP_LOGE(TAG, "DNS socket failed");
    return -1;
  }
  struct sockaddr_in server_addr = {};
  server_addr.sin_family = AF_INET;
  server_addr.sin_addr.s_addr = htonl(INADDR_ANY);
  server_addr.sin_port = htons(53);
  if (bind(sock, (struct sockaddr*)&server_addr, sizeof(server_addr)) < 0) {
    ESP_LOGE(TAG, "DNS bind failed");
    close(sock);
    return -1;
  }
  // So the loop below gets to look at s_close_asked with no client around.
  struct timeval timeout = {};
  timeout.tv_usec = 250 * 1000;
  if (setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) < 0) {
    ESP_LOGE(TAG, "DNS timeout failed");
    close(sock);
    return -1;
  }
  return sock;
}

// Captive DNS, and the one place the portal is closed from: stopping wifi
// blocks, so it cannot happen in a bus handler. Without DNS the portal still
// works by address, so the task stays alive to be able to close it.
void portal_task(void*) {
  const int sock = open_dns_socket();
  char buf[512];
  for (;;) {
    if (s_close_asked.exchange(false) && close_portal()) break;
    if (sock < 0) {
      vTaskDelay(pdMS_TO_TICKS(250));
      continue;
    }
    struct sockaddr_in client_addr;
    socklen_t client_len = sizeof(client_addr);
    const int len = recvfrom(sock, buf, sizeof(buf), 0, (struct sockaddr*)&client_addr, &client_len);
    if (len < 0) {
      // A timeout already waited. Anything else returns at once, and at this
      // priority a persistent error would starve the face.
      if (errno != EAGAIN && errno != EWOULDBLOCK) vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }

    size_t new_len = buddy::process_dns_query(reinterpret_cast<uint8_t*>(buf), len, sizeof(buf));
    if (new_len == 0) continue;

    sendto(sock, buf, new_len, 0, (struct sockaddr*)&client_addr, client_len);
  }
  if (sock >= 0) close(sock);
  s_portal_alive = false;   // last: net_task may open the next one from here on
  vTaskDelete(nullptr);
}

// "buddy-" and 64 random bits: anyone nearby can record a WPA2 handshake and
// guess offline, and 32 bits do not outlast that.
//
// Call it with wifi stopped. The S3's generator is only guaranteed to be random
// while a noise source feeds it, and "wifi started" does not promise one: the
// station sleeps with RF off, connected or not. This borrows the SAR ADC
// instead, and must give it back before the radio starts again.
constexpr size_t kApPassLen = 6 + 16;
void make_ap_pass(char (&out)[kApPassLen + 1]) {
  uint32_t r[2];
  bootloader_random_enable();
  esp_fill_random(r, sizeof r);
  bootloader_random_disable();
  snprintf(out, sizeof out, "buddy-%08" PRIx32 "%08" PRIx32, r[0], r[1]);
}

// Runs on net_task. On failure it leaves s_portal_alive false, which the policy
// reads as "closed" and goes back to the station.
void open_portal() {
  // Without it, a network being saved finds the radio in AP mode, where the
  // driver refuses it, and the buddy restarts on the old one.
  std::unique_lock<std::mutex> lock(s_portal_mu);
  s_portal_alive = true;
  s_close_asked = false;   // a gesture meant for the previous portal

  // No ESP_ERROR_CHECK from here on: this runs hours after boot, on a button
  // press. A STA that was never started is fine to stop; v6.1 answers ESP_OK
  // but does not document it, and a buddy with no network depends on it.
  esp_err_t err = esp_wifi_stop();
  if (err == ESP_ERR_WIFI_NOT_STARTED) err = ESP_OK;
  s_ap_mode = true;
  char pass_ap[kApPassLen + 1] = {};
  if (err == ESP_OK) make_ap_pass(pass_ap);   // if not, no AP comes up either
  if (err == ESP_OK) err = esp_wifi_set_mode(WIFI_MODE_AP);

  uint8_t mac[6] = {};
  esp_wifi_get_mac(WIFI_IF_STA, mac);
  char ssid_ap[32];
  snprintf(ssid_ap, sizeof(ssid_ap), "buddy-%02x%02x", mac[4], mac[5]);

  wifi_config_t ap_cfg = {};
  strlcpy(reinterpret_cast<char*>(ap_cfg.ap.ssid), ssid_ap, sizeof(ap_cfg.ap.ssid));
  ap_cfg.ap.ssid_len = strlen(ssid_ap);
  ap_cfg.ap.channel = 1;
  strlcpy(reinterpret_cast<char*>(ap_cfg.ap.password), pass_ap, sizeof(ap_cfg.ap.password));
  ap_cfg.ap.authmode = WIFI_AUTH_WPA2_PSK;
  ap_cfg.ap.max_connection = 4;
  ap_cfg.ap.pmf_cfg.required = false;
  if (err == ESP_OK) err = esp_wifi_set_config(WIFI_IF_AP, &ap_cfg);
  if (err == ESP_OK) err = esp_wifi_start();
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "no portal: %s", esp_err_to_name(err));
    esp_wifi_stop();
    s_ap_mode = false;
    s_portal_alive = false;
    return;
  }

  lock.unlock();   // close_portal(), below, takes it

  mdns_init();
  mdns_hostname_set("config");
  mdns_instance_name_set("Desktop Buddy");

  // Before anything that can close the portal: config.closed overtaking
  // config.setup would leave the QR of a dead AP on screen for good.
  bus().publish("config.setup", ssid_ap);

  if (xTaskCreatePinnedToCore(portal_task, "portal", 4096, nullptr, 5, nullptr, 0) != pdPASS) {
    // Nothing else can close it, so an AP without its task would be the very
    // state this file exists to avoid.
    ESP_LOGE(TAG, "no memory for the portal task");
    close_portal();
    s_portal_alive = false;
    return;
  }
  ESP_LOGI(TAG, "portal open: %s", ssid_ap);
}

// Runs on the lwIP task, again on every resync; only the first one is news.
void on_time_sync(struct timeval*) {
  static std::atomic<bool> told{false};
  if (!told.exchange(true)) bus().publish("time.synced");
}

// The first address may arrive long after boot, so whatever needs a network
// starts here and not in wifi_start.
void went_online() {
  static bool sntp_started = false;
  if (!sntp_started) {
    // TLS certificate validation needs real time — the chip boots in 1970.
    esp_sntp_config_t sntp_cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    sntp_cfg.sync_cb = on_time_sync;
    const esp_err_t err = esp_netif_sntp_init(&sntp_cfg);
    sntp_started = err == ESP_OK;
    if (err != ESP_OK) ESP_LOGE(TAG, "no sntp: %s", esp_err_to_name(err));
  }
  if (load_unproven()) save_unproven(false);
  s_announce = true;
  xEventGroupSetBits(s_wifi_events, kOnline);
}

bool portal_has_client() {
  wifi_sta_list_t list = {};
  return esp_wifi_ap_get_sta_list(&list) == ESP_OK && list.num > 0;
}

// A safety net under the event-driven retries: a station that never started, or
// an attempt whose outcome never arrived, would otherwise wait forever.
void kick_station() {
  if (!s_sta_started) {
    if (esp_wifi_set_mode(WIFI_MODE_STA) == ESP_OK) esp_wifi_start();
    return;
  }
  // Associated but with no address yet is DHCP's business; leave it alone.
  wifi_ap_record_t ap;
  if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) s_need_connect = true;
}

// The one place that decides between station and portal, for the life of the
// buddy. The rules are in net_policy.h; this only carries them out.
void net_task(void*) {
  auto now_ms = [] { return esp_timer_get_time() / 1000; };
  NetPolicy policy(s_has_creds, load_unproven(), now_ms());
  int64_t announce_at = 0;
  for (;;) {
    NetPolicy::Input in = {};
    in.now_ms = now_ms();
    in.has_ip = s_has_ip;
    in.portal_up = s_portal_alive;
    in.has_client = policy.state() == NetPolicy::State::kPortal && portal_has_client();
    in.open_asked = s_open_asked.exchange(false);

    switch (policy.tick(in)) {
      case NetPolicy::Action::kOpenPortal:
        open_portal();
        if (s_portal_alive) xEventGroupSetBits(s_wifi_events, kPortal);
        break;
      case NetPolicy::Action::kClosePortal:
        s_close_asked = true;   // portal_task owns the closing
        break;
      case NetPolicy::Action::kWentOnline:
        went_online();
        break;
      case NetPolicy::Action::kKickSta:
        kick_station();
        break;
      case NetPolicy::Action::kNone:
        break;
    }

    if (s_has_ip && !s_portal_alive && in.now_ms >= announce_at && s_announce.exchange(false) && !announce()) {
      s_announce = true;
      announce_at = in.now_ms + 2000;
    }

    if (policy.state() == NetPolicy::State::kJoining && s_need_connect.exchange(false)) {
      const esp_err_t err = esp_wifi_connect();
      // CONN means an attempt is already running and will report back.
      if (err != ESP_OK && err != ESP_ERR_WIFI_CONN) s_need_connect = true;
    }
    vTaskDelay(pdMS_TO_TICKS(200));
  }
}

}  // namespace

bool wifi_start(const char* ssid, const char* pass) {
  s_wifi_events = xEventGroupCreate();
  ESP_ERROR_CHECK(esp_netif_init());
  ESP_ERROR_CHECK(esp_event_loop_create_default());
  esp_netif_create_default_wifi_sta();
  esp_netif_create_default_wifi_ap();

  wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
  ESP_ERROR_CHECK(esp_wifi_init(&init));
  esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_handler, nullptr);
  esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_handler, nullptr);
  esp_event_handler_register(IP_EVENT, IP_EVENT_STA_LOST_IP, wifi_handler, nullptr);

  wifi_config_t cfg = {};
  esp_wifi_get_config(WIFI_IF_STA, &cfg);
  const bool from_nvs = cfg.sta.ssid[0];
  s_has_creds = from_nvs || (ssid && ssid[0]);
  if (from_nvs) memcpy(s_ssid, cfg.sta.ssid, sizeof cfg.sta.ssid);   // 32 bytes come without a NUL
  else if (ssid) strlcpy(s_ssid, ssid, sizeof s_ssid);
  s_has_pass = from_nvs ? cfg.sta.password[0] != 0 : pass && pass[0];

  if (s_has_creds) {
    // Logged, not checked: a password the driver rejects would otherwise be a
    // boot loop. kKickSta keeps trying to start the station.
    esp_err_t err = esp_wifi_set_mode(WIFI_MODE_STA);
    if (!from_nvs) {
      memcpy(cfg.sta.ssid, ssid, strnlen(ssid, sizeof(cfg.sta.ssid)));
      strlcpy(reinterpret_cast<char*>(cfg.sta.password), pass ? pass : "",
              sizeof(cfg.sta.password));
    }
    // Left unset, a WPA password means WPA2 or better, and a place that only has
    // WPA looks like no network at all. Here and not where it is saved, so
    // networks saved before this work too. Shorter is not a WPA password.
    if (strnlen(reinterpret_cast<char*>(cfg.sta.password), sizeof(cfg.sta.password)) >= 8)
      cfg.sta.threshold.authmode = WIFI_AUTH_WPA_PSK;
    if (err == ESP_OK) {
      // RAM, or the factory default is saved as if it were the owner's choice
      // and correcting it in menuconfig does nothing until a factory reset. The
      // owner's network stays in flash: the driver caches its key there.
      if (!from_nvs) esp_wifi_set_storage(WIFI_STORAGE_RAM);
      err = esp_wifi_set_config(WIFI_IF_STA, &cfg);
    }
    if (err == ESP_OK) err = esp_wifi_start();
    if (err != ESP_OK) ESP_LOGE(TAG, "no station: %s", esp_err_to_name(err));
  }

  bus().subscribe("touch.hold", [](const Event&) {
    if (s_ap_mode) s_close_asked = true;
  });
  if (xTaskCreatePinnedToCore(net_task, "net", 5120, nullptr, 4, nullptr, 0) != pdPASS) {
    ESP_LOGE(TAG, "no memory for the net task — no wifi and no portal");
    return false;
  }

  // Bounded: past this the creature wakes up and net_task keeps trying.
  const EventBits_t bits = xEventGroupWaitBits(s_wifi_events, kOnline | kPortal, pdFALSE,
                                               pdFALSE, pdMS_TO_TICKS(15000));
  if (!(bits & kOnline)) return false;

  // Its own status line: this wait is ten seconds long and the splash was
  // still saying "connecting wifi", which by then is not true.
  bus().publish("boot.status", "sincronizando hora");
  // In slices, so a portal opened meanwhile gets its QR on screen: it is the cue
  // to let go of BOOT, and holding on until 10 s erases everything.
  for (int i = 0; i < 50 && !(xEventGroupGetBits(s_wifi_events) & kPortal); i++)
    if (esp_netif_sntp_sync_wait(pdMS_TO_TICKS(200)) == ESP_OK) break;
  return wifi_online();
}

bool wifi_online() { return s_has_ip; }

void wifi_portal_open() { s_open_asked = true; }

bool webui_start() {
  httpd_handle_t server = nullptr;
  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
  // Without this, idle sockets take every slot and never yield one.
  cfg.lru_purge_enable = true;
  // lwIP has ten sockets: three are httpd's own, the brain keeps one open and
  // the portal's DNS takes another. One more here and an accept() fails while
  // httpd still sees a free slot, so the LRU purge never runs.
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
