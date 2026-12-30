idf_component_register(
  SRCS "home.cpp" "home_wire.cpp"
  INCLUDE_DIRS "include"
  PRIV_REQUIRES config esp_http_client esp_timer lwip pack
)
