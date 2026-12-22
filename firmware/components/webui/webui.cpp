#include "webui.h"
#include "bus.h"
#include "payload_parser.h"
#include "urldecode.h"
#include "dns_parser.h"

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctype.h>
#include <sys/stat.h>
#include <unistd.h>
#include <ctime>
#include <mutex>

#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "nvs_flash.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "mdns.h"
#include "lwip/sockets.h"

static const char* TAG = "webui";

namespace buddy {
namespace {

EventGroupHandle_t s_wifi_events;
constexpr int kConnected = BIT0;
std::atomic<bool> s_ap_mode{false};   // read by httpd, wifi events and the portal task
std::atomic<bool> s_close_asked{false};
bool s_has_creds = false;             // written once, before the portal task exists

// Held by whichever of the two ways out of the portal is running. POST /setup
// takes it and never lets go, because it ends in a restart: closing the AP
// under it would make its esp_wifi_set_config fail and lose the credentials
// the owner was just told were saved.
std::mutex s_portal_mu;

void wifi_handler(void*, esp_event_base_t base, int32_t id, void* data) {
  if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
    esp_wifi_connect();
  } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
    if (!s_ap_mode) {
      esp_wifi_connect();
    }
    xEventGroupClearBits(s_wifi_events, kConnected);
  } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    auto* ev = static_cast<ip_event_got_ip_t*>(data);
    ESP_LOGI(TAG, "got ip: " IPSTR, IP2STR(&ev->ip_info.ip));
    xEventGroupSetBits(s_wifi_events, kConnected);
  }
}

constexpr char kPage[] =
    "<!doctype html><title>Buddy Zero</title>"
    "<body style='font-family:monospace;max-width:640px;margin:2em auto'>"
    "<h2>Buddy Zero — reflex editor</h2>"
    "<textarea id=s rows=24 style='width:100%'></textarea><br>"
    "<button onclick=\"fetch('/reflex',{method:'POST',"
    "headers:{'content-type':'application/json'},body:s.value})"
    ".then(r=>r.text()).then(t=>alert(t))\">Upload &amp; hot-reload</button>"
    "<script>fetch('/reflex').then(r=>r.text()).then(t=>s.value=t)</script>";

constexpr char kSetupPage[] =
    "<!doctype html><meta charset='utf-8'><title>Configuraci&oacute;n de Buddy</title>"
    "<meta name='viewport' content='width=device-width, initial-scale=1.0'>"
    "<body style='font-family:sans-serif;max-width:400px;margin:2em auto;padding:1em;background:#f5f5f5'>"
    "<div style='background:#fff;padding:2em;border-radius:12px;box-shadow:0 4px 12px rgba(0,0,0,0.1)'>"
    "<h2 style='margin-top:0;color:#333'>Configuraci&oacute;n Wi-Fi</h2>"
    "<p style='color:#666;font-size:0.9em'>Ingresa los datos de tu red para conectar a Buddy.</p>"
    "<form method='POST' action='/setup'>"
    "<div style='margin-bottom:1em'>"
    "<label style='display:block;margin-bottom:0.5em;font-weight:bold'>Nombre de red (SSID)</label>"
    "<input name='ssid' type='text' required style='width:100%;box-sizing:border-box;padding:0.5em;border:1px solid #ccc;border-radius:4px'>"
    "</div>"
    "<div style='margin-bottom:1.5em'>"
    "<label style='display:block;margin-bottom:0.5em;font-weight:bold'>Contrase&ntilde;a</label>"
    "<input name='pass' type='password' style='width:100%;box-sizing:border-box;padding:0.5em;border:1px solid #ccc;border-radius:4px'>"
    "</div>"
    "</div>"
    "<button type='submit' style='width:100%;padding:0.75em;background:#0066cc;color:#fff;border:none;border-radius:4px;font-size:1em;cursor:pointer;font-weight:bold'>Conectar</button>"
    "</form>"
    "</div>"
    "</body>";

esp_err_t get_root(httpd_req_t* req) {
  if (s_ap_mode) {
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/setup");
    return httpd_resp_send(req, nullptr, 0);
  }
  return httpd_resp_send(req, kPage, HTTPD_RESP_USE_STRLEN);
}

esp_err_t get_setup(httpd_req_t* req) {
  if (!s_ap_mode) {
    return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Provisioning only allowed in AP mode");
  }
  return httpd_resp_send(req, kSetupPage, HTTPD_RESP_USE_STRLEN);
}

