/*
 * board_display.c — 显示与背光
 *
 * 全部实现照抄微雪 BSP 3.0.1 的 bsp_display_new_with_handles() /
 * bsp_enable_dsi_phy_power() / bsp_display_brightness_init()，
 * 只把 BSP 的 Kconfig 常量换成这里的 #define（值都来自实测能跑的配置）。
 */
#include <string.h>
#include "board.h"
#include "esp_log.h"
#include "esp_check.h"
#include "driver/ledc.h"
#include "esp_ldo_regulator.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_ek79007.h"
#include "esp_lv_adapter.h"

static const char *TAG = "board.disp";

/* ---- 显示链路参数（抄自 BSP，实测值） ---- */
#define DSI_LANE_NUM            2
#define DSI_LANE_BITRATE_MBPS   1000
#define DSI_PHY_LDO_CHAN        3       /* LDO_VO3 → VDD_MIPI_DPHY */
#define DSI_PHY_LDO_MV          2500
#define DPI_BUFFER_NUMS         3       /* ★ 必须 3：adapter 的 TRIPLE_PARTIAL 强制要 3 个 fb，写 2 会 get_frame_buffer 失败 */

/* ---- 背光 PWM（抄自 BSP，含 output_invert=1） ---- */
#define BL_LEDC_CH              1
#define BL_LEDC_TIMER           1
#define BL_LEDC_RES             LEDC_TIMER_10_BIT
#define BL_LEDC_FREQ_HZ         5000
#define BL_LEDC_DUTY_MAX        1023
#define BL_BOOT_PCT             80      /* ★ 开机默认背光 80%（与设置页原默认值一致，用户 2026-12-29 定） */

static esp_ldo_channel_handle_t s_phy_pwr = NULL;
static esp_lcd_panel_handle_t   s_panel   = NULL;
static esp_lcd_panel_io_handle_t s_io     = NULL;
static lv_display_t            *s_disp    = NULL;
static uint8_t                  s_bl_pct  = 0;      /* 当前背光百分比：单一数据源（设置页滑条/数值都读这里） */

/* ---------------- 背光 ---------------- */

static esp_err_t backlight_pwm_init(void)
{
    const ledc_timer_config_t tcfg = {
        .speed_mode      = LEDC_LOW_SPEED_MODE,
        .duty_resolution = BL_LEDC_RES,
        .timer_num       = BL_LEDC_TIMER,
        .freq_hz         = BL_LEDC_FREQ_HZ,
        .clk_cfg         = LEDC_AUTO_CLK,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&tcfg), TAG, "ledc timer config");

    const ledc_channel_config_t ccfg = {
        .gpio_num   = BOARD_LCD_BACKLIGHT_GPIO,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel    = BL_LEDC_CH,
        .intr_type  = LEDC_INTR_DISABLE,
        .timer_sel  = BL_LEDC_TIMER,
        .duty       = 0,          /* 先全灭，点亮后由 main 决定亮度 */
        .hpoint     = 0,
        .flags.output_invert = 1, /* ★ 与 BSP 一致：本板背光为反相驱动 */
    };
    return ledc_channel_config(&ccfg);
}

esp_err_t board_backlight_set(uint8_t percent)
{
    if (percent > 100) percent = 100;
    uint32_t duty = (uint32_t)BL_LEDC_DUTY_MAX * percent / 100;
    ESP_RETURN_ON_ERROR(ledc_set_duty(LEDC_LOW_SPEED_MODE, BL_LEDC_CH, duty), TAG, "set duty");
    ESP_RETURN_ON_ERROR(ledc_update_duty(LEDC_LOW_SPEED_MODE, BL_LEDC_CH), TAG, "update duty");
    s_bl_pct = percent;   /* 成功才记 */
    return ESP_OK;
}

uint8_t board_backlight_get(void)
{
    return s_bl_pct;      /* ★ 单一数据源：设置页不要自己存值/写死 80 */
}

esp_err_t board_backlight_on(void)  { return board_backlight_set(100); }
esp_err_t board_backlight_default(void) { return board_backlight_set(BL_BOOT_PCT); }
esp_err_t board_backlight_off(void) { return board_backlight_set(0); }

/* ---------------- 显示 ---------------- */

static esp_err_t dsi_phy_power_on(void)
{
    if (s_phy_pwr) return ESP_OK;
    esp_ldo_channel_config_t ldo = {
        .chan_id    = DSI_PHY_LDO_CHAN,
        .voltage_mv = DSI_PHY_LDO_MV,
    };
    ESP_RETURN_ON_ERROR(esp_ldo_acquire_channel(&ldo, &s_phy_pwr), TAG,
                        "acquire LDO ch%d for DSI PHY", DSI_PHY_LDO_CHAN);
    ESP_LOGI(TAG, "DSI PHY powered (LDO ch%d @ %dmV)", DSI_PHY_LDO_CHAN, DSI_PHY_LDO_MV);
    return ESP_OK;
}

