idf_component_register(
    SRCS "web_portal.c"
    INCLUDE_DIRS "include"
    REQUIRES
        esp_http_server
        board
        net
)
