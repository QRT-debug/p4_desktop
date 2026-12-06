/*
 * board_diag.c — 板级开发期诊断（默认关闭）
 *
 * 这些代码 2026-12-07 之前堆在 main/main.c 里（约 103 行），占入口文件 39%。
 * 它们只在"查时序 / 查帧数 / 查触摸坐标"时有用，日常运行只会刷日志，
 * 所以搬到板级、用一个 Kconfig 开关控制：
 *
 *     menuconfig → Component config → p4_desktop board → 开发期诊断
 *     对应宏：CONFIG_BOARD_DIAG_ENABLE
 *
 * 关闭时三个 API 都退化为空函数，调用方不需要 #ifdef。
 */
#include "board.h"
#include "sdkconfig.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#if CONFIG_BOARD_DIAG_ENABLE

static const char *TAG = "diag";

static inline bool ui_lock(void)   { return esp_lv_adapter_lock(-1) == ESP_OK; }
static inline void ui_unlock(void) { esp_lv_adapter_unlock(); }

/* ---------------- 三色快检（早期验证 MIPI 时序用） ---------------- */
void board_diag_color_flash(uint32_t hex, uint32_t ms)
{
    if (ui_lock()) {
        lv_obj_t *scr = lv_screen_active();
        lv_obj_clean(scr);
        lv_obj_set_style_bg_color(scr, lv_color_hex(hex), 0);
        lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
        ui_unlock();
    }
    vTaskDelay(pdMS_TO_TICKS(ms));
}

/* ---------------- 触摸坐标探针 ----------------
 * 目的：确认右边缘拖动时上报的坐标是否连续、能否到达 1023。
 * 只打印变化点，避免刷屏。 */
static void touch_probe_task(void *arg)
{
    (void)arg;
    lv_indev_t *indev = NULL;
    while ((indev = lv_indev_get_next(NULL)) == NULL) {
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    ESP_LOGI(TAG, "touch probe ready");
    int lastx = -9999, lasty = -9999;

    while (1) {
        int x = -1, y = -1, pressed = 0;
        if (ui_lock()) {
            if (lv_indev_get_state(indev) == LV_INDEV_STATE_PRESSED) {
                lv_point_t p;
                lv_indev_get_point(indev, &p);
                x = (int)p.x;
                y = (int)p.y;
                pressed = 1;
            }
            ui_unlock();
        }
        if (pressed && (x != lastx || y != lasty)) {
            ESP_LOGI("touchprobe", "x=%d y=%d", x, y);
            lastx = x;
            lasty = y;
        } else if (!pressed && lastx != -9999) {
            ESP_LOGI("touchprobe", "released");
            lastx = -9999;
            lasty = -9999;
        }
        vTaskDelay(pdMS_TO_TICKS(30));
    }
}

/* ---------------- FPS 统计 ----------------
 * 不用 lv_refr_get_fps_avg()——那是内部头，9.6 已废弃且 -Werror=cpp 会拦。
 * 改用公开事件：display 每次刷新完成发 LV_EVENT_REFR_READY，自己计数。 */
static volatile uint32_t s_frames = 0;

static void refr_ready_cb(lv_event_t *e)
{
    (void)e;
    s_frames++;
}

static void fps_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(2500));    /* 等首屏画完 */
    lv_display_t *disp = lv_display_get_default();
    if (disp) {
        lv_display_add_event_cb(disp, refr_ready_cb, LV_EVENT_REFR_READY, NULL);
    }
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(2000));
        uint32_t n = s_frames;
        s_frames = 0;
        ESP_LOGI("fps", "avg=%u fps", (unsigned)(n / 2));
    }
}

/* ---------------- 动画压力测试 ----------------
 * 8 个方块来回移动，叠在生成界面之上，用来对比"静止 65fps"与"持续重绘"的帧数。 */
void board_diag_stress_boxes(void)
{
    if (!ui_lock()) {
        return;
    }
    lv_obj_t *scr = lv_screen_active();
    for (int i = 0; i < 8; i++) {
        lv_obj_t *b = lv_obj_create(scr);
        lv_obj_remove_style_all(b);
        lv_obj_set_size(b, 46, 46);
        lv_obj_set_style_bg_color(b, lv_color_hsv_to_rgb(i * 45, 85, 95), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_60, 0);
        lv_obj_set_style_radius(b, 8, 0);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(b, LV_OBJ_FLAG_IGNORE_LAYOUT);
        lv_obj_set_y(b, 60 + i * 62);

        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, b);
        lv_anim_set_values(&a, 20, 900);
        lv_anim_set_duration(&a, 1400 + i * 160);
        lv_anim_set_playback_duration(&a, 1400 + i * 160);
        lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
        lv_anim_set_exec_cb(&a, (lv_anim_exec_xcb_t)lv_obj_set_x);
        lv_anim_start(&a);
    }
    ui_unlock();
    ESP_LOGI(TAG, "stress boxes: 8 moving objects");
}

