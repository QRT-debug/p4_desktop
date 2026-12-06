/*
 * board_i2c.c — I2C 总线单所有者（2026-12-07 从 board_touch.c 剥出来）
 *
 * 为什么必须独立成一个文件：
 *
 *   原理图核对结果 —— SCL=GPIO8 / SDA=GPIO7 这**一条总线**上挂了 5 类设备：
 *     ① GT911 触摸（0x5D / 0x14）
 *     ② ES8311 codec      ┐
 *     ③ ES7210 ADC        ┘ 都是 CDATA/CCLK 走同一条 I2C
 *     ④ MIPI-CSI 摄像头的 SCCB
 *     ⑤ 外部 PH2.0 I2C 扩展口
 *
 *   ⇒ 谁都不能自己 `i2c_new_master_bus()`。第二个 init 会直接失败，
 *     而失败时往往表现为"触摸好好的，加了音频就不灵"，极难排查。
 *
 * 规则：本文件是**唯一**创建总线的地方；其它设备一律 `board_i2c_bus()` 拿句柄，
 *       再用 `i2c_master_bus_add_device()` 挂自己的设备。
 */
#include "board.h"
#include "esp_log.h"
#include "esp_check.h"
#include "driver/i2c_master.h"

static const char *TAG = "board.i2c";

static i2c_master_bus_handle_t s_bus = NULL;

esp_err_t board_i2c_init(void)
{
    if (s_bus != NULL) {
        return ESP_OK;              /* 幂等：多点调用只初始化一次 */
    }

    const i2c_master_bus_config_t cfg = {
        .clk_source                   = I2C_CLK_SRC_DEFAULT,
        .sda_io_num                   = BOARD_I2C_SDA_GPIO,
        .scl_io_num                   = BOARD_I2C_SCL_GPIO,
        .i2c_port                     = BOARD_I2C_PORT,
        .glitch_ignore_cnt            = 7,
        .flags.enable_internal_pullup  = true,   /* 与微雪 BSP 一致（板上另有 4.7K） */
        .trans_queue_depth            = 0,
    };

    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&cfg, &s_bus), TAG,
                        "new i2c bus (port=%d sda=%d scl=%d)",
                        BOARD_I2C_PORT, BOARD_I2C_SDA_GPIO, BOARD_I2C_SCL_GPIO);

    ESP_LOGI(TAG, "I2C%d up: SDA=GPIO%d SCL=GPIO%d @%dkHz",
             BOARD_I2C_PORT, BOARD_I2C_SDA_GPIO, BOARD_I2C_SCL_GPIO,
             BOARD_I2C_SPEED_HZ / 1000);
    return ESP_OK;
}

i2c_master_bus_handle_t board_i2c_bus(void)
{
    return s_bus;
}
