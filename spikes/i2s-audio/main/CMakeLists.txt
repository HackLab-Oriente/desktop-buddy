idf_component_register(
  SRCS "main.c"
  REQUIRES esp_driver_i2s esp_driver_gpio
  EMBED_FILES "../sounds/a_raw.wav" "../sounds/b_hp.wav"
)
