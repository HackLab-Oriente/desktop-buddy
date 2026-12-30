#pragma once
// A server that is written in the test: what it answers, and what it was sent.
#include <algorithm>
#include <cstring>
#include <functional>
#include <map>
#include <string>

#include "esp_err.h"

enum esp_http_client_method_t { HTTP_METHOD_GET, HTTP_METHOD_POST };
struct esp_http_client_config_t {
  const char* url;
  esp_http_client_method_t method;
  int timeout_ms;
  bool disable_auto_redirect;
  int buffer_size_tx;
};

struct FakeServer {
  bool there = true, answers = true, cut = false;
  int status = 200;
  std::string body;
  std::function<bool()> each_byte;   // time goes by; false once the connection is over
  bool shut = false;
  int asked = 0, open_clients = 0;
  std::string url, sent;
  std::map<std::string, std::string> headers;
  size_t at = 0;
};
inline FakeServer g_server;
using esp_http_client_handle_t = FakeServer*;

inline esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t* c) {
  g_server.url = c->url;
  g_server.sent.clear();
  g_server.headers.clear();
  g_server.at = 0;
  g_server.shut = false;
  g_server.open_clients++;
  return &g_server;
}
inline esp_err_t esp_http_client_set_header(esp_http_client_handle_t c, const char* k, const char* v) {
  c->headers[k] = v;
  return ESP_OK;
}
inline esp_err_t esp_http_client_open(esp_http_client_handle_t c, int) { return c->there ? ESP_OK : ESP_FAIL; }
inline int esp_http_client_write(esp_http_client_handle_t c, const char* b, int n) {
  c->sent.append(b, n);
  c->asked++;
  return n;
}
inline int64_t esp_http_client_fetch_headers(esp_http_client_handle_t c) {
  for (int i = 0; i < 200; i++)
    if (c->each_byte && !c->each_byte()) return -1;
  return c->answers ? 0 : -1;
}
inline esp_err_t esp_http_client_set_timeout_ms(esp_http_client_handle_t, int) { return ESP_OK; }
inline int esp_http_client_get_socket(esp_http_client_handle_t) { return 5; }
inline int esp_http_client_get_status_code(esp_http_client_handle_t c) { return c->status; }
inline int esp_http_client_read(esp_http_client_handle_t c, char* out, int n) {
  // Like the real one: until `n` are there or the body ends, however long it takes.
  int got = 0;
  for (; got < n && c->at < c->body.size(); got++) {
    if (c->each_byte && !c->each_byte()) break;
    out[got] = c->body[c->at++];
  }
  return got;
}
inline bool esp_http_client_is_complete_data_received(esp_http_client_handle_t c) { return !c->cut && c->at == c->body.size(); }
inline esp_err_t esp_http_client_cleanup(esp_http_client_handle_t c) { c->open_clients--; return ESP_OK; }
