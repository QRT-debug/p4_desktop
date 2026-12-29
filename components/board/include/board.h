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
#include <stdbool.h>
#include <stdio.h>
#include "esp_err.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_lv_adapter.h"
#include "esp_codec_dev.h"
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
#define BOARD_I2C_SPEED_HZ      400000      /* GT911 / ES8311 / ES7210 共用 */
#define BOARD_LCD_BACKLIGHT_GPIO 32
#define BOARD_LCD_RST_GPIO      33
#define BOARD_LCD_TOUCH_RST_GPIO GPIO_NUM_NC  /* 硬件悬空：GT911 靠上电复位 */
#define BOARD_LCD_TOUCH_INT_GPIO GPIO_NUM_NC  /* 硬件悬空：轮询读取 */

/* ---- 音频：ES8311 codec + ES7210 四路 ADC + NS4150B 功放 ----
 *
 * ★ 2026-12-07 按原理图 `ESP32-P4-WIFI6-Touch-LCD-7B.pdf` 逐网络名核对（一手）：
 *     MCLK  NLGPIO13 → NLI2S0MCLK
 *     SCLK  NLGPIO12 → NLI2S0SCLK
 *     LRCK  NLGPIO10 → NLI2S0LRCK
 *     DIN   NLGPIO9  → NLI2S0DSDIN    （P4 → codec，播放）
 *     DOUT  NLGPIO11 → NLI2S0ASDOUT   （ES7210 → P4，录音）
 *     PA    NLGPIO53 → NLPA0CTRL      （经 R125 0R，高电平有效）
 *   与微雪 wiki 一致；**全图无 I2S1** ⇒ 板上只有这一条 I2S 总线。
 *
 * ★ 麦克风是 TDM 4 声道（ES7210 的 SDOUT1/TDMOUT 经 R114 51R 接到 I2S0_DSDIN），
 *   **不是立体声**。按 stereo 配会只读到前两路。
 *
 * ES8311 / ES7210 的 CDATA/CCLK 挂 BOARD_I2C_*（与触摸同一总线）。
 * 地址未从原理图确认，**以 i2c scan 为准**（预期 ES8311=0x18 / ES7210=0x40）。
 */
#define BOARD_I2S_MCLK_GPIO     13
#define BOARD_I2S_SCLK_GPIO     12
#define BOARD_I2S_LRCK_GPIO     10
#define BOARD_I2S_DIN_GPIO       9
#define BOARD_I2S_DOUT_GPIO     11
#define BOARD_PA_CTRL_GPIO      53
#define BOARD_I2S_PORT_NUM       0      /* 板上只有 I2S0 */
#define BOARD_AUDIO_SAMPLE_RATE  48000  /* 内部统一 PCM 采样率 */
#define BOARD_AUDIO_MIC_CHANNELS 4      /* ES7210 TDM，最多 4 路 */

/* ---- TF 卡：SD1 卡座，4-bit ----
 *
 * ★ 同一份原理图核对：CLK=43 / CMD=44 / D0=39 / D1=40 / D2=41 / D3=42
 * ★ **与 ESP32-C6 的 SDIO 完全不共用**（C6 是 CLK18 / CMD19 / D0–D3 14–17 / CHIP_PU54）
 *   ⇒ 存储与网络互不耦合，两者初始化顺序无约束。
 * 卡座第 9 脚是插卡检测（CD），GPIO 号尚未确认，暂不定义。
 */
#define BOARD_SD_CLK_GPIO       43
#define BOARD_SD_CMD_GPIO       44
#define BOARD_SD_D0_GPIO        39
#define BOARD_SD_D1_GPIO        40
#define BOARD_SD_D2_GPIO        41
#define BOARD_SD_D3_GPIO        42
#define BOARD_SD_MOUNT_POINT    "/sdcard"
/* ★ SD 卡电源开关（原理图 MicroSD Card 段）：GPIO45 → R24 → Q1(AO3401 P-MOS) 栅极，
 *   源极 ESP_3V3、漏极 SD1_VDD。P-MOS 低电平导通 ⇒ 拉高=断电、拉低=上电。
 *   R29(10K) 是下拉，所以上电默认导通；但冷启动需要**主动断电复位**才稳。 */
#define BOARD_SD_POWER_GPIO     45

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

/* ---------------- 音频（ES8311 放音） ----------------
 * 参数语义取自**出厂固件**（在本板放过歌）+ 微雪 BSP；字段名按 esp_codec_dev v2.0。
 * 详见 docs/ARCHITECTURE.md §9.4 / §9.5。
 */

