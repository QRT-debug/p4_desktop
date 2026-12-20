idf_component_register(
    SRCS "ai_rank.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_http_client mbedtls net net_gate nvs_flash esp_rom
)
