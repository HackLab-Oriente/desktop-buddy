#include "net.h"
#include "bus.h"
#include "config.h"
#include "dns_parser.h"
#include "net_policy.h"
#include "net_trial.h"

#include <atomic>
#include <cerrno>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <sys/time.h>
#include <unistd.h>

#include "bootloader_random.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "mdns.h"
#include "nvs.h"

static const char* TAG = "net";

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
std::atomic<bool> s_ready{false};
bool s_has_creds = false;             // written once, before the net task exists
char s_ssid[33] = {};                 // likewise: the network this boot tries to join
bool s_has_pass = false;              // likewise
bool s_factory_net = false;           // likewise: it came from menuconfig, and is never written to flash
std::atomic<JoinFailure> s_join_failure{JoinFailure::kUnknown};

// Held by whoever is changing what the radio does: opening the portal, closing
// it, trying a network or, through wifi_hold(), saving one.
std::mutex s_portal_mu;

// The network from before the first trial of this portal, to go back to when it
// closes. Under s_portal_mu.
std::optional<wifi_config_t> s_before_trial;
std::atomic<bool> s_dropped{false};   // an attempt of the trial ended, for this reason:
std::atomic<JoinFailure> s_drop_reason{JoinFailure::kUnknown};
std::atomic<bool> s_trial_told{false};

// What httpd asks for and reads; net_task does the work. Never taken together
// with s_portal_mu.
std::mutex s_trial_mu;
WifiTrial s_trial;
std::optional<NetworkChange> s_trial_asked;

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
    const auto* ev = static_cast<wifi_event_sta_disconnected_t*>(data);
    const bool had_ip = s_has_ip.exchange(false);   // not in the log call, which can be compiled out
    // Every attempt and not only the last: a network that takes several is told
    // apart by these numbers, the WIFI_REASON_* of esp_wifi_types_generic.h.
    ESP_LOGW(TAG, "%s, disconnect reason=%u rssi=%d", had_ip ? "wifi lost" : "no address yet",
             ev->reason, ev->rssi);
    // One attempt can miss a network that is there. One that got as far as the
    // password says more, so nothing later replaces it.
    const JoinFailure why = join_failure(ev->reason);
    if (s_ap_mode) {   // about the network on trial, not the one of this boot
      s_drop_reason = why;
      s_dropped = true;
    } else if (why != JoinFailure::kUnknown && s_join_failure != JoinFailure::kPassword) {
      s_join_failure = why;
    }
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

// "This network came from the settings and has not connected yet." It is what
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

// Takes the AP down and goes back to being a creature. With saved credentials
// the station keeps retrying (net_task reconnects on every drop); without them
// the radio stays off until BOOT is held or the next boot. Returns false if the
// portal is still open, in which case the QR must stay up too.
bool close_portal() {
  std::lock_guard<std::mutex> lock(s_portal_mu);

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
  if (err == ESP_OK && s_before_trial) {
    // Only in RAM: flash still has it, or it is the factory one and must not.
    err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    if (err == ESP_OK) err = esp_wifi_set_config(WIFI_IF_STA, &*s_before_trial);
    s_before_trial.reset();
  }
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
    // The chip boots in 1970. TLS does not mind: mbedTLS is built without
    // MBEDTLS_HAVE_TIME_DATE, so it ignores the dates of a certificate. Not
    // pool.ntp.org: one of the four servers it gave a real home never answered,
    // and lwIP asks again only 30 s and 75 s later.
    esp_sntp_config_t sntp_cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("time.cloudflare.com");
    sntp_cfg.wait_for_sync = false;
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

// Left unset, a WPA password means WPA2 or better, and a place that only has WPA
// looks like no network at all. Shorter is not a WPA password.
void accept_wpa(wifi_config_t* cfg) {
  if (strnlen(reinterpret_cast<char*>(cfg->sta.password), sizeof(cfg->sta.password)) >= 8)
    cfg->sta.threshold.authmode = WIFI_AUTH_WPA_PSK;
}

// The strongest of a house with several access points, and not the first one that
// answers. It listens on every channel, so an attempt takes a little longer. The
// portal does the same, or it would try one and the next boot join another.
void prefer_strongest(wifi_config_t* cfg) {
  cfg->sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
  cfg->sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
}

// The copies count on network_error().
wifi_config_t station_config(const NetworkChange& change) {
  wifi_config_t cfg = {};
  memcpy(cfg.sta.ssid, change.ssid.data(), change.ssid.size());
  memcpy(cfg.sta.password, change.psk.data(), change.psk.size());
  return cfg;
}

// Call it with s_portal_mu held and a mode that includes the station. Never
// ESP_ERROR_CHECK: what it saves was typed by somebody, and NVS can be full.
// `undo` is the network to leave in flash if it fails, or null.
esp_err_t save_network(wifi_config_t* cfg, bool proven, wifi_config_t* undo) {
  esp_err_t err = esp_wifi_set_storage(WIFI_STORAGE_FLASH);
  if (err == ESP_OK) err = esp_wifi_set_config(WIFI_IF_STA, cfg);
  // After the credentials: the other way round, a rejected password would leave
  // the mark on the old network, which did work. Without the mark a typo never
  // brings the QR back, so that counts as not saved too. A mark too many is
  // harmless: the next connection takes it away.
  if (err == ESP_OK && !proven) err = save_unproven(true);
  if (err == ESP_OK && proven && load_unproven()) save_unproven(false);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "network not saved: %s", esp_err_to_name(err));
    if (undo) esp_wifi_set_config(WIFI_IF_STA, undo);
  }
  return err;
}

