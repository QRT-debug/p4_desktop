idf_component_register(
    SRCS "bili_hot.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_http_client mbedtls net net_gate
)