/** @brief 初始化 I2S(全双工) + ES8311 放音通路（幂等） */
esp_err_t board_audio_init(void);

/** @brief 取 codec 句柄（esp_audio_render 的 out_writer 用） */
esp_codec_dev_handle_t board_audio_speaker(void);

/** @brief 直接写 PCM（16bit / mono / 48kHz）。返回实际写入字节数 */
size_t board_audio_write(const void *pcm, size_t bytes);

/** 注册 PCM 旁路（写出之前会回调一次，用于频谱/电平表）。传 NULL 取消。 */
void board_audio_set_tap(void (*fn)(const int16_t *pcm, int frames));

/** @brief 音量 0–100 */
void board_audio_set_volume(uint8_t vol_0_100);
/* ★ 读当前音量（0-100）。设置页与播放器共用这一个值，避免两边各存一份导致不同步。 */
uint8_t board_audio_get_volume(void);

/**
 * @brief 按新的采样率重开 codec 与 I2S 时钟
 * @note  WAV 内容是 44.1kHz，而系统默认 48kHz。**不自己写重采样**，
 *        改用"切流时按源采样率重开"（出厂固件同样做法）。声道固定 mono / 16bit。
 */
esp_err_t board_audio_set_fs(uint32_t rate);

/* ---------------- TF 卡 ---------------- */

/** @brief 挂载 TF 卡到 /sdcard（幂等；不支持热插拔） */
esp_err_t board_sd_mount(void);
/* 首次挂载专用：跳过 power cycle（冷启动时卡正在自检，断电会打断它）。
 * 失败就退回 board_sd_mount() 的完整路径。2026-12-10 冷启动实测后加。 */
esp_err_t board_sd_mount_quick(void);

/** 异步挂载（立即返回，后台等 800ms 再连试 3 次）。启动时用这个，不要用同步版。 */
esp_err_t board_sd_mount_async(void);

/** @brief 卡是否已挂载 */
bool board_sd_mounted(void);

/** @brief 卸载 TF 卡（热插拔用）。已卸载时返回 ESP_OK */
esp_err_t board_sd_unmount(void);

/**
 * @brief 启动热插拔轮询任务（约 1.5 秒周期）
 * @note  ★ 这块板的卡座**没有可用的硬件卡检测**：第 2 脚 CD/D3 在 4-bit 模式下是 D3，
 *        第 9 脚 CD 直接接地。所以只能软件轮询（CMD13 探活），拔插后约 1.5~3 秒生效。
 */
esp_err_t board_sd_hotplug_start(void);

/* ---------------- WAV（极简 PCM 头解析） ---------------- */
typedef struct {
    uint32_t rate;
    uint16_t ch;
    uint16_t bits;
    long     data_off;
    uint32_t data_len;
} board_wav_info_t;

/** @brief 从已打开的 FILE 读 RIFF 头，定位 data chunk。返回 false 表示不是可识别的 PCM WAV */
bool board_wav_read_info(FILE *f, board_wav_info_t *w);

/* ---------------- 初始化（设备注册表） ---------------- */

/**
 * @brief 按依赖顺序初始化全部板级设备（表在 board_devices.c）
 *
 * 语义与旧的 ESP_ERROR_CHECK 链不同：
 *   - **关键设备**（display / lvgl）失败 → 立即停止并返回错误，调用方应重启；
 *   - **可选设备**（touch / backlight）失败 → 只打警告、降级继续启动。
 * 每项都会打印耗时，方便看是哪一步拖慢了启动。
 *
 * @return ESP_OK 表示关键设备都起来了；否则返回第一个关键设备的错误码
 */
esp_err_t board_init_all(void);

/**
 * @brief 查某个设备这次是否初始化成功（名字与注册表里的 name 一致）
 * @note  用途：触摸坏了时界面可以提示"触摸不可用"，而不是默默没反应
 */
bool board_device_ok(const char *name);

/* ---------------- 单独初始化（多用于诊断/测试，产品启动走 board_init_all） ---------------- */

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
uint8_t   board_backlight_get(void);   /* 当前背光 0–100（写时记录，单一数据源） */
esp_err_t board_backlight_on(void);
esp_err_t board_backlight_default(void);  /* 开机默认 80%（board_devices 启动时调用） */
esp_err_t board_backlight_off(void);

/**
 * @brief 初始化 I2C 总线（幂等；**唯一**创建总线的地方）
 * @note  触摸、音频 codec、ADC、摄像头 SCCB、外部 I2C 口都挂在这条线上，
 *        所以任何设备初始化前都应先确保总线已起。
 */
esp_err_t board_i2c_init(void);

