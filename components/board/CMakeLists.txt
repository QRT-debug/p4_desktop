idf_component_register(
    SRCS "board_devices.c" "board_i2c.c" "board_display.c" "board_touch.c" "board_audio.c" "board_sd.c" "board_usb_msc.c" "board_wav.c" "board_diag.c" "board_diag_player.c"
    INCLUDE_DIRS "include"
    REQUIRES
        esp_lcd
        esp_hw_support
        esp_driver_ledc
        esp_driver_i2c
        esp_driver_gpio
        esp_driver_i2s
        esp_driver_sdmmc
        fatfs
        sdmmc
        espressif__esp_codec_dev
        lvgl
        espressif__esp_lcd_ek79007
        espressif__esp_lcd_touch_gt911
        espressif__esp_lvgl_adapter
        espressif__esp_tinyusb
)
