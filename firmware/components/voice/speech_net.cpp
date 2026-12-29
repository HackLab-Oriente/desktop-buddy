#include "speech_net.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <mutex>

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
#include "lwip/sockets.h"
#include "mbedtls/base64.h"
#include "speech_wire.h"

namespace buddy {
namespace {

constexpr char TAG[] = "speech";
constexpr int kTimeoutMs = 15000;
// For connecting ahead of time, in each step of it: the sentence waits until it
// gives up.
constexpr int kEarlyTimeoutMs = 4000;
// How long a realtime connection is kept for the next sentence: while there is a
// conversation, which the brain also forgets after five minutes. OpenAI ends a
// session after an hour.
constexpr int64_t kIdleUs = 5 * 60 * 1000000LL;
constexpr int64_t kSessionUs = 50 * 60 * 1000000LL;
// How long it has to answer a ping. A lost packet is sent again after 1.5 s.
constexpr int kPingMs = 2000;

// What is kept of a transcript: 30 s of talking is 1 KB, and ElevenLabs sends
// 20 KB more with the timing of each word. Those are read and thrown away, so
// that the connection can be used again, but not for ever.
constexpr size_t kReplyBytes = 4 * 1024;
constexpr size_t kMaxReplyBytes = 128 * 1024;

// One HTTP connection per provider, kept between turns: the TLS handshake costs
// more than the rest of the request. Hearing and speaking share it.
struct Backend {
  const char* key_header;
  const char* key_prefix;
  const char* transcribe_url;
  int rate;
  const char* (*speak)(const SpeechAccess&, const std::string&, const SpeechSink&);
};
const char* speak_elevenlabs(const SpeechAccess&, const std::string&, const SpeechSink&);
const char* speak_openai(const SpeechAccess&, const std::string&, const SpeechSink&);

const Backend& backend(SpeechProvider provider) {
  static constexpr Backend kElevenLabs = {"xi-api-key", "", "https://api.elevenlabs.io/v1/speech-to-text",
                                          16000, speak_elevenlabs};
  static constexpr Backend kOpenAi = {"authorization", "Bearer ",
                                      "https://api.openai.com/v1/audio/transcriptions", 24000,
                                      speak_openai};
  switch (provider) {   // no default: another provider must not compile until it is here
    case SpeechProvider::kElevenLabs: return kElevenLabs;
    case SpeechProvider::kOpenAi: return kOpenAi;
  }
  return kElevenLabs;
}

struct Connection {
  esp_http_client_handle_t client = nullptr;
  std::string api_key;   // it is in the headers of the client
};
Connection s_connections[2];

Connection& connection(SpeechProvider provider) {
  return s_connections[static_cast<int>(provider)];
}

void drop(Connection& c) {
  if (c.client) esp_http_client_cleanup(c.client);
  c.client = nullptr;
}

// The server hung up. Closed and not dropped: the client has the TLS session,
// and with it the next handshake is a fraction of the first.
void hang_up(Connection& c) { esp_http_client_close(c.client); }

esp_http_client_handle_t client_for(const SpeechAccess& access, const std::string& url,
                                    const std::string& content_type) {
  const Backend& api = backend(access.provider);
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
    esp_http_client_set_header(c.client, api.key_header, (api.key_prefix + c.api_key).c_str());
  }
  if (esp_http_client_set_url(c.client, url.c_str()) != ESP_OK ||
      esp_http_client_set_method(c.client, HTTP_METHOD_POST) != ESP_OK ||
      esp_http_client_set_header(c.client, "content-type", content_type.c_str()) != ESP_OK) {
    drop(c);
    return nullptr;
  }
  return c.client;
}

void set_wait(int fd, int ms) {
  const timeval wait = {.tv_sec = ms / 1000, .tv_usec = (ms % 1000) * 1000};
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait);
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &wait, sizeof wait);
}

// Otherwise the end of what was written waits until the rest is acknowledged.
void send_at_once(int fd) {
  const int on = 1;
  setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
}

bool write_all(esp_http_client_handle_t client, const char* data, size_t len) {
  return esp_http_client_write(client, data, len) == static_cast<int>(len);
}

