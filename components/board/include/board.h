/*
 * board.h — p4_desktop 板级支持层（自建，不依赖微雪 BSP）
 *
 * 只负责三件事：点亮屏幕、识别触摸、调背光。
 * 音频 / SD 卡等以后按需独立实现，不塞进这里。
 *
 * 板级常量来源：微雪 BSP 3.0.1 的 include/bsp 头文件 + 其 .c 实现（实测值）。
 */
#pragma once

#include <stdint.h>
#include "esp_err.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_lv_adapter.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 屏幕物理尺寸 */
#define BOARD_LCD_H_RES     1024
#define BOARD_LCD_V_RES     600

/* ---- GPIO（全工程唯一出处，改这里就行） ---- */
#define BOARD_I2C_PORT          I2C_NUM_1   /* 与 BSP 一致：用 I2C1 而非 I2C0 */
#define BOARD_I2C_SCL_GPIO      8
#define BOARD_I2C_SDA_GPIO      7
#define BOARD_LCD_BACKLIGHT_GPIO 32
#define BOARD_LCD_RST_GPIO      33
#define BOARD_LCD_TOUCH_RST_GPIO GPIO_NUM_NC  /* 硬件悬空：GT911 靠上电复位 */
#define BOARD_LCD_TOUCH_INT_GPIO GPIO_NUM_NC  /* 硬件悬空：轮询读取 */

/**
 * @brief 屏幕旋转 + 触摸镜像（本板实测值，别照抄例程）
 *
 * rotation 180 + mirror 0/0 是踩出来的：
 *   例程 08 的 ROTATE_0 → 文字上下倒置；
 *   改 180 后文字正了，但触摸左右反（mirror_x 1→0）；
 *   再上下反（mirror_y 1→0）；两个都 0 才完全跟手。
 */
#define BOARD_LCD_ROTATION      ESP_LV_ADAPTER_ROTATE_180
#define BOARD_TOUCH_SWAP_XY     0
#define BOARD_TOUCH_MIRROR_X    0
#define BOARD_TOUCH_MIRROR_Y    0

/* ---------------- API ---------------- */

/**
 * @brief 初始化显示：背光 PWM + DSI PHY 供电 + DSI 总线 + EK79007 + LVGL 注册
 * @note  必须在 board_touch_init() 之前调用（GT911 靠屏复位完成上电复位）
 */
esp_err_t board_display_init(void);

/**
 * @brief 初始化触摸：I2C 总线 + GT911 探测 + LVGL indev 注册
 */
esp_err_t board_touch_init(void);

/**
 * @brief 启动 LVGL 适配层（display/indev 全部注册完毕后调用一次）
 */
esp_err_t board_lvgl_start(void);

/** @brief 背光，percent 0–100 */
esp_err_t board_backlight_set(uint8_t percent);
esp_err_t board_backlight_on(void);
esp_err_t board_backlight_off(void);

/** @brief 取 I2C 总线句柄（供音频 codec 等复用同一条总线） */
i2c_master_bus_handle_t board_i2c_bus(void);

/** @brief 取 LVGL display 指针 */
lv_display_t *board_display(void);

/* ---------------- 开发期诊断（默认关闭，见 CONFIG_BOARD_DIAG_ENABLE） ----------------
 * 搬到 board_diag.c（原在 main.c 里约 103 行）。关闭时以下三个都是空函数，
 * 调用处不需要 #ifdef。打开方式：
 *   idf.py menuconfig → Component config → p4_desktop board → 开发期诊断
 */
void board_diag_start(void);                              /**< 起 FPS 统计 + 触摸坐标探针任务 */
void board_diag_color_flash(uint32_t hex, uint32_t ms);   /**< 全屏纯色（查时序/颜色） */
void board_diag_stress_boxes(void);                       /**< 8 方块来回移动（测压力帧数） */

#ifdef __cplusplus
}
#endif
