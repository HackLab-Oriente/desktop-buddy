idf_component_register(
  SRCS "reminders.cpp"
  INCLUDE_DIRS "include"
  REQUIRES clock
  PRIV_REQUIRES bus esp_timer heap nvs_flash pack
)