// Null for 200. The body says why, but OpenAI's about a bad key has part of it.
const char* check_status(esp_http_client_handle_t client) {
  const int status = esp_http_client_get_status_code(client);
  if (status == 200) return nullptr;
  char why[257] = {};
  esp_http_client_read(client, why, sizeof why - 1);
  const char* reason = failure(status, why);
  ESP_LOGE(TAG, "HTTP %d: %s", status, reason == voice_error::kAuth ? "the key" : why);
  return reason;
}

// One attempt. kStaleConnection is worth another one: the server hangs up on a
// connection that has been quiet, and that is only found out by using it.
enum class Sent { kAnswered, kStaleConnection, kSilence, kNobodyWaits };

// Also after a failed write: a server that refuses the key can say so and hang
// up without reading the rest.
//
// Second by second, to notice that nobody waits for it any more. A server that
// took the request and says nothing does not get it again.
Sent wait_for_answer(esp_http_client_handle_t client, const std::function<bool()>& nobody_waits) {
  const int64_t start_us = esp_timer_get_time();
  Sent out = Sent::kSilence;
  esp_http_client_set_timeout_ms(client, 1000);
  while (esp_timer_get_time() - start_us < kTimeoutMs * 1000LL) {
    const int64_t got = esp_http_client_fetch_headers(client);
    if (got != -ESP_ERR_HTTP_EAGAIN) {
      out = got < 0 ? Sent::kStaleConnection : Sent::kAnswered;
      break;
    }
    if (nobody_waits()) {
      out = Sent::kNobodyWaits;
      break;
    }
  }
  esp_http_client_set_timeout_ms(client, kTimeoutMs);
  return out;
}

