idf_component_register(
    SRCS "net_wifi.c" "net_time.c"
    INCLUDE_DIRS "include"
    # esp_wifi 在 P4 上由 IDF 内置 esp_wifi/remote 提供（转发到 C6）
    # lwip：esp_sntp.h 在 lwip 组件里
    REQUIRES esp_wifi esp_netif esp_event nvs_flash lwip esp_hosted esp_driver_sdmmc
)