// The AP stays up; the station joins it on the one radio there is.
bool begin_trial(const NetworkChange& change) {
  std::lock_guard<std::mutex> lock(s_portal_mu);
  if (!s_ap_mode) return false;
  // In RAM until it works, so flash keeps the network from before.
  esp_err_t err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
  if (err == ESP_OK) err = esp_wifi_set_mode(WIFI_MODE_APSTA);
  if (err == ESP_OK && !s_before_trial) {
    wifi_config_t before = {};
    err = esp_wifi_get_config(WIFI_IF_STA, &before);
    if (err == ESP_OK) s_before_trial = before;
  }
  wifi_config_t cfg = station_config(change);
  accept_wpa(&cfg);
  prefer_strongest(&cfg);
  if (err == ESP_OK) {
    esp_wifi_disconnect();   // from the one tried before
    err = esp_wifi_set_config(WIFI_IF_STA, &cfg);
    // The driver refuses it for as long as that attempt takes to stop.
    for (int i = 0; i < 10 && err == ESP_ERR_WIFI_STATE; i++) {
      vTaskDelay(pdMS_TO_TICKS(50));
      err = esp_wifi_set_config(WIFI_IF_STA, &cfg);
    }
  }
  if (err != ESP_OK) ESP_LOGE(TAG, "network not tried: %s", esp_err_to_name(err));
  s_dropped = false;
  return err == ESP_OK;
}

// It gave an address. The station lets go at once: the answer travels over the
// AP, and a home network that also uses 192.168.4.x would swallow it.
bool keep_trial() {
  std::lock_guard<std::mutex> lock(s_portal_mu);
  if (!s_ap_mode) return false;
  wifi_config_t cfg = {};
  esp_err_t err = esp_wifi_get_config(WIFI_IF_STA, &cfg);
  esp_wifi_disconnect();
  // The driver compares with its copy in RAM, not with flash: given the network
  // it already has, it answers ESP_OK and writes nothing. So it forgets it first.
  wifi_config_t none = {};
  if (err == ESP_OK) err = esp_wifi_set_config(WIFI_IF_STA, &none);
  if (err == ESP_OK)
    err = save_network(&cfg, true, s_factory_net || !s_before_trial ? nullptr : &*s_before_trial);
  if (err == ESP_OK) s_before_trial.reset();   // closing the portal must not undo this
  return err == ESP_OK;
}