Sent send_recording(esp_http_client_handle_t client, const Upload& upload,
                    const Recording& recording) {
  // Chunked, because nobody knows how long it will be. Each chunk goes out in
  // one write, and with its frame it fits one TLS record.
  constexpr size_t kMaxSamples = 2044;   // 128 ms
  static char* packet = static_cast<char*>(
      heap_caps_malloc(16 + kMaxSamples * sizeof(int16_t), MALLOC_CAP_SPIRAM));
  if (!packet) return Sent::kStaleConnection;
  const auto send = [&](const char* data, size_t len) {
    const int head = snprintf(packet, 16, "%x\r\n", static_cast<unsigned>(len));
    memcpy(packet + head, data, len);
    memcpy(packet + head + len, "\r\n", 2);
    return write_all(client, packet, head + len + 2);
  };

  const int64_t start_us = esp_timer_get_time();
  if (esp_http_client_open(client, -1) != ESP_OK) return Sent::kStaleConnection;
  const int64_t open_us = esp_timer_get_time();
  send_at_once(esp_http_client_get_socket(client));
  if (!send(upload.head.data(), upload.head.size())) return wait_for_answer(client, recording.stale);
  for (size_t sent = 0;;) {
    bool done = false;
    const size_t frames = recording.frames(&done);
    if (recording.stale()) return Sent::kNobodyWaits;
    const size_t n = std::min(frames - sent, kMaxSamples);
    if (n == kMaxSamples || (done && n > 0)) {
      if (!send(reinterpret_cast<const char*>(recording.pcm + sent), n * sizeof(int16_t)))
        return wait_for_answer(client, recording.stale);
      sent += n;
    } else if (done) {
      break;
    } else {
      vTaskDelay(pdMS_TO_TICKS(20));
    }
  }
  // With the end of the body, in one piece.
  char head[16];
  snprintf(head, sizeof head, "%x\r\n", static_cast<unsigned>(upload.tail.size()));
  const std::string end = head + upload.tail + "\r\n0\r\n\r\n";
  write_all(client, end.data(), end.size());
  const int64_t sent_us = esp_timer_get_time();
  const Sent out = wait_for_answer(client, recording.stale);
  // For the log: whether a slow turn was the connection, the upload or the provider.
  ESP_LOGI(TAG, "connected in %d ms, and answered %d ms after the upload",
           static_cast<int>((open_us - start_us) / 1000),
           static_cast<int>((esp_timer_get_time() - sent_us) / 1000));
  return out;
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
        !write_all(client, body.data(), body.size())) {
      hang_up(c);
      continue;
    }
    const Sent sent = wait_for_answer(client, [&sink] { return !sink(nullptr, 0); });
    if (sent != Sent::kAnswered) {
      hang_up(c);
      if (sent == Sent::kStaleConnection) continue;
      return sent == Sent::kSilence ? voice_error::kTimeout : nullptr;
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

// The TLS under the WebSocket. It outlives the connection for the session it
// keeps: without it every sentence would pay a whole handshake.
esp_transport_handle_t s_tls = nullptr;

// A WebSocket message can come in several frames, and a frame in several reads.
class Socket {
 public:
  explicit Socket(const SpeechAccess& access, int timeout_ms = kTimeoutMs)
      : api_key_(access.api_key), voice_(access.voice) {
    if (!s_tls && (s_tls = esp_transport_ssl_init()))
      esp_transport_ssl_crt_bundle_attach(s_tls, esp_crt_bundle_attach);
    ws_ = s_tls ? esp_transport_ws_init(s_tls) : nullptr;
    message_ = static_cast<char*>(heap_caps_malloc(kMaxMessage, MALLOC_CAP_SPIRAM));
    if (!ws_ || !message_) return;
    esp_transport_ws_set_path(ws_, "/v1/realtime?model=gpt-realtime-2.1-mini");
    esp_transport_ws_set_auth(ws_, ("Bearer " + api_key_).c_str());
    connected_ = esp_transport_connect(ws_, "api.openai.com", 443, timeout_ms) >= 0;
    if (!connected_) return;
    // It stays in the socket, and there it would also cut a sentence that stalls.
    const int fd = esp_transport_get_socket(ws_);
    set_wait(fd, kTimeoutMs);
    send_at_once(fd);
    // Or one that died without a word while it waited would cost a sentence.
    const int on = 1, idle_s = 15, every_s = 5, count = 3;
    setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof on);
    setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &idle_s, sizeof idle_s);
    setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &every_s, sizeof every_s);
    setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &count, sizeof count);
  }
  ~Socket() {
    bool resumable = false;
    if (connected_) {
      // Now and not on connecting, because TLS 1.3 sends it after that.
      esp_transport_ssl_session_ticket_operation(s_tls, ESP_TRANSPORT_SESSION_TICKET_SAVE);
      resumable = esp_transport_ssl_session_ticket_operation(
                      s_tls, ESP_TRANSPORT_SESSION_TICKET_USE) == ESP_OK;
      esp_transport_close(ws_);
    }
    if (ws_) esp_transport_destroy(ws_);
    // Without a new session it still points at the one that was just freed.
    if (s_tls && !resumable) {
      esp_transport_destroy(s_tls);
      s_tls = nullptr;
    }
    heap_caps_free(message_);
  }
  Socket(const Socket&) = delete;
  Socket& operator=(const Socket&) = delete;

  // A session cannot change its voice once it has talked.
  bool fits(const SpeechAccess& access) const {
    return api_key_ == access.api_key && voice_ == access.voice;
  }
  bool connected() const { return connected_; }
  void used() { used_us_ = esp_timer_get_time(); }

  // Between sentences. Reads what came, which nobody wants, because the transport
  // only answers a ping when it is read. False if it is no use any more.
  bool still_good() {
    const int fd = esp_transport_get_socket(ws_);
    set_wait(fd, 1000);   // a sentence may be waiting for this
    const bool good = drain();
    set_wait(fd, kTimeoutMs);
    return good;
  }

  // The same, but asking the server: a router that restarted says nothing.
  bool answers() {
    if (!still_good()) return false;
    const auto ping = static_cast<ws_transport_opcodes_t>(WS_TRANSPORT_OPCODES_PING |
                                                          WS_TRANSPORT_OPCODES_FIN);
    return esp_transport_ws_send_raw(ws_, ping, nullptr, 0, kPingMs) >= 0 &&
           esp_transport_poll_read(ws_, kPingMs) > 0 && still_good();
  }

  int status() const { return ws_ ? esp_transport_ws_get_upgrade_request_status(ws_) : 0; }

  bool send(const std::string& text) {
    const auto opcode = static_cast<ws_transport_opcodes_t>(WS_TRANSPORT_OPCODES_TEXT |
                                                            WS_TRANSPORT_OPCODES_FIN);
    return esp_transport_ws_send_raw(ws_, opcode, text.data(), text.size(), kTimeoutMs) >= 0;
  }

  // The next whole message; empty when the connection is over or went quiet, or
  // nobody waits for it.
  std::string_view receive(const SpeechSink& sink) {
    size_t len = 0;
    int in_frame = 0;
    int64_t last_us = esp_timer_get_time();
    while (len < kMaxMessage) {
      const int n = esp_transport_read(ws_, message_ + len, kMaxMessage - len, 1000);
      if (n < 0) return {};
      // Zero is also a ping, which the transport answers by itself.
      if (n == 0) {
        if (!sink(nullptr, 0)) return {};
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
  bool drain() {
    const int64_t now_us = esp_timer_get_time();
    if (now_us - used_us_ > kIdleUs || now_us - opened_us_ > kSessionUs) return false;
    int in_frame = 0;
    for (int reads = 0; reads < 50; reads++) {
      const int waiting = esp_transport_poll_read(ws_, 0);
      if (waiting < 0) return false;
      if (waiting == 0) return in_frame == 0;
      const int n = esp_transport_read(ws_, message_, kMaxMessage, 1000);
      if (n < 0) return false;
      in_frame += n;
      if (in_frame >= esp_transport_ws_get_read_payload_len(ws_)) in_frame = 0;
    }
    return false;
  }

  static constexpr size_t kMaxMessage = 256 * 1024;
  const std::string api_key_, voice_;
  esp_transport_handle_t ws_ = nullptr;
  char* message_ = nullptr;
  bool connected_ = false;
  const int64_t opened_us_ = esp_timer_get_time();
  int64_t used_us_ = opened_us_;
};

// For as long as there is a Socket in use, or one being opened. Never two at a time:
// they share s_tls.
std::mutex s_socket_mu;
// Open and with nothing asked yet.
std::unique_ptr<Socket> s_ready;

// How far a sentence got.
struct Progress {
  bool taken = false;   // the server answered to it
  bool done = false;    // all of it came, and the connection is good for another
};
const char* speak_openai(Socket& socket, const SpeechAccess& access, const std::string& text,
                         const SpeechSink& sink, Progress& progress) {
  if (!socket.connected()) {
    const int status = socket.status();
    ESP_LOGE(TAG, "no realtime connection (HTTP %d)", status);
    return status > 0 ? failure(status, {}) : voice_error::kTimeout;
  }
  if (!socket.send(realtime_request(text, access.voice))) return voice_error::kTimeout;
  for (;;) {
    const std::string_view message = socket.receive(sink);
    if (message.empty()) return sink(nullptr, 0) ? voice_error::kTimeout : nullptr;
    // And not the greeting, "session.created", or the end of the sentence before.
    if (message.substr(0, 64).find("\"response.") != message.npos) progress.taken = true;
    const RealtimeEvent event = read_realtime_event(message);
    if (event.kind == RealtimeEvent::Kind::kDone) {
      progress.done = true;
      return nullptr;
    }
    if (event.kind == RealtimeEvent::Kind::kFailed) {
      const char* reason = failure(0, message);
      if (reason != voice_error::kAuth)   // that one has part of the key
        ESP_LOGE(TAG, "realtime: %.*s", static_cast<int>(std::min<size_t>(message.size(), 400)),
                 message.data());
      return reason;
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

const char* speak_openai(const SpeechAccess& access, const std::string& text,
                         const SpeechSink& sink) {
  std::unique_lock<std::mutex> lock(s_socket_mu, std::defer_lock);
  while (!lock.try_lock()) {   // speak_soon() is at it
    if (!sink(nullptr, 0)) return nullptr;
    vTaskDelay(pdMS_TO_TICKS(10));
  }
  if (!sink(nullptr, 0)) return nullptr;   // the connection is for the next one
  std::unique_ptr<Socket> socket = std::move(s_ready);
  if (socket && !socket->fits(access)) socket.reset();
  const char* reason = nullptr;
  Progress progress;
  if (socket) {
    const int64_t start_us = esp_timer_get_time();
    reason = speak_openai(*socket, access, text, sink, progress);
    // The server can have hung up while it waited, and that is only found out by
    // using it. Or it refuses the sentence for something of the ones before. One that
    // took it does not get it again: it is paid.
    const bool hung_up = reason == voice_error::kTimeout &&
                         esp_timer_get_time() - start_us < kTimeoutMs * 1000LL;
    if ((hung_up || reason == voice_error::kBadReply) && !progress.taken && sink(nullptr, 0)) {
      ESP_LOGW(TAG, "the connection that was ready is no use: %s", reason);
      socket.reset();
    }
  }
  if (!socket) {
    socket = std::make_unique<Socket>(access);
    reason = speak_openai(*socket, access, text, sink, progress);
  }
  if (progress.done) {
    s_ready = std::move(socket);
    s_ready->used();
  }
  return reason;
}

}  // namespace

bool speak_soon(const SpeechAccess& access) {
  std::lock_guard<std::mutex> lock(s_socket_mu);
  // The one of ElevenLabs is kept between turns.
  const bool wanted = access.provider == SpeechProvider::kOpenAi && !access.api_key.empty();
  if (wanted && s_ready && s_ready->fits(access) && s_ready->answers()) {
    s_ready->used();
    return true;
  }
  s_ready.reset();   // before the next one, see s_tls
  if (!wanted) return false;
  s_ready = std::make_unique<Socket>(access, kEarlyTimeoutMs);
  // Said again, with the reason, if the sentence cannot be said either.
  if (!s_ready->connected()) s_ready.reset();
  return s_ready != nullptr;
}

void speak_keep() {
  std::unique_lock<std::mutex> lock(s_socket_mu, std::try_to_lock);
  if (lock && s_ready && !s_ready->still_good()) s_ready.reset();
}

std::optional<std::string> hear(const SpeechAccess& access, const Recording& recording,
                                const char** reason) {
  std::string language = access.language;
  Upload upload = transcript_upload(access.provider, language);
  const std::string url = backend(access.provider).transcribe_url;
  const std::string type = std::string("multipart/form-data; boundary=") + kBoundary;
  Connection& c = connection(access.provider);
  *reason = voice_error::kTimeout;
  for (int attempt = 0; attempt < 2; attempt++) {
    esp_http_client_handle_t client = client_for(access, url, type);
    if (!client) return std::nullopt;
    const Sent sent = send_recording(client, upload, recording);
    if (sent != Sent::kAnswered) {
      hang_up(c);   // half a request is in it
      if (sent == Sent::kStaleConnection) continue;
      if (sent == Sent::kNobodyWaits) *reason = nullptr;
      return std::nullopt;
    }
    if ((*reason = check_status(client))) {
      const int status = esp_http_client_get_status_code(client);
      drop(c);
      // "jp" is two letters and no language: a slip in a pack must not leave the
      // buddy deaf.
      if ((status == 400 || status == 422) && *reason == voice_error::kBadReply && !language.empty()) {
        ESP_LOGW(TAG, "again without the language of the pack, \"%s\"", language.c_str());
        language.clear();
        upload = transcript_upload(access.provider, language);
        *reason = voice_error::kTimeout;
        attempt = -1;   // a new request, with its own second try
        continue;
      }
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

void silence_key_log() { esp_log_level_set("transport_ws", ESP_LOG_NONE); }

int speech_rate(SpeechProvider provider) { return backend(provider).rate; }

const char* speak(const SpeechAccess& access, const std::string& text, const SpeechSink& sink) {
  return backend(access.provider).speak(access, text, sink);
}

}  // namespace buddy
