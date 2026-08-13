idf_component_register(
  SRCS "main.c"
  REQUIRES esp_driver_i2s esp_driver_gpio
  EMBED_FILES "../sounds/sample.wav"
)
