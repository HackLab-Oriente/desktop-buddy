idf_component_register(
  SRCS "voice.cpp" "speech_net.cpp" "speech_wire.cpp"
  INCLUDE_DIRS "include"
  REQUIRES bus
  PRIV_REQUIRES esp_driver_gpio esp_driver_i2s esp_http_client esp-tls mbedtls tcp_transport
)
