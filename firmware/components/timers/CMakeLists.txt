idf_component_register(
  SRCS "timers.cpp"
  INCLUDE_DIRS "include"
  PRIV_REQUIRES bus esp_timer
)
