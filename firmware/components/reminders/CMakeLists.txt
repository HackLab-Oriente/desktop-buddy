idf_component_register(
  SRCS "reminders.cpp"
  INCLUDE_DIRS "include"
  PRIV_REQUIRES bus clock esp_timer heap nvs_flash pack
)
