#include "speech_net.h"

#include <algorithm>
#include <cstring>
#include <memory>

#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_transport.h"
#include "esp_transport_ssl.h"
#include "esp_transport_ws.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"
#include "speech_wire.h"

namespace buddy {
namespace {

constexpr char TAG[] = "speech";
constexpr int kTimeoutMs = 15000;

// What is kept of a transcript: 30 s of talking is 1 KB, and ElevenLabs sends
// 20 KB more with the timing of each word. Those are read and thrown away, so
// that the connection can be used again, but not for ever.
constexpr size_t kReplyBytes = 4 * 1024;
constexpr size_t kMaxReplyBytes = 128 * 1024;

// One HTTP connection per provider, kept between turns: the TLS handshake costs
// more than the rest of the request. Hearing and speaking share it. As in the
// brain, the reuse comes from never calling esp_http_client_close().
struct Connection {
  esp_http_client_handle_t client = nullptr;
  std::string api_key;   // it is in the headers of the client
};
Connection s_connections[2];

Connection& connection(SpeechProvider provider) {
  return s_connections[provider == SpeechProvider::kOpenAi];
}

void drop(Connection& c) {
  if (c.client) esp_http_client_cleanup(c.client);
  c.client = nullptr;
}

esp_http_client_handle_t client_for(const SpeechAccess& access, const std::string& url,
                                    const std::string& content_type) {
  Connection& c = connection(access.provider);
  if (c.client && c.api_key != access.api_key) drop(c);
  if (!c.client) {
    esp_http_client_config_t http = {};
    http.url = url.c_str();
    http.crt_bundle_attach = esp_crt_bundle_attach;
    http.timeout_ms = kTimeoutMs;
    http.buffer_size = 2048;
    http.keep_alive_enable = true;
    http.save_client_session = true;
    c.client = esp_http_client_init(&http);
    if (!c.client) return nullptr;
    c.api_key = access.api_key;
    if (access.provider == SpeechProvider::kElevenLabs)
      esp_http_client_set_header(c.client, "xi-api-key", c.api_key.c_str());
    else
      esp_http_client_set_header(c.client, "authorization", ("Bearer " + c.api_key).c_str());
  }
  if (esp_http_client_set_url(c.client, url.c_str()) != ESP_OK ||
      esp_http_client_set_method(c.client, HTTP_METHOD_POST) != ESP_OK ||
      esp_http_client_set_header(c.client, "content-type", content_type.c_str()) != ESP_OK) {
    drop(c);
    return nullptr;
  }
  return c.client;
}

bool write_all(esp_http_client_handle_t client, const char* data, size_t len) {
  return esp_http_client_write(client, data, len) == static_cast<int>(len);
}

// Null for 200. The body says why, and it is the provider talking about the
// request, never about the key itself.
const char* check_status(esp_http_client_handle_t client) {
  const int status = esp_http_client_get_status_code(client);
  if (status == 200) return nullptr;
  char why[257] = {};
  esp_http_client_read(client, why, sizeof why - 1);
  ESP_LOGE(TAG, "HTTP %d: %s", status, why);
  if (status == 401 || status == 403) return voice_error::kAuth;
  // ElevenLabs says 402 when the plan does not include what was asked.
  if (status == 402 || status == 429) return voice_error::kRateLimit;
  return voice_error::kBadReply;
}

// One attempt. kStaleConnection is worth another one: the server hangs up on a
// connection that has been quiet, and that is only found out by using it.
enum class Sent { kAnswered, kStaleConnection, kNobodyWaits };

// Also after a failed write: a server that refuses the key can say so and hang
// up without reading the rest.
Sent wait_for_answer(esp_http_client_handle_t client) {
  return esp_http_client_fetch_headers(client) < 0 ? Sent::kStaleConnection : Sent::kAnswered;
}

Sent send_recording(esp_http_client_handle_t client, const Upload& upload,
                    const Recording& recording) {
  // Chunked, because nobody knows how long it will be. Each chunk goes out in
  // one write: one TLS record instead of three.
  constexpr size_t kMaxSamples = 2048;   // 128 ms
  static char* packet = static_cast<char*>(
      heap_caps_malloc(16 + kMaxSamples * sizeof(int16_t), MALLOC_CAP_SPIRAM));
  if (!packet) return Sent::kStaleConnection;
  const auto send = [&](const char* data, size_t len) {
    const int head = snprintf(packet, 16, "%x\r\n", static_cast<unsigned>(len));
    memcpy(packet + head, data, len);
    memcpy(packet + head + len, "\r\n", 2);
    return write_all(client, packet, head + len + 2);
  };

  if (esp_http_client_open(client, -1) != ESP_OK) return Sent::kStaleConnection;
  if (!send(upload.head.data(), upload.head.size())) return wait_for_answer(client);
  for (size_t sent = 0;;) {
    bool done = false;
    const size_t frames = recording.frames(&done);
    if (recording.stale()) return Sent::kNobodyWaits;
    const size_t n = std::min(frames - sent, kMaxSamples);
    if (n == kMaxSamples || (done && n > 0)) {
      if (!send(reinterpret_cast<const char*>(recording.pcm + sent), n * sizeof(int16_t)))
        return wait_for_answer(client);
      sent += n;
    } else if (done) {
      break;
    } else {
      vTaskDelay(pdMS_TO_TICKS(20));
    }
  }
  if (send(upload.tail.data(), upload.tail.size())) write_all(client, "0\r\n\r\n", 5);
  return wait_for_answer(client);
}

const char* speak_elevenlabs(const SpeechAccess& access, const std::string& text,
                             const SpeechSink& sink) {
  const std::string url = "https://api.elevenlabs.io/v1/text-to-speech/" + access.voice +
                          "/stream?output_format=pcm_16000";
  const std::string body = speech_request(text);
  Connection& c = connection(access.provider);
  for (int attempt = 0; attempt < 2; attempt++) {
    esp_http_client_handle_t client = client_for(access, url, "application/json");
    if (!client) return voice_error::kTimeout;
    if (esp_http_client_open(client, body.size()) != ESP_OK ||
        !write_all(client, body.data(), body.size()) || esp_http_client_fetch_headers(client) < 0) {
      drop(c);
      continue;
    }
    if (const char* reason = check_status(client)) {
      drop(c);   // the rest of the answer is still in it
      return reason;
    }
    // Small on purpose: a read waits until it is full.
    static uint8_t* piece = static_cast<uint8_t*>(heap_caps_malloc(1024, MALLOC_CAP_SPIRAM));
    int n = -1;
    while (piece && (n = esp_http_client_read(client, reinterpret_cast<char*>(piece), 1024)) > 0) {
      if (sink(piece, n)) continue;
      drop(c);
      return nullptr;
    }
    if (n == 0 && esp_http_client_is_complete_data_received(client)) return nullptr;
    drop(c);
    return voice_error::kTimeout;
  }
  return voice_error::kTimeout;
}

// A WebSocket message can come in several frames, and a frame in several reads.
class Socket {
 public:
  explicit Socket(const std::string& api_key) {
    ssl_ = esp_transport_ssl_init();
    ws_ = ssl_ ? esp_transport_ws_init(ssl_) : nullptr;
    message_ = static_cast<char*>(heap_caps_malloc(kMaxMessage, MALLOC_CAP_SPIRAM));
    if (!ws_ || !message_) return;
    esp_transport_ssl_crt_bundle_attach(ssl_, esp_crt_bundle_attach);
    esp_transport_ws_set_path(ws_, "/v1/realtime?model=gpt-realtime-2.1-mini");
    esp_transport_ws_set_auth(ws_, ("Bearer " + api_key).c_str());
    connected_ = esp_transport_connect(ws_, "api.openai.com", 443, kTimeoutMs) >= 0;
  }
  ~Socket() {
    if (connected_) esp_transport_close(ws_);
    if (ws_) esp_transport_destroy(ws_);
    if (ssl_) esp_transport_destroy(ssl_);
    heap_caps_free(message_);
  }
  Socket(const Socket&) = delete;
  Socket& operator=(const Socket&) = delete;