/* ---------------- 音频测试音 ----------------
 * 只验证音频链路能否出声：I2S 引脚方向、ES8311 地址、PA 使能、喇叭接线。
 * 1kHz 正弦 + 20ms 淡入淡出（直接切信号会有"啪"的一声，那是直流跳变，不是音质问题）。 */
#if CONFIG_BOARD_DIAG_AUDIO_TONE
#include <math.h>

static void audio_tone_task(void *arg)
{
    (void)arg;

    if (board_audio_init() != ESP_OK) {
        ESP_LOGE(TAG, "audio init failed —— 无法播测试音");
        return;
    }

    const int fs       = BOARD_AUDIO_SAMPLE_RATE;
    const int freq     = 1000;
    const int total_ms = 800;
    const int total    = fs * total_ms / 1000;
    const int chunk    = fs / 50;                   /* 20 ms 一块 */
    const int fade     = fs / 50;                   /* 20 ms 淡入/淡出 */
    const float amp    = 8000.0f;

    int16_t buf[chunk];
    board_audio_set_volume(70);

    for (int n = 0; n < total; n += chunk) {
        for (int i = 0; i < chunk; i++) {
            int t = n + i;
            float env = 1.0f;
            if (t < fade) {
                env = (float)t / fade;
            } else if (t > total - fade) {
                env = (float)(total - t) / fade;
            }
            buf[i] = (int16_t)(amp * env * sinf(2.0f * (float)M_PI * freq * t / fs));
        }
        if (board_audio_write(buf, sizeof(buf)) != sizeof(buf)) {
            ESP_LOGE(TAG, "write failed at %d ms", n * 1000 / fs);
            break;
        }
    }

    ESP_LOGI(TAG, "tone done (1kHz %dms @ %dHz mono)", total_ms, fs);
    vTaskDelete(NULL);
}
#endif /* CONFIG_BOARD_DIAG_AUDIO_TONE */

/* ---------------- WAV 试播（验证 SD + 文件 IO + 音频 全链路） ----------------
 * 卡上的 WAV 是 PCM / mono / 44100 / 16bit（2026-12-07 实读三首文件头）。
 * 不做解码、不做重采样：按文件的采样率重开 codec（board_audio_set_fs）。 */
#if CONFIG_BOARD_DIAG_WAV_TEST
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint32_t rate;
    uint16_t ch;
    uint16_t bits;
    long     data_off;
    uint32_t data_len;
} wav_info_t;

static bool wav_read_info(FILE *f, wav_info_t *w)
{
    uint8_t hdr[12];
    if (fread(hdr, 1, sizeof(hdr), f) != sizeof(hdr) ||
        memcmp(hdr, "RIFF", 4) != 0 || memcmp(hdr + 8, "WAVE", 4) != 0) {
        return false;
    }
    bool have_fmt = false;
    for (;;) {
        uint8_t ck[8];
        if (fread(ck, 1, sizeof(ck), f) != sizeof(ck)) {
            return false;
        }
        const uint32_t sz = (uint32_t)ck[4] | ((uint32_t)ck[5] << 8) |
                            ((uint32_t)ck[6] << 16) | ((uint32_t)ck[7] << 24);
        if (memcmp(ck, "fmt ", 4) == 0) {
            uint8_t b[16];
            if (sz < 16 || fread(b, 1, sizeof(b), f) != sizeof(b)) {
                return false;
            }
            w->ch   = (uint16_t)(b[2] | (b[3] << 8));
            w->rate = (uint32_t)b[4] | ((uint32_t)b[5] << 8) |
                      ((uint32_t)b[6] << 16) | ((uint32_t)b[7] << 24);
            w->bits = (uint16_t)(b[14] | (b[15] << 8));
            have_fmt = true;
            if (sz > 16) {
                fseek(f, (long)(sz - 16), SEEK_CUR);
            }
        } else if (memcmp(ck, "data", 4) == 0) {
            w->data_off = ftell(f);
            w->data_len = sz;
            return have_fmt;
        } else {
            fseek(f, (long)(sz + (sz & 1)), SEEK_CUR);   /* chunk 2 字节对齐 */
        }
    }
}

