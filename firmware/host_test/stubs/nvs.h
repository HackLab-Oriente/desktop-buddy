#pragma once
#include "esp_err.h"
// NVS in memory, one namespace, with the rules that matter: keys of 15
// characters at most, and lengths that count the final NUL.
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
typedef int nvs_handle_t;
enum nvs_open_mode_t { NVS_READONLY, NVS_READWRITE };
extern std::map<std::string, std::string> g_nvs;
extern int g_nvs_writes_left;   // so that a test can make flash fail
inline const char* esp_err_to_name(esp_err_t) { return "error"; }
inline esp_err_t nvs_open(const char*, nvs_open_mode_t mode, nvs_handle_t*) {
  return mode == NVS_READONLY && g_nvs.empty() ? ESP_ERR_NVS_NOT_FOUND : ESP_OK;
}
inline void nvs_close(nvs_handle_t) {}
inline esp_err_t nvs_commit(nvs_handle_t) { return ESP_OK; }
inline esp_err_t nvs_get_str(nvs_handle_t, const char* key, char* out, size_t* len) {
  const auto it = g_nvs.find(key);
  if (it == g_nvs.end()) return ESP_ERR_NVS_NOT_FOUND;
  if (out) memcpy(out, it->second.c_str(), it->second.size() + 1);
  *len = it->second.size() + 1;
  return ESP_OK;
}
inline esp_err_t nvs_set_str(nvs_handle_t, const char* key, const char* value) {
  if (strlen(key) > 15) return ESP_ERR_NVS_KEY_TOO_LONG;
  if (g_nvs_writes_left-- <= 0) return ESP_FAIL;
  g_nvs[key] = value;
  return ESP_OK;
}
inline esp_err_t nvs_erase_key(nvs_handle_t, const char* key) {
  if (g_nvs_writes_left-- <= 0) return ESP_FAIL;
  return g_nvs.erase(key) ? ESP_OK : ESP_ERR_NVS_NOT_FOUND;
}
// A blob: the same without the NUL.
inline bool g_nvs_blobs_broken = false;   // there is one, and it cannot be read
inline esp_err_t nvs_get_blob(nvs_handle_t, const char* key, void* out, size_t* len) {
  if (g_nvs_blobs_broken) return ESP_FAIL;
  const auto it = g_nvs.find(key);
  if (it == g_nvs.end()) return ESP_ERR_NVS_NOT_FOUND;
  if (out) memcpy(out, it->second.data(), it->second.size());
  *len = it->second.size();
  return ESP_OK;
}
inline esp_err_t nvs_set_blob(nvs_handle_t, const char* key, const void* value, size_t len) {
  if (strlen(key) > 15) return ESP_ERR_NVS_KEY_TOO_LONG;
  if (g_nvs_writes_left-- <= 0) return ESP_FAIL;
  g_nvs[key] = std::string(static_cast<const char*>(value), len);
  return ESP_OK;
}