  bool connected() const { return connected_; }
  int status() const { return ws_ ? esp_transport_ws_get_upgrade_request_status(ws_) : 0; }

  bool send(const std::string& text) {
    const auto opcode = static_cast<ws_transport_opcodes_t>(WS_TRANSPORT_OPCODES_TEXT |
                                                            WS_TRANSPORT_OPCODES_FIN);
    return esp_transport_ws_send_raw(ws_, opcode, text.data(), text.size(), kTimeoutMs) >= 0;
  }

  // The next whole message; empty when the connection is over or went quiet.
  std::string_view receive() {
    size_t len = 0;
    int in_frame = 0;
    int64_t last_us = esp_timer_get_time();
    while (len < kMaxMessage) {
      const int n = esp_transport_read(ws_, message_ + len, kMaxMessage - len, 1000);
      if (n < 0) return {};
      // Zero is also a ping, which the transport answers by itself.
      if (n == 0) {
        if (esp_timer_get_time() - last_us > kTimeoutMs * 1000LL) return {};
        continue;
      }
      last_us = esp_timer_get_time();
      len += n;
      in_frame += n;
      if (in_frame < esp_transport_ws_get_read_payload_len(ws_)) continue;
      in_frame = 0;
      if (esp_transport_ws_get_fin_flag(ws_)) return {message_, len};
    }
    ESP_LOGE(TAG, "a message over %u bytes", static_cast<unsigned>(kMaxMessage));
    return {};
  }