/* 播放一次（同步，会阻塞到播完或出错）。触摸任务与自动播都调它。 */
static void diag_play_wav(void)
{

    if (board_sd_mount() != ESP_OK) {
        ESP_LOGE(TAG, "SD 未挂载，跳过 WAV 试播");
        return;
    }

    const char *path = CONFIG_BOARD_DIAG_WAV_PATH;
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        ESP_LOGE(TAG, "打不开 %s", path);
        return;
    }

    wav_info_t w = {0};
    if (!wav_read_info(f, &w)) {
        ESP_LOGE(TAG, "%s 不是可识别的 WAV", path);
        fclose(f);
        return;
    }
    ESP_LOGI(TAG, "wav: %u Hz / %u ch / %u bit / %u bytes (~%.1f s)",
             (unsigned)w.rate, w.ch, w.bits, (unsigned)w.data_len,
             (double)w.data_len / (double)(w.rate * 2u * (w.ch ? w.ch : 1)));

    if (w.ch != 1 || w.bits != 16) {
        ESP_LOGE(TAG, "只支持 mono/16bit（现在是 %u ch / %u bit）—— 不做静默降级",
                 w.ch, w.bits);
        fclose(f);
        return;
    }

    if (board_audio_set_fs(w.rate) != ESP_OK) {
        ESP_LOGE(TAG, "按源采样率重开 codec 失败");
        fclose(f);
        return;
    }

    fseek(f, w.data_off, SEEK_SET);
    const uint32_t bytes_per_sec = w.rate * 2u;
    const uint32_t limit = bytes_per_sec * (uint32_t)CONFIG_BOARD_DIAG_WAV_SECONDS;
    const uint32_t total = (w.data_len < limit) ? w.data_len : limit;

    const size_t chunk = bytes_per_sec / 50u;            /* 20 ms */
    int16_t *buf = malloc(chunk);
    if (buf == NULL) {
        ESP_LOGE(TAG, "内存不够");
        fclose(f);
        return;
    }

    uint32_t done = 0;
    while (done < total) {
        const size_t n = fread(buf, 1, chunk, f);
        if (n == 0) {
            break;
        }
        if (board_audio_write(buf, n) != n) {
            ESP_LOGE(TAG, "write 失败 @ %u ms", (unsigned)(done * 1000u / bytes_per_sec));
            break;
        }
        done += n;
    }

    free(buf);
    fclose(f);
    ESP_LOGI(TAG, "wav test done: 播了 %.1f s", (double)done / bytes_per_sec);
}

/* ---- 手动触发：触摸屏幕任意位置播一次（默认方式，开机不再自响） ----
 * 为什么用触摸而不是按键：GT911 已经验证可用，不需要再确认某个按键的 GPIO。
 * 播完才能再触发（s_busy 保护），否则连点会叠着放。 */
static volatile bool s_wav_busy = false;

static void wav_touch_task(void *arg)
{
    (void)arg;

    lv_indev_t *indev = NULL;
    while ((indev = lv_indev_get_next(NULL)) == NULL) {
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    ESP_LOGI(TAG, "WAV 已就绪：触摸屏幕任意位置播放一次（%s）", CONFIG_BOARD_DIAG_WAV_PATH);

    bool was_pressed = false;
    while (1) {
        bool pressed = false;
        if (ui_lock()) {
            pressed = (lv_indev_get_state(indev) == LV_INDEV_STATE_PRESSED);
            ui_unlock();
        }
        if (pressed && !was_pressed && !s_wav_busy) {
            s_wav_busy = true;
            ESP_LOGI(TAG, "触摸触发播放");
            diag_play_wav();                 /* 同步：播完才返回 */
            s_wav_busy = false;
            ESP_LOGI(TAG, "播放结束，可再次触摸");
        }
        was_pressed = pressed;
        vTaskDelay(pdMS_TO_TICKS(30));
    }
}

#if CONFIG_BOARD_DIAG_WAV_AUTOPLAY
static void wav_autoplay_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(500));
    s_wav_busy = true;
    diag_play_wav();
    s_wav_busy = false;
    vTaskDelete(NULL);
}
#endif
#endif /* CONFIG_BOARD_DIAG_WAV_TEST */

void board_diag_start(void)
{
    xTaskCreate(touch_probe_task, "touchprobe", 4096, NULL, 2, NULL);
    xTaskCreate(fps_task, "fps", 3072, NULL, 1, NULL);
    ESP_LOGI(TAG, "diagnostics ON (fps + touch probe)");

#if CONFIG_BOARD_DIAG_STRESS_BOXES
    vTaskDelay(pdMS_TO_TICKS(300));     /* 让首屏先画出来 */
    board_diag_stress_boxes();
#endif

#if CONFIG_BOARD_DIAG_AUDIO_TONE
    /* 放独立任务：写 I2S 会阻塞，不能挡住启动 */
    xTaskCreate(audio_tone_task, "tone", 4096, NULL, 2, NULL);
#endif

#if CONFIG_BOARD_DIAG_WAV_TEST
    /* 默认：触摸触发，不自响 */
    xTaskCreate(wav_touch_task, "wavtouch", 6144, NULL, 2, NULL);
#if CONFIG_BOARD_DIAG_WAV_AUTOPLAY
    xTaskCreate(wav_autoplay_task, "wavauto", 6144, NULL, 2, NULL);
#endif
#endif
}

#else /* !CONFIG_BOARD_DIAG_ENABLE —— 三个 API 退化为空，调用方不用 #ifdef */

void board_diag_start(void) {}
void board_diag_color_flash(uint32_t hex, uint32_t ms) { (void)hex; (void)ms; }
void board_diag_stress_boxes(void) {}

#endif