esp_err_t post_setup(httpd_req_t* req) {
  if (!s_ap_mode) {
    return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Provisioning only allowed in AP mode");
  }

  if (req->content_len > 255) {
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Payload too large");
  }

  char buf[256] = {0};
  size_t remaining = req->content_len;
  size_t received = 0;
  int timeouts = 0;
  while (remaining > 0) {
    int ret = httpd_req_recv(req, buf + received, remaining);
    if (ret == HTTPD_SOCK_ERR_TIMEOUT) {
      // A pause is not an ending, but a client that announced N bytes and
      // then stops sending would park the only httpd task here for good.
      if (++timeouts >= 3)
        return httpd_resp_send_err(req, HTTPD_408_REQ_TIMEOUT, "Request Timeout");
      continue;
    }
    if (ret <= 0) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad Request");
    received += ret;
    remaining -= ret;
  }

  buddy::setup_payload_t payload;
  buddy::parse_setup_payload(buf, &payload);

  if (strlen(payload.ssid) == 0) {
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing SSID");
  }
  
  ESP_LOGI(TAG, "Captive portal received SSID: '%s' (len: %d)", payload.ssid, strlen(payload.ssid));
  ESP_LOGI(TAG, "Captive portal received Pass len: %d", strlen(payload.pass));

  wifi_config_t cfg = {};
  size_t ssid_len = strlen(payload.ssid);
  if (ssid_len > 32) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "SSID too long");
  memcpy(cfg.sta.ssid, payload.ssid, ssid_len);
  strlcpy(reinterpret_cast<char*>(cfg.sta.password), payload.pass, sizeof(cfg.sta.password));
  
  s_portal_mu.lock();   // not released: the only way on from here is esp_restart()
  if (!s_ap_mode) {
    s_portal_mu.unlock();
    return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Provisioning only allowed in AP mode");
  }

  const char* resp = "<!doctype html><meta charset='utf-8'><title>Guardado</title><body style='font-family:sans-serif;text-align:center;margin-top:2em'><h2>Credenciales guardadas.</h2><p>Buddy se reiniciar&aacute; y se conectar&aacute; a la red.</p></body>";
  httpd_resp_send(req, resp, HTTPD_RESP_USE_STRLEN);
  
  vTaskDelay(pdMS_TO_TICKS(1000));
  
  ESP_ERROR_CHECK(esp_wifi_stop());
  ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
  ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_FLASH));
  ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &cfg));
  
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

// True when the request came in over the provisioning AP, and when that cannot
// be told. s_ap_mode alone is not enough now that the portal closes without a
// reboot: a POST /reflex sent over the AP and still queued behind a slow
// request would be served after the flag cleared, and a reflex persists.
bool from_portal(httpd_req_t* req) {
  if (s_ap_mode) return true;
  struct sockaddr_storage local = {};
  socklen_t len = sizeof(local);
  if (getsockname(httpd_req_to_sockfd(req), reinterpret_cast<struct sockaddr*>(&local), &len) != 0)
    return true;
  uint32_t v4 = 0;   // network order
  if (local.ss_family == AF_INET) {
    v4 = reinterpret_cast<const struct sockaddr_in*>(&local)->sin_addr.s_addr;
  } else {
    // httpd listens on a dual-stack socket, so IPv4 arrives as ::ffff:a.b.c.d
    const auto* a = reinterpret_cast<const uint8_t*>(
        &reinterpret_cast<const struct sockaddr_in6*>(&local)->sin6_addr);
    memcpy(&v4, a + 12, sizeof v4);
  }
  return v4 == htonl(0xC0A80401);   // 192.168.4.1, the AP's own address
}

esp_err_t get_reflex(httpd_req_t* req) {
  // The reflex editor is for the owner on the home LAN; the provisioning AP
  // is for whoever scanned the QR, and those are not the same person.
  if (from_portal(req)) return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Not in provisioning mode");

  // ESP-IDF's default response type is text/html, so a reflex containing a
  // <script> tag executes in the browser of whoever opens this URL.
  httpd_resp_set_type(req, "text/plain");
  FILE* f = fopen("/flash/reflexes/main.be", "r");
  if (!f) return httpd_resp_send(req, "# no script yet\n", HTTPD_RESP_USE_STRLEN);
  char buf[512];
  size_t n;
  while ((n = fread(buf, 1, sizeof buf, f)) > 0) httpd_resp_send_chunk(req, buf, n);
  fclose(f);
  return httpd_resp_send_chunk(req, nullptr, 0);
}

