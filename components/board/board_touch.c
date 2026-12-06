/*
 * board_touch.c — GT911 触摸
 *
 * 照抄微雪 BSP 3.0.1 的 bsp_touch_new()：I2C 总线、双地址探测（0x5D / 0x14）、
 * rst/int 悬空（GPIO_NUM_NC），镜像参数用本板实测值 0/0。
 */
#include <string.h>
#include "board.h"
#include "esp_log.h"
#include "esp_check.h"
#include "driver/i2c_master.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_touch.h"
#include "esp_lcd_touch_gt911.h"
#include "esp_lv_adapter.h"

static const char *TAG = "board.touch";

#define TOUCH_I2C_SPEED_HZ 400000

static i2c_master_bus_handle_t s_i2c   = NULL;
static esp_lcd_touch_handle_t  s_touch = NULL;

i2c_master_bus_handle_t board_i2c_bus(void) { return s_i2c; }

static esp_err_t i2c_bus_init(void)
{
    if (s_i2c != NULL) {
        return ESP_OK;
    }
    const i2c_master_bus_config_t cfg = {
        .clk_source                  = I2C_CLK_SRC_DEFAULT,
        .sda_io_num                  = BOARD_I2C_SDA_GPIO,
        .scl_io_num                  = BOARD_I2C_SCL_GPIO,
        .i2c_port                    = BOARD_I2C_PORT,
        .glitch_ignore_cnt           = 7,
        .flags.enable_internal_pullup = true,   /* 与 BSP 一致（板上另有 4.7K） */
        .trans_queue_depth           = 0,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&cfg, &s_i2c), TAG,
                        "new i2c bus (port=%d sda=%d scl=%d)",
                        BOARD_I2C_PORT, BOARD_I2C_SDA_GPIO, BOARD_I2C_SCL_GPIO);
    ESP_LOGI(TAG, "I2C%d up: SDA=GPIO%d SCL=GPIO%d @%dkHz",
             BOARD_I2C_PORT, BOARD_I2C_SDA_GPIO, BOARD_I2C_SCL_GPIO, TOUCH_I2C_SPEED_HZ / 1000);
    return ESP_OK;
}

esp_err_t board_touch_init(void)
{
    ESP_RETURN_ON_ERROR(i2c_bus_init(), TAG, "i2c bus init");

    /* GT911 上电后地址取决于 INT 电平，本板 INT 悬空 → 两个都试 */
    esp_lcd_panel_io_i2c_config_t io_cfg = ESP_LCD_TOUCH_IO_I2C_GT911_CONFIG();

    if (i2c_master_probe(s_i2c, ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS, 100) == ESP_OK) {
        ESP_LOGI(TAG, "GT911 found at 0x%02X", ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS);
    } else if (i2c_master_probe(s_i2c, ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS_BACKUP, 100) == ESP_OK) {
        ESP_LOGI(TAG, "GT911 found at 0x%02X (backup)", ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS_BACKUP);
        io_cfg.dev_addr = ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS_BACKUP;
    } else {
        ESP_LOGE(TAG, "GT911 not responding on I2C%d — check lcd reset ran first",
                 BOARD_I2C_PORT);
        return ESP_ERR_NOT_FOUND;
    }
    io_cfg.scl_speed_hz = TOUCH_I2C_SPEED_HZ;

    esp_lcd_panel_io_handle_t tp_io = NULL;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_i2c(s_i2c, &io_cfg, &tp_io), TAG, "new panel io i2c");

    const esp_lcd_touch_config_t tp_cfg = {
        .x_max        = BOARD_LCD_H_RES,
        .y_max        = BOARD_LCD_V_RES,
        .rst_gpio_num = BOARD_LCD_TOUCH_RST_GPIO,   /* NC */
        .int_gpio_num = BOARD_LCD_TOUCH_INT_GPIO,   /* NC */
        .levels = {
            .reset     = 0,
            .interrupt = 0,
        },
        .flags = {
            .swap_xy  = BOARD_TOUCH_SWAP_XY,
            .mirror_x = BOARD_TOUCH_MIRROR_X,
            .mirror_y = BOARD_TOUCH_MIRROR_Y,
        },
    };
    ESP_RETURN_ON_ERROR(esp_lcd_touch_new_i2c_gt911(tp_io, &tp_cfg, &s_touch), TAG, "new gt911");

    const esp_lv_adapter_touch_config_t touch_cfg =
        ESP_LV_ADAPTER_TOUCH_DEFAULT_CONFIG(board_display(), s_touch);
    ESP_RETURN_ON_FALSE(esp_lv_adapter_register_touch(&touch_cfg) != NULL, ESP_FAIL, TAG,
                        "register touch failed");

    ESP_LOGI(TAG, "touch ready (swap=%d mirror=%d/%d)",
             BOARD_TOUCH_SWAP_XY, BOARD_TOUCH_MIRROR_X, BOARD_TOUCH_MIRROR_Y);
    return ESP_OK;
}
