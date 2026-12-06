idf_component_register(
    SRCS "net_wifi.c"
    INCLUDE_DIRS "include"
    # esp_wifi 在 P4 上由 esp_wifi_remote 提供（转发到 C6）
    REQUIRES esp_wifi esp_netif esp_event nvs_flash
)
