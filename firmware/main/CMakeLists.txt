idf_component_register(
  SRCS "main.cpp"
  REQUIRES bus actions timers senses expressions lines pack brain net voice webui berry_host config notes nvs_flash
           heap mbedtls
)