// A reflex is a few kilobytes; anything near this is a mistake or an attempt
// to fill the pack partition, which is 2.06 MB on the classic board.
constexpr size_t kMaxReflexBytes = 64 * 1024;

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
  if (from_portal(req)) return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Not in provisioning mode");

  if (!content_type_ok(req))
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "send content-type: application/json");
  // content_len is size_t and 0 for chunked transfers. Refusing both up front
  // is what keeps the truncation below from ever being reachable.
  if (req->content_len == 0 || req->content_len > kMaxReflexBytes)
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "body must be 1..65536 bytes");

  mkdir("/flash/reflexes", 0755);
  // Written beside the real file and renamed only on success. Opening the
  // real one with "w" truncated it before a single byte arrived, so any
  // interrupted upload -- or a Content-Length the size_t conversion turned
  // negative -- left the buddy with no reflexes at all, reloaded it, and
  // answered "ok".
  FILE* f = fopen("/flash/reflexes/main.be.tmp", "w");
  if (!f) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "fs");

  char buf[512];
  size_t remaining = req->content_len;
  bool ok = true;
  while (remaining > 0) {
    const size_t want = remaining < sizeof buf ? remaining : sizeof buf;
    const int n = httpd_req_recv(req, buf, want);
    if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;   // a pause is not an ending
    if (n <= 0) { ok = false; break; }
    if (fwrite(buf, 1, static_cast<size_t>(n), f) != static_cast<size_t>(n)) {
      ok = false;
      break;
    }
    remaining -= static_cast<size_t>(n);
  }
  if (fclose(f) != 0) ok = false;

  if (!ok || remaining != 0) {
    unlink("/flash/reflexes/main.be.tmp");
    return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "upload incomplete");
  }
  if (rename("/flash/reflexes/main.be.tmp", "/flash/reflexes/main.be") != 0) {
    unlink("/flash/reflexes/main.be.tmp");
    return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "rename failed");
  }
  bus().publish("system.reload");
  return httpd_resp_send(req, "saved — check the log for compile errors", HTTPD_RESP_USE_STRLEN);
}

struct Route {
  const char* uri;
  httpd_method_t method;
  esp_err_t (*fn)(httpd_req_t*);
};

constexpr Route kRoutes[] = {
    {"/", HTTP_GET, get_root},
    {"/setup", HTTP_GET, get_setup},
    {"/setup", HTTP_POST, post_setup},
    {"/reflex", HTTP_GET, get_reflex},
    {"/reflex", HTTP_POST, post_reflex},
    {"/hotspot-detect.html", HTTP_GET, get_captive_portal},
    {"/generate_204", HTTP_GET, get_captive_portal},
    {"/generate_204", HTTP_HEAD, get_captive_portal},
    {"/*", HTTP_GET, get_captive_portal}, 
};

// Takes the AP down and goes back to being a creature. With saved credentials
// the station keeps retrying (wifi_handler reconnects on every drop); without
// them the radio stays off until the next boot. Returns false if the portal is
// still open, in which case the QR must stay up too.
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
  vTaskDelete(nullptr);
}

}  // namespace

