idf_component_register(
  SRCS "config.cpp" "access.cpp"
  INCLUDE_DIRS "include"
  REQUIRES bus nvs_flash
  PRIV_REQUIRES esp_timer pack
)
