set(SRCS "voice.cpp" "speech_net.cpp" "speech_wire.cpp")
if(CONFIG_BUDDY_WAKE_WORD)
  list(APPEND SRCS "wake.cpp")
endif()

idf_component_register(
  SRCS ${SRCS}
  INCLUDE_DIRS "include"
  REQUIRES bus
  PRIV_REQUIRES esp_driver_gpio esp_driver_i2s esp_http_client esp_partition esp-tls mbedtls tcp_transport
)

if(CONFIG_BUDDY_WAKE_WORD)
  idf_component_get_property(espdl_dir espressif__esp-dl COMPONENT_DIR)
  include(${espdl_dir}/cmake/strip.cmake)
  esp_dl_strip_add(${COMPONENT_DIR}/wake-kernels.yml)
endif()
