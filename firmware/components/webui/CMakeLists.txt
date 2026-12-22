idf_component_register(
  SRCS "webui.cpp"
  INCLUDE_DIRS "include"
  REQUIRES bus esp_http_server esp_wifi esp_timer nvs_flash lwip mdns
)
