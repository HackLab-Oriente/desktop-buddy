#include "brain.h"
#include "brain_reply.h"
#include "brain_request.h"
#include "brain_talk.h"
#include "bus.h"

#include <atomic>
#include <cstring>
#include <functional>
#include <mutex>
#include <string>

#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

static const char* TAG = "brain";

namespace buddy {
namespace {

BrainConfig s_cfg;
std::atomic<bool> s_started{false};   // the web server is up before the brain is
BrainAccess s_access;  // brain_task only
Talk s_talk;           // brain_task only
std::atomic<uint32_t> s_restarts{0};   // how many times the conversation had to start over

struct Ask {
  char* text;       // heap-owned
  uint32_t owner;   // the number of an owner's question, or 0
};
constexpr int kQueued = 4;
QueueHandle_t s_asks;  // of Ask, so the bus task never blocks on TLS

// One more than can be waiting, for the one in flight, and as many already answered.
constexpr uint32_t kRemembered = 2 * (kQueued + 1);
constexpr size_t kMaxAnswer = 512;   // bytes of each: they stay in memory
std::mutex s_answers_mu;
uint32_t s_last_id = 0;
struct { uint32_t id; OwnerAnswer answer; } s_answers[kRemembered];

void answer_owner(uint32_t id, OwnerAnswer::State state, const std::string& text,
                  bool waits = false) {
  if (!id) return;
  std::lock_guard<std::mutex> lock(s_answers_mu);
  auto& slot = s_answers[id % kRemembered];
  if (slot.id == id) slot.answer = {state, text, waits};
}

// Kept across requests because the TLS handshake is ~1.9 s on the S3 and 3-6 s
// on the classic board -- it is CPU-bound in asymmetric crypto, which is why
// it scaled exactly with the clock in the voice spike's measurements.
//
// The reuse comes from NEVER CALLING esp_http_client_close(): open() only
// reconnects when state < HTTP_STATE_CONNECTED. keep_alive_enable below is TCP
// SO_KEEPALIVE probes, which is a different thing. Adding a close() after the
// read loop would look like cleanup and would silently cost 1.9 s per ask.
esp_http_client_handle_t s_client = nullptr;

// A legitimate reply is a few hundred bytes. Without a ceiling the string grows
// until allocation fails, and with exceptions off that is abort() -- reachable
// from a chunked response that never ends, since the timeout is per read.
constexpr size_t kMaxReplyBytes = 32 * 1024;

esp_http_client_handle_t ensure_client() {
  if (s_client) return s_client;
  esp_http_client_config_t http = {};
  http.url = "https://api.anthropic.com/v1/messages";
  http.method = HTTP_METHOD_POST;
  http.crt_bundle_attach = esp_crt_bundle_attach;
  http.timeout_ms = 30000;
  http.buffer_size = 4096;
  http.keep_alive_enable = true;
  // Session tickets are compiled in and were switched off. Without this, every
  // reconnect after an idle drop pays a full handshake instead of a resumed
  // one -- roughly 1.9 s against 150-350 ms.
  http.save_client_session = true;
  s_client = esp_http_client_init(&http);
  if (s_client) {
    esp_http_client_set_header(s_client, "content-type", "application/json");
    esp_http_client_set_header(s_client, "x-api-key", s_access.api_key.c_str());
    esp_http_client_set_header(s_client, "anthropic-version", "2023-06-01");
  }
  return s_client;
}

void drop_client() {
  if (s_client) esp_http_client_cleanup(s_client);
  s_client = nullptr;
}

// Non-streaming for the PoC; v1 streams so the face reacts as tokens arrive.
// Returns the response body, or empty with `reason` set.
std::string call_claude(const Ask& ask, const std::string& character, const cJSON* messages,
                        const char** reason) {
  std::vector<std::string> faces = s_cfg.faces();
  if (const size_t dropped = fit_faces(faces))
    ESP_LOGW(TAG, "too many face names: Claude cannot pick the last %d", (int)dropped);
  JsonText body;
  {
    // Gone before anything is sent: with what the buddy knows of its owner it is a few
    // KB, and in internal RAM.
    OwnerTurn owner;
    const bool can_act = ask.owner && s_cfg.act;
    if (can_act) owner = {s_cfg.action_names(), s_cfg.action_prompt()};
    body = build_request(s_access.model, character, faces, messages, can_act ? &owner : nullptr);
  }
  const int body_len = body ? strlen(body.get()) : 0;
  if (!body_len) { *reason = brain_error::kTimeout; return ""; }

#if CONFIG_BUDDY_DEBUG
  ESP_LOGI(TAG, "POST /v1/messages model=%s body=%d bytes", s_access.model.c_str(),
           body_len);
#endif

  *reason = brain_error::kTimeout;
  std::string reply;
  // Two attempts: a stale kept-alive connection fails fast on the first
  // open/write, then we reconnect fresh (paying the handshake) and retry.
  bool got_answer = false;
  for (int attempt = 0; attempt < 2 && !got_answer; attempt++) {
    esp_http_client_handle_t client = ensure_client();
    if (!client) break;
    esp_err_t err = esp_http_client_open(client, body_len);
    if (err != ESP_OK) {
      ESP_LOGW(TAG, "open failed (%s), %s", esp_err_to_name(err),
               attempt == 0 ? "reconnecting" : "giving up");
      drop_client();
      continue;
    }
    if (esp_http_client_write(client, body.get(), body_len) < 0 ||
        esp_http_client_fetch_headers(client) < 0) {
      ESP_LOGW(TAG, "write/headers failed on kept-alive connection, %s",
               attempt == 0 ? "reconnecting" : "giving up");
      drop_client();
      continue;
    }
    char buf[512];
    int n;
    bool too_big = false;
    while ((n = esp_http_client_read(client, buf, sizeof buf)) > 0) {
      if (reply.size() + n > kMaxReplyBytes) { too_big = true; break; }
      reply.append(buf, n);
    }
    const int status = esp_http_client_get_status_code(client);
    if (too_big) {
      ESP_LOGE(TAG, "response over %d bytes — dropped", (int)kMaxReplyBytes);
      drop_client();
      *reason = brain_error::kBadReply;
      return "";
    }
    got_answer = true;
    if (status == 401 || status == 403) *reason = brain_error::kAuth;
    else if (status == 429) *reason = brain_error::kRateLimit;
    else if (status != 200) *reason = brain_error::kBadReply;
    if (status != 200) {
      ESP_LOGE(TAG, "HTTP %d: %.256s", status, reply.c_str());
      return "";   // a real API answer — retrying won't help
    }
    if (reply.empty()) {          // 200 with no body: not a transport failure
      *reason = brain_error::kBadReply;
      return "";
    }
#if CONFIG_BUDDY_DEBUG
    ESP_LOGI(TAG, "HTTP 200, %d bytes: %.256s", (int)reply.size(), reply.c_str());
#endif
  }
  if (!reply.empty()) *reason = nullptr;
  return reply;
}

// Every path out of an ask ends the "thinking" signal. finish() is the error
// paths: it publishes brain.idle so a reflex (or the firmware default) drops the
// ring out of the thinking animation -- leaving it set was how a failed ask left
// the ring spinning until the next successful one. The success path publishes
// brain.reply instead, whose expression carries the resting mood, so the ring
// shows the reply's own mood rather than a hard-coded calm. The mood NAMES are
// the pack's now: the brain publishes intent (thinking / idle), not "calm".
void finish(const Ask& ask, const char* reason) {
  bus().publish("brain.idle");
  bus().publish("brain.error", reason);
  answer_owner(ask.owner, OwnerAnswer::State::kFailed, reason);
}

// False if there was nothing to say.
bool give(const Ask& ask, const char* text) {
  if (!ask.owner) {
    bus().publish("brain.reply", text);
    return true;
  }
  // Done before anything is said, so that it never announces what did not happen.
  OwnerReply reply;
  const auto act = [](const cJSON* actions) {
    return s_cfg.act ? s_cfg.act(actions) : std::string();
  };
  if (!take_actions(text, act, &reply)) return false;
  if (s_cfg.answered) s_cfg.answered();
  s_talk.answered(reply.turn);
  bus().publish("brain.reply", reply.event);
  answer_owner(ask.owner, OwnerAnswer::State::kSaid, cut_text(reply.words, kMaxAnswer),
               reply.waits);
  return true;
}

// Null if it is on its way.
const char* enqueue(const std::string& text, uint32_t owner) {
  // A workshop board with no key is the common case, and silence there is the most
  // common way a buddy looks broken.
  if (s_cfg.access().api_key.empty()) return brain_error::kNoKey;
  if (!s_asks || (s_cfg.online && !s_cfg.online())) return brain_error::kOffline;
  const Ask ask{strdup(text.c_str()), owner};
  if (ask.text && xQueueSend(s_asks, &ask, 0) == pdTRUE) return nullptr;
  free(ask.text);
  return brain_error::kBusy;
}

void brain_task(void*) {
  Ask ask;
  uint32_t restarts = 0;
  size_t who = 0;
  for (;;) {
    if (xQueueReceive(s_asks, &ask, portMAX_DELAY) != pdTRUE) continue;
    bus().publish("brain.thinking");
    BrainAccess now = s_cfg.access();
    // The key is a header of the client that is kept between questions.
    // And its account never gets to read what was said before it.
    if (now.api_key != s_access.api_key) {
      drop_client();
      s_talk.forget();
    }
    s_access = std::move(now);
    // Its old answers would teach a new character to go on as the one before.
    // Looked at here, so an answer that arrives after the change is forgotten too.
    const uint32_t restarts_now = s_restarts;   // before the character, or a change in between is missed
    const std::string character = s_cfg.character();
    const size_t who_now = std::hash<std::string>{}(character);
    if (restarts_now != restarts || who_now != who) {
      ESP_LOGI(TAG, "a new conversation");
      s_talk.forget();
    }
    // In internal RAM, a full conversation would leave no room to ask anything.
    if (heap_caps_get_total_size(MALLOC_CAP_SPIRAM) == 0) s_talk.forget();
    restarts = restarts_now;
    who = who_now;
    const char* reason = nullptr;
    // Only the owner's questions are remembered, and only they bring it back. A card's
    // words must not be there when an action is possible, nor the owner's in an answer
    // that a pack asked for and can read.
    Talk alone;
    Talk& talk = ask.owner ? s_talk : alone;
    const cJSON* messages = talk.ask(ask.text);
    free(ask.text);
    // Now and then an answer comes with no words, and a buddy that says nothing looks
    // broken. The owner's is asked once more: without words nothing was done.
    bool reasoned = false;
    for (int left = ask.owner ? 2 : 1; left > 0; left--) {
      const std::string raw = call_claude(ask, character, messages, &reason);
      if (raw.empty()) { finish(ask, reason ? reason : brain_error::kTimeout); break; }

      cJSON* resp = cJSON_Parse(raw.c_str());
      const BrainReply reply = read_reply(resp);
      // Before the reply or the error, so a pack knows it when either arrives.
      if (reply.reasoned && !reasoned) bus().publish("brain.reasoned");
      reasoned |= reply.reasoned;
      // No brain.idle after a reply: it carries an expression, and its own mood
      // ends the thinking spin. main.cpp signals rest only if the reply names no
      // usable expression. Publishing idle here too would override the reply's
      // mood with the resting one.
      const bool said = reply.text && give(ask, reply.text);
      if (!said) {
        cJSON* stop = resp ? cJSON_GetObjectItem(resp, "stop_reason") : nullptr;
        ESP_LOGE(TAG, "nothing to say in the reply (stop_reason %s): %.200s",
                 cJSON_IsString(stop) ? stop->valuestring : "?",
                 reply.text ? reply.text : raw.c_str());
        // A refusal would be one again.
        if (cJSON_IsString(stop) && strcmp(stop->valuestring, "refusal") == 0) left = 1;
        if (left == 1) finish(ask, brain_error::kBadReply);
      }
      if (resp) cJSON_Delete(resp);
      if (said) break;
    }
  }
}

}  // namespace

bool brain_start(const BrainConfig& cfg) {
  s_cfg = cfg;
  if (s_cfg.access().api_key.empty()) ESP_LOGW(TAG, "no API key configured");
  s_asks = xQueueCreate(kQueued, sizeof(Ask));
  if (!s_asks ||
      xTaskCreatePinnedToCore(brain_task, "brain", 10240, nullptr, 4, nullptr, 0) != pdPASS) {
    ESP_LOGE(TAG, "no memory for the brain");
    if (s_asks) vQueueDelete(s_asks);
    s_asks = nullptr;
    bus().subscribe("brain.ask", [](const Event&) {
      bus().publish("brain.error", brain_error::kOffline);
    });
    s_started = true;   // to say so
    return false;
  }
  // A full bus could lose one, and then only the limit in brain_talk.h is left.
  for (const char* over : {"pack.changed", "timer.idle"})
    bus().subscribe(over, [](const Event&) { s_restarts++; });
  s_started = true;
  // An ask that cannot be answered gets a reason instead of vanishing.
  bus().subscribe("brain.ask", [](const Event& ev) {
    if (const char* reason = enqueue(ev.payload, 0)) bus().publish("brain.error", reason);
  });
  return true;
}

void brain_new_talk() { s_restarts++; }

const char* brain_ask_owner(const std::string& text, uint32_t* id) {
  if (!s_started) return brain_error::kOffline;
  bus().publish("brain.owner");
  const char* reason;
  {
    // Held until its place is taken: the answer could come first. One that is turned
    // away takes none, or a few of them would push out answers still to come.
    std::lock_guard<std::mutex> lock(s_answers_mu);
    const uint32_t mine = s_last_id + 1 ? s_last_id + 1 : 1;
    reason = enqueue(text, mine);
    if (!reason) {
      s_last_id = mine;
      if (id) {
        *id = mine;
        s_answers[mine % kRemembered] = {mine, {OwnerAnswer::State::kWaiting, ""}};
      }
    }
  }
  if (reason) bus().publish("brain.error", reason);
  return reason;
}

OwnerAnswer brain_owner_answer(uint32_t id) {
  std::lock_guard<std::mutex> lock(s_answers_mu);
  const auto& slot = s_answers[id % kRemembered];
  return id && slot.id == id ? slot.answer : OwnerAnswer{};
}

bool brain_owner_said(uint32_t id, const std::string& words, bool* waits) {
  const OwnerAnswer answer = brain_owner_answer(id);
  *waits = answer.waits;
  return answer.state == OwnerAnswer::State::kSaid && cut_text(words, kMaxAnswer) == answer.text;
}

}  // namespace buddy
