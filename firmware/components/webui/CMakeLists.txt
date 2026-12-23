idf_component_register(
  SRCS "webui.cpp"
  INCLUDE_DIRS "include"
  EMBED_FILES www/index.html www/app.js www/style.css www/favicon.svg www/setup.html
  REQUIRES berry_host bus bootloader_support esp_http_server esp_wifi esp_timer nvs_flash lwip mdns
)