esp_err_t board_display_init(void)
{
    ESP_RETURN_ON_ERROR(backlight_pwm_init(), TAG, "backlight pwm");
    ESP_RETURN_ON_ERROR(dsi_phy_power_on(),   TAG, "dsi phy power");

    /* 1. DSI 总线（顺带初始化 PHY） */
    esp_lcd_dsi_bus_handle_t dsi_bus = NULL;
    const esp_lcd_dsi_bus_config_t bus_cfg = {
        .bus_id             = 0,
        .num_data_lanes     = DSI_LANE_NUM,
        .phy_clk_src        = 0,
        .lane_bit_rate_mbps = DSI_LANE_BITRATE_MBPS,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_dsi_bus(&bus_cfg, &dsi_bus), TAG, "new dsi bus");

    /* 2. DBI 命令通道 */
    const esp_lcd_dbi_io_config_t dbi_cfg = {
        .virtual_channel = 0,
        .lcd_cmd_bits    = 8,
        .lcd_param_bits  = 8,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_dbi(dsi_bus, &dbi_cfg, &s_io), TAG, "new dbi io");

    /* 3. DPI + EK79007 面板（video timing 由宏内置：1024x600 / 52MHz / 2 lane） */
    esp_lcd_dpi_panel_config_t dpi_cfg = EK79007_1024_600_PANEL_60HZ_CONFIG_CF(LCD_COLOR_FMT_RGB565);
    dpi_cfg.num_fbs = DPI_BUFFER_NUMS;

    const ek79007_vendor_config_t vendor_cfg = {
        .mipi_config = {
            .dsi_bus    = dsi_bus,
            .dpi_config = &dpi_cfg,
        },
    };
    const esp_lcd_panel_dev_config_t dev_cfg = {
        .bits_per_pixel = 16,
        .rgb_ele_order  = LCD_RGB_ELEMENT_ORDER_RGB,
        .reset_gpio_num = BOARD_LCD_RST_GPIO,
        .vendor_config  = (void *)&vendor_cfg,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_ek79007(s_io, &dev_cfg, &s_panel), TAG, "new ek79007");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(s_panel), TAG, "panel reset");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(s_panel), TAG, "panel init");
    ESP_LOGI(TAG, "EK79007 panel ready");

    /* 4. 注册到 LVGL 适配层（此时还未 start，等触摸也注册完） */
    /* ★★★ 2026-12-12 21:3x：照微雪 brookesia board_display.c:151 的配置。
     *   默认配置是 优先级6 / 8KB / 不绑核 ⇒ 列表滚动和键盘输入时被其它任务抢占，明显卡。
     *   微雪把它提到 优先级10 / 16KB / 栈放PSRAM / 绑核1，注释写明"防止 GUI 任务被饿死"。
     *   这是列表+键盘**都卡**的共同根因（单次渲染只有 1ms，不是渲染慢，是调度不及时）。 */
    esp_lv_adapter_config_t acfg = ESP_LV_ADAPTER_DEFAULT_CONFIG();
    acfg.task_stack_size = 16 * 1024;
    acfg.task_priority   = 10;
    acfg.task_core_id    = 1;
    acfg.stack_in_psram  = true;
    ESP_RETURN_ON_ERROR(esp_lv_adapter_init(&acfg), TAG, "lv adapter init");

    const esp_lv_adapter_display_config_t disp_cfg = {
        .panel    = s_panel,
        .panel_io = s_io,
        .profile  = {
            .interface            = ESP_LV_ADAPTER_PANEL_IF_MIPI_DSI,
            .rotation             = BOARD_LCD_ROTATION,
            .hor_res              = BOARD_LCD_H_RES,
            .ver_res              = BOARD_LCD_V_RES,
            .buffer_height        = 50,
            /* ★ 2026-12-12 22:2x：**撤销 use_psram=true** —— 实测它加剧内部DMA耗尽
             *   （连接后 internalDMA 从 37KB 掉到 0 且不恢复）。改回 false。 */
            .use_psram            = false,
            /* ★ 2026-12-08 改回 false：PPA 参与刷新后，**整屏刷新会永久卡住**
             *   （timer_handler 之后不再有刷新完成回调，fps 归零）。
             *   在确认 PPA 路径可用前不要打开。 */
            .enable_ppa_accel     = false,
                        .require_double_buffer = false,
        },
                .tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_TRIPLE_PARTIAL,
    };
    s_disp = esp_lv_adapter_register_display(&disp_cfg);
    ESP_RETURN_ON_FALSE(s_disp != NULL, ESP_FAIL, TAG, "register display failed");

    ESP_LOGI(TAG, "display registered: %dx%d, rotation=%d",
             BOARD_LCD_H_RES, BOARD_LCD_V_RES, (int)BOARD_LCD_ROTATION);
    return ESP_OK;
}

esp_err_t board_lvgl_start(void)
{
    ESP_RETURN_ON_ERROR(esp_lv_adapter_start(), TAG, "lv adapter start");
    ESP_LOGI(TAG, "LVGL adapter started");
    return ESP_OK;
}

lv_display_t *board_display(void) { return s_disp; }

/* 暴露 DSI panel 句柄：用于读取真实帧缓冲（诊断/截图用） */
esp_lcd_panel_handle_t board_display_panel(void) { return s_panel; }
