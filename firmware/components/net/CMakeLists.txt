idf_component_register(
  SRCS "net.cpp"
  INCLUDE_DIRS "include"
  REQUIRES config
  PRIV_REQUIRES bus bootloader_support esp_event esp_netif esp_timer esp_wifi lwip mdns nvs_flash
)