bool wifi_start(const char* ssid, const char* pass) {
  s_wifi_events = xEventGroupCreate();
  ESP_ERROR_CHECK(esp_netif_init());
  ESP_ERROR_CHECK(esp_event_loop_create_default());
  esp_netif_t* sta_netif = esp_netif_create_default_wifi_sta();
  esp_netif_t* ap_netif = esp_netif_create_default_wifi_ap();
  (void)sta_netif; // Suppress unused variable warning
  (void)ap_netif;
  
  wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
  ESP_ERROR_CHECK(esp_wifi_init(&init));
  esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_handler, nullptr);
  esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_handler, nullptr);

  wifi_config_t nvs_cfg = {};
  esp_wifi_get_config(WIFI_IF_STA, &nvs_cfg);
  
  s_has_creds = nvs_cfg.sta.ssid[0] || (ssid && ssid[0]);

  if (s_has_creds) {
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    if (!nvs_cfg.sta.ssid[0] && ssid && ssid[0]) {
      wifi_config_t cfg = {};
      size_t len = strlen(ssid);
      if (len > 32) len = 32;
      memcpy(cfg.sta.ssid, ssid, len);
      strlcpy(reinterpret_cast<char*>(cfg.sta.password), pass, sizeof(cfg.sta.password));
      ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &cfg));
    }
    ESP_ERROR_CHECK(esp_wifi_start());
    
    const bool connected = xEventGroupWaitBits(s_wifi_events, kConnected, pdFALSE, pdTRUE,
                                               pdMS_TO_TICKS(15000)) & kConnected;
    if (connected) {
      // TLS certificate validation needs real time — the chip boots in 1970.
      esp_sntp_config_t sntp_cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
      esp_netif_sntp_init(&sntp_cfg);
      // Its own status line: this wait is ten seconds long and the splash was
      // still saying "connecting wifi", which by then is not true.
      bus().publish("boot.status", "sincronizando hora");
      if (esp_netif_sntp_sync_wait(pdMS_TO_TICKS(10000)) == ESP_OK) {
        time_t now = time(nullptr);
        ESP_LOGI(TAG, "time synced: %s", ctime(&now));
        bus().publish("time.synced");
      }
      return true;
    } else {
      ESP_LOGW(TAG, "Failed to connect to STA. Falling back to AP mode.");
    }
  }

  s_ap_mode = true;
  // If it was started, stop it before changing mode
  if (s_has_creds) {
    ESP_ERROR_CHECK(esp_wifi_stop());
  }
  ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    uint8_t mac[6];
    esp_wifi_get_mac(WIFI_IF_STA, mac);
    char ssid_ap[32];
    snprintf(ssid_ap, sizeof(ssid_ap), "buddy-%02x%02x", mac[4], mac[5]);
    
    char pass_ap[16];
    snprintf(pass_ap, sizeof(pass_ap), "buddy-%04x%04x", 
             static_cast<unsigned int>(esp_random() % 0x10000), 
             static_cast<unsigned int>(esp_random() % 0x10000));
    
    wifi_config_t ap_cfg = {};
    strlcpy(reinterpret_cast<char*>(ap_cfg.ap.ssid), ssid_ap, sizeof(ap_cfg.ap.ssid));
    ap_cfg.ap.ssid_len = strlen(ssid_ap);
    ap_cfg.ap.channel = 1;
    strlcpy(reinterpret_cast<char*>(ap_cfg.ap.password), pass_ap, sizeof(ap_cfg.ap.password));
    ap_cfg.ap.authmode = WIFI_AUTH_WPA2_PSK;
    ap_cfg.ap.max_connection = 4;
    ap_cfg.ap.pmf_cfg.required = false;
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_cfg));
  
  ESP_ERROR_CHECK(esp_wifi_start());
  
  mdns_init();
  mdns_hostname_set("config");
  mdns_instance_name_set("Buddy Zero");
  
  // Before anything that can close the portal: config.closed overtaking
  // config.setup would leave the QR of a dead AP on screen for good.
  bus().publish("config.setup", ssid_ap);

  bus().subscribe("touch.hold", [](const Event&) {
    if (s_ap_mode) s_close_asked = true;
  });
  if (xTaskCreate(portal_task, "portal", 4096, nullptr, 5, nullptr) != pdPASS)
    ESP_LOGE(TAG, "no memory for the portal task — no captive DNS, no closing");
  
  return false;
}

bool webui_start() {
  httpd_handle_t server = nullptr;
  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
  // Without this, seven idle sockets take every slot and never yield one.
  // lwIP has ten in total, and SNTP holds one for the life of the device, so
  // the brain loses its TLS socket too.
  cfg.lru_purge_enable = true;
  // In AP mode the captive DNS task holds one of lwIP's ten sockets, so the
  // server must leave it room or the LRU purge never gets to run.
  cfg.max_open_sockets = s_ap_mode ? 6 : 7;
  cfg.max_uri_handlers = sizeof kRoutes / sizeof *kRoutes;
  cfg.uri_match_fn = httpd_uri_match_wildcard;

  const esp_err_t err = httpd_start(&server, &cfg);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "no web ui: %s", esp_err_to_name(err));
    return false;
  }
  for (const Route& r : kRoutes) {
    const httpd_uri_t u = {r.uri, r.method, r.fn, nullptr};
    const esp_err_t e = httpd_register_uri_handler(server, &u);
    if (e != ESP_OK) ESP_LOGE(TAG, "route %s: %s", r.uri, esp_err_to_name(e));
  }
  ESP_LOGI(TAG, "web ui up — open http://<device-ip>/");
  return true;
}

}  // namespace buddy
