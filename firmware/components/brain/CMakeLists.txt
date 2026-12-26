idf_component_register(
  SRCS "brain_cloud.cpp" "brain_reply.cpp" "brain_request.cpp" "brain_talk.cpp"
  INCLUDE_DIRS "include"
  REQUIRES bus esp_timer esp_http_client esp-tls mbedtls
)