// The part of net_task that tries the network typed into the portal.
void tick_trial(int64_t now_ms) {
  constexpr int64_t kToldMs = 7 * 1000;     // the page asks again within 5.5 s at worst
  constexpr int64_t kUntoldMs = 20 * 1000;  // for a phone that has to come back to the AP
  static JoinTrial trial;
  static int64_t restart_at = 0;
  if (restart_at) {
    if (s_trial_told.exchange(false) && now_ms + kToldMs < restart_at) restart_at = now_ms + kToldMs;
    if (now_ms >= restart_at) esp_restart();
    return;
  }

  std::optional<NetworkChange> asked;
  {
    std::lock_guard<std::mutex> lock(s_trial_mu);
    asked.swap(s_trial_asked);
    if (!s_ap_mode) s_trial = {};
  }
  if (!s_ap_mode) {
    trial.stop();
    return;
  }
  const auto finish = [](WifiTrial::State state, JoinFailure why) {
    std::lock_guard<std::mutex> lock(s_trial_mu);
    if (state == WifiTrial::State::kJoined) s_trial_asked.reset();
    if (s_trial_asked) return;   // about a network that somebody has just replaced
    s_trial.state = state;
    s_trial.why = why;
  };
  if (asked) {
    if (!begin_trial(*asked)) return finish(WifiTrial::State::kError, JoinFailure::kUnknown);
    trial.start(now_ms);
    s_open_asked = true;   // restarts the portal's clocks: it must outlive the trial
  }

  const bool dropped = s_dropped.exchange(false);
  switch (trial.tick({now_ms, s_has_ip, dropped, s_drop_reason})) {
    case JoinTrial::Action::kConnect: {
      const esp_err_t err = esp_wifi_connect();
      // CONN means an attempt is already running and will report back.
      if (err != ESP_OK && err != ESP_ERR_WIFI_CONN) {
        s_drop_reason = JoinFailure::kUnknown;
        s_dropped = true;
      }
      break;
    }
    case JoinTrial::Action::kJoined:
      if (!keep_trial()) return finish(WifiTrial::State::kError, JoinFailure::kUnknown);
      ESP_LOGI(TAG, "the new network works, restarting on it");
      s_trial_told = false;
      restart_at = now_ms + kUntoldMs;
      finish(WifiTrial::State::kJoined, JoinFailure::kUnknown);
      break;
    case JoinTrial::Action::kFailed:
      esp_wifi_disconnect();   // an attempt may still be running
      ESP_LOGW(TAG, "the new network does not work, still in the portal");
      finish(WifiTrial::State::kFailed, trial.why());
      break;
    case JoinTrial::Action::kNone:
      break;
  }
}

// The one place that decides between station and portal, for the life of the
// buddy. The rules are in net_policy.h; this only carries them out.
void net_task(void*) {
  auto now_ms = [] { return esp_timer_get_time() / 1000; };
  NetPolicy policy(s_has_creds, load_unproven(), now_ms());
  JoinBackoff backoff;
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

    tick_trial(now_ms());

    if (s_has_ip && !s_portal_alive && in.now_ms >= announce_at && s_announce.exchange(false) && !announce()) {
      s_announce = true;
      announce_at = in.now_ms + 2000;
    }

    if (policy.state() != NetPolicy::State::kJoining) {
      backoff.reset();   // a network lost later is looked for at once
    } else if (backoff.ready(in.now_ms) && s_need_connect.exchange(false)) {
      backoff.tried(in.now_ms);
      const esp_err_t err = esp_wifi_connect();
      // CONN means an attempt is already running and will report back.
      if (err != ESP_OK && err != ESP_ERR_WIFI_CONN) s_need_connect = true;
    }
    vTaskDelay(pdMS_TO_TICKS(200));
  }
}

// What esp_netif_create_default_wifi_sta() and _ap() do, which abort when they
// run out of memory.
esp_err_t create_netifs() {
  const esp_netif_config_t sta_cfg = ESP_NETIF_DEFAULT_WIFI_STA();
  const esp_netif_config_t ap_cfg = ESP_NETIF_DEFAULT_WIFI_AP();
  esp_netif_t* sta = esp_netif_new(&sta_cfg);
  esp_netif_t* ap = esp_netif_new(&ap_cfg);
  if (!sta || !ap) return ESP_ERR_NO_MEM;
  esp_err_t err = esp_netif_attach_wifi_station(sta);
  if (err == ESP_OK) err = esp_wifi_set_default_wifi_sta_handlers();
  if (err == ESP_OK) err = esp_netif_attach_wifi_ap(ap);
  if (err == ESP_OK) err = esp_wifi_set_default_wifi_ap_handlers();
  return err;
}

