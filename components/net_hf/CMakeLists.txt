idf_component_register(
    SRCS "hf_trend.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_http_client mbedtls net net_gate nvs_flash
)