 private:
  static constexpr size_t kMaxMessage = 256 * 1024;
  esp_transport_handle_t ssl_ = nullptr;
  esp_transport_handle_t ws_ = nullptr;
  char* message_ = nullptr;
  bool connected_ = false;
};

const char* speak_openai(const SpeechAccess& access, const std::string& text,
                         const SpeechSink& sink) {
  Socket socket(access.api_key);
  if (!socket.connected()) {
    ESP_LOGE(TAG, "no realtime connection (HTTP %d)", socket.status());
    const int status = socket.status();
    if (status == 401 || status == 403) return voice_error::kAuth;
    return status == 429 ? voice_error::kRateLimit : voice_error::kTimeout;
  }
  if (!socket.send(realtime_request(text, access.voice))) return voice_error::kTimeout;
  for (;;) {
    const std::string_view message = socket.receive();
    if (message.empty()) return voice_error::kTimeout;
    const RealtimeEvent event = read_realtime_event(message);
    if (event.kind == RealtimeEvent::Kind::kDone) return nullptr;
    if (event.kind == RealtimeEvent::Kind::kFailed) {
      ESP_LOGE(TAG, "realtime: %.*s", static_cast<int>(std::min<size_t>(message.size(), 400)),
               message.data());
      return voice_error::kBadReply;
    }
    if (event.kind != RealtimeEvent::Kind::kAudio) continue;
    // On top of itself: what comes out is always behind what goes in.
    auto* audio = reinterpret_cast<uint8_t*>(const_cast<char*>(event.audio.data()));
    size_t bytes = 0;
    if (mbedtls_base64_decode(audio, event.audio.size(), &bytes, audio, event.audio.size()) != 0)
      return voice_error::kBadReply;
    if (!sink(audio, bytes)) return nullptr;
  }
}

}  // namespace

std::optional<std::string> hear(const SpeechAccess& access, const Recording& recording,
                                const char** reason) {
  const Upload upload = transcript_upload(access.provider);
  const std::string url = access.provider == SpeechProvider::kElevenLabs
                              ? "https://api.elevenlabs.io/v1/speech-to-text"
                              : "https://api.openai.com/v1/audio/transcriptions";
  const std::string type = std::string("multipart/form-data; boundary=") + kBoundary;
  Connection& c = connection(access.provider);
  *reason = voice_error::kTimeout;
  for (int attempt = 0; attempt < 2; attempt++) {
    esp_http_client_handle_t client = client_for(access, url, type);
    if (!client) return std::nullopt;
    const Sent sent = send_recording(client, upload, recording);
    if (sent != Sent::kAnswered) {
      drop(c);   // half a request is in it
      if (sent == Sent::kStaleConnection) continue;
      *reason = nullptr;
      return std::nullopt;
    }
    if ((*reason = check_status(client))) {
      drop(c);
      return std::nullopt;
    }
    std::string reply;
    char buf[512];
    int n;
    size_t total = 0;
    while ((n = esp_http_client_read(client, buf, sizeof buf)) > 0) {
      if (reply.size() < kReplyBytes) reply.append(buf, n);
      if ((total += n) > kMaxReplyBytes) break;
    }
    if (n != 0) drop(c);
    std::optional<std::string> text = read_transcript(reply);
    if (!text) {
      ESP_LOGE(TAG, "not a transcript: %.200s", reply.c_str());
      *reason = voice_error::kBadReply;
    }
    return text;
  }
  return std::nullopt;
}

int speech_rate(SpeechProvider provider) {
  return provider == SpeechProvider::kElevenLabs ? 16000 : 24000;
}

const char* speak(const SpeechAccess& access, const std::string& text, const SpeechSink& sink) {
  return access.provider == SpeechProvider::kElevenLabs ? speak_elevenlabs(access, text, sink)
                                                        : speak_openai(access, text, sink);
}

}  // namespace buddy