// False, not an abort: a buddy that cannot start its radio is an offline
// creature, and a restart would find the same memory and fail again.
bool radio_init() {
  esp_err_t err = esp_netif_init();
  if (err == ESP_OK) err = esp_event_loop_create_default();
  if (err == ESP_OK) err = create_netifs();
  if (err == ESP_OK) {
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    err = esp_wifi_init(&init);
  }
  // It has a cable. Asleep between beacons, the radio adds up to 100 ms to every round
  // trip, and a turn of talking has a dozen.
  if (err == ESP_OK) esp_wifi_set_ps(WIFI_PS_NONE);
  if (err != ESP_OK) ESP_LOGE(TAG, "no wifi this boot: %s", esp_err_to_name(err));
  return err == ESP_OK;
}

}  // namespace

bool wifi_start(const char* ssid, const char* pass) {
  s_wifi_events = xEventGroupCreate();
  if (!s_wifi_events) return false;
  if (!radio_init()) return false;
  s_ready = true;
  esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_handler, nullptr);
  esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_handler, nullptr);
  esp_event_handler_register(IP_EVENT, IP_EVENT_STA_LOST_IP, wifi_handler, nullptr);

  wifi_config_t cfg = {};
  esp_wifi_get_config(WIFI_IF_STA, &cfg);
  const bool from_nvs = cfg.sta.ssid[0];
  s_has_creds = from_nvs || (ssid && ssid[0]);
  s_factory_net = !from_nvs && s_has_creds;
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
    accept_wpa(&cfg);   // here and not where it is saved, so older networks work too
    prefer_strongest(&cfg);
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
  // Not for the clock too: nothing at boot needs it, and it can take over a
  // minute. time.synced tells who does.
  return (bits & kOnline) && wifi_online();
}

bool wifi_ready() { return s_ready; }

bool wifi_online() { return s_has_ip; }

int wifi_rssi() {
  wifi_ap_record_t ap = {};
  return s_has_ip && esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? ap.rssi : 0;
}

bool wifi_portal_up() { return s_ap_mode; }

std::string wifi_portal_password() {
  wifi_config_t cfg = {};
  if (esp_wifi_get_config(WIFI_IF_AP, &cfg) != ESP_OK) return {};
  const char* pass = reinterpret_cast<const char*>(cfg.ap.password);
  return {pass, strnlen(pass, sizeof cfg.ap.password)};
}

SavedNetwork wifi_saved() {
  wifi_config_t cfg = {};
  esp_wifi_get_config(WIFI_IF_STA, &cfg);
  const char* ssid = reinterpret_cast<const char*>(cfg.sta.ssid);   // 32 bytes come without a NUL
  return {{ssid, strnlen(ssid, sizeof cfg.sta.ssid)}, cfg.sta.password[0] != 0};
}

std::optional<FailedJoin> wifi_failed_join() {
  if (!s_has_creds || !load_unproven()) return std::nullopt;
  return FailedJoin{s_join_failure, s_ssid, s_has_pass};
}

std::unique_lock<std::mutex> wifi_hold() { return std::unique_lock(s_portal_mu); }

void wifi_try(const NetworkChange& change) {
  if (network_error(change) || !s_ap_mode) return;
  std::lock_guard<std::mutex> lock(s_trial_mu);
  if (s_trial.state == WifiTrial::State::kJoined) return;
  s_trial = {WifiTrial::State::kTrying, change.ssid, !change.psk.empty(), JoinFailure::kUnknown};
  s_trial_asked = change;
}

WifiTrial wifi_trial() {
  std::lock_guard<std::mutex> lock(s_trial_mu);
  return s_trial;
}

void wifi_trial_told() { s_trial_told = true; }

bool wifi_save(const NetworkChange& change) {
  if (network_error(change) || s_ap_mode) return false;
  wifi_config_t cfg = station_config(change);
  wifi_config_t before = {};
  const bool can_undo = esp_wifi_get_config(WIFI_IF_STA, &before) == ESP_OK;
  esp_wifi_stop();
  return save_network(&cfg, false, can_undo && !s_factory_net ? &before : nullptr) == ESP_OK;
}

void wifi_announce() { s_announce = true; }

void wifi_portal_open() { s_open_asked = true; }

}  // namespace buddy