/**
 * @brief 取 I2C 总线句柄（供音频 codec 等复用同一条总线）
 * @note  返回 NULL 表示总线还没初始化；调用方应自己决定是否先 board_i2c_init()
 */
i2c_master_bus_handle_t board_i2c_bus(void);

/** @brief 取 LVGL display 指针 */
lv_display_t *board_display(void);

/** DSI panel 句柄（诊断用：可直接读 3 个 framebuffer） */
esp_lcd_panel_handle_t board_display_panel(void);

/* ---------------- 开发期诊断（默认关闭，见 CONFIG_BOARD_DIAG_ENABLE） ----------------
 * 搬到 board_diag.c（原在 main.c 里约 103 行）。关闭时以下三个都是空函数，
 * 调用处不需要 #ifdef。打开方式：
 *   idf.py menuconfig → Component config → p4_desktop board → 开发期诊断
 */
void board_diag_start(void);                              /**< 起 FPS 统计 + 触摸坐标探针任务 */
void board_diag_color_flash(uint32_t hex, uint32_t ms);   /**< 全屏纯色（查时序/颜色） */
void board_diag_stress_boxes(void);
void board_diag_fullscreen_load(void);   /**< 全屏重绘压力（测全屏一帧代价） */                       /**< 8 方块来回移动（测压力帧数） */

/**
 * @brief 临时 WAV 播放界面：3 首 + STOP，点选完整播放
 * @note  开发用，随时可删。`CONFIG_BOARD_DIAG_WAV_PLAYER` 关闭时为空实现。
 *        必须在 aidogui_init() 之后调用（要往已有界面上叠面板）。
 */
esp_err_t board_diag_player_init(void);

/** 点播第 idx 首（0 起）。用于开机自动播放，省去手点按钮。 */
void board_diag_player_play(int idx);

/** 播放键当开关：在放就停，停着就从当前那首继续 */
void board_diag_player_toggle(void);
/** 上一首 / 下一首（SD 里的曲目循环） */
void board_diag_player_prev(void);
void board_diag_player_next(void);

/** 只起音频任务、不建播放器按钮 UI（自绘界面时用） */
esp_err_t board_diag_player_start_audio(int idx);

/* 当前是否正在播放（给 UI 显示 ▶/⏸ 用） */
bool board_diag_player_is_playing(void);

/**
 * @brief 取当前播放位置与总长（毫秒），给进度条用
 * @param cur_ms   [out] 已播毫秒（停止后保留最后位置）
 * @param total_ms [out] 本首总长
 * @return false = 还没载入过曲目（两个出参都不动），调用方不要拿它们画进度
 * @note   ★ 真实值的唯一来源：`done 字节 / 字节每秒`，不是"每帧自增"——
 *         卡顿/重试会让实际位置落在读数后面，自增式进度会越来越超前。
 */
bool board_diag_player_progress(uint32_t *cur_ms, uint32_t *total_ms);

/** @brief 曲目数（懒扫描：第一次调用会扫 /sdcard/music；SD 未挂载返回 0） */
int board_diag_player_track_count(void);

/**
 * @brief 取第 idx 首的名字（不含扩展名）
 * @return false = 越界或还没扫到
 */
bool board_diag_player_track_name(int idx, char *out, size_t cap);

/** 曲目附加信息（扫描时从 WAV 头解析 + 文件大小；rate/bits/ch/dur_ms 解析失败为 0） */
typedef struct {
    uint32_t dur_ms;
    uint32_t size_kb;
    uint16_t rate;
    uint8_t  bits;
    uint8_t  ch;
} board_track_meta_t;

/**
 * @brief 取第 idx 首曲目的 WAV 元信息（只读已扫描好的内存表，不碰 SD，可在 LVGL 定时器里调）
 * @return false = 还没扫描 / 越界
 */
bool board_diag_player_track_meta(int idx, board_track_meta_t *out);

/**
 * @brief 取"当前曲目"信息（给播放页显示歌名：点播 / 上一首 / 下一首 都跟着变）
 * @param name      [out] 歌名（不含 .wav 扩展名，UTF-8），可为 NULL
 * @param name_cap  缓冲大小
 * @param idx       [out] 当前曲目号（0 起），可为 NULL
 * @param total     [out] 曲目总数，可为 NULL
 * @return false = 曲目表还没扫好（还没播放过 / 没插卡 / 没歌）
 * @note  只读内存快照，不触发扫描；可在 LVGL 定时器里轮询调用。
 */
bool board_diag_player_current_track(char *name, size_t name_cap, int *idx, int *total);

#ifdef __cplusplus
}
#endif
