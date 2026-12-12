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

#include "esp_timer.h"
#include <stdlib.h>     /* calloc */
#include <string.h>     /* strcmp */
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
/* ★ 2026-12-12 21:3x：帧间隔统计。静止时 LVGL 休眠（0fps 正常），
 *   只有交互（滚动/打字）时才连续刷新。要判断"卡不卡"，必须看**有刷新时的间隔**。 */
static volatile uint32_t s_last_refr_ms = 0;   /* 上一帧的 lv_tick */
static volatile uint32_t s_gap_sum_ms  = 0;   /* 本统计周期内帧间隔累计 */
static volatile uint32_t s_gap_cnt     = 0;   /* 间隔样本数 */
static volatile uint32_t s_gap_max_ms  = 0;   /* 最大帧间隔（卡顿尖峰） */

static void refr_ready_cb(lv_event_t *e)
{
    (void)e;
    const uint32_t now = lv_tick_get();
    if (s_last_refr_ms != 0) {
        const uint32_t gap = now - s_last_refr_ms;
        s_gap_sum_ms += gap;
        s_gap_cnt++;
        if (gap > s_gap_max_ms) { s_gap_max_ms = gap; }
    }
    s_last_refr_ms = now;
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
    s_last_refr_ms = lv_tick_get();
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(2000));
        const uint32_t n        = s_frames;
        const uint32_t gap_sum  = s_gap_sum_ms;
        const uint32_t gap_cnt  = s_gap_cnt;
        const uint32_t gap_max  = s_gap_max_ms;
        const uint32_t idle_ms  = lv_tick_get() - s_last_refr_ms;
        s_frames = 0; s_gap_sum_ms = 0; s_gap_cnt = 0; s_gap_max_ms = 0;

        if (n == 0) {
            ESP_LOGI("fps", "IDLE (no refresh for %u ms) - normal when static", (unsigned)idle_ms);
        } else if (gap_cnt > 0) {
            /* 瞬时 fps 用帧间隔算：滑动/打字时连续刷新，这个数才反映流畅度 */
            const uint32_t avg_gap = gap_sum / gap_cnt;
            ESP_LOGI("fps", "%u frames/2s | instant=%u fps (avg gap %u ms, max gap %u ms | worst=%u fps)",
                     (unsigned)n,
                     avg_gap ? (1000 / avg_gap) : 0,
                     (unsigned)avg_gap, (unsigned)gap_max,
                     gap_max ? (1000 / gap_max) : 0);
        }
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

    board_wav_info_t w = {0};
    if (!board_wav_read_info(f, &w)) {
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

/* ---------------- 故意崩溃一次：验证 core dump 能落盘并解出来 ----------------
 * 只崩一次：第二次启动看到复位原因是 PANIC 就跳过，避免"开机→崩→重启"死循环。 */
#if CONFIG_BOARD_DIAG_CRASH_TEST
#include <stdlib.h>

static void crash_test_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(8000));

    if (esp_reset_reason() == ESP_RST_PANIC) {
        ESP_LOGW(TAG, "上次已经崩过一次（core dump 应已落盘），本次跳过");
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGE(TAG, "=== 故意崩溃：验证 core dump ===");
    ESP_LOGE(TAG, "崩溃后可执行： idf.py coredump-info -p COM7");
    abort();
}
#endif /* CONFIG_BOARD_DIAG_CRASH_TEST */

/* ---------------- 渲染单帧耗时计（PPA 开/关都要靠它判断） ----------------
 * LVGL 9 把 RENDER_START / RENDER_READY 发给 **display**（lv_display_send_event），
 * 所以回调挂在 display 上，不是 screen。
 * 统计的是"一帧从开始绘制到 flush 完成"的墙钟时间 —— 这才是用户能感知的那一段。 */
static int64_t  s_rp_t0;
static uint32_t s_rp_frames;
static uint32_t s_rp_sum_us;
static uint32_t s_rp_max_us;
static int64_t  s_rp_next_report;

static void render_perf_cb(lv_event_t *e)
{
    const lv_event_code_t code = lv_event_get_code(e);

    if (code == LV_EVENT_RENDER_START) {
        s_rp_t0 = esp_timer_get_time();
        return;
    }
    if (code != LV_EVENT_RENDER_READY) {
        return;
    }

    if (s_rp_t0 > 0) {
        const uint32_t dt = (uint32_t)(esp_timer_get_time() - s_rp_t0);
        s_rp_sum_us += dt;
        s_rp_frames++;
        if (dt > s_rp_max_us) {
            s_rp_max_us = dt;
        }
        s_rp_t0 = 0;
    }

    const int64_t now = esp_timer_get_time();
    if (s_rp_next_report == 0) {
        s_rp_next_report = now + 1000000;
    }
    if (now >= s_rp_next_report) {
        if (s_rp_frames > 0) {
            ESP_LOGI(TAG, "render: avg %5.2f ms  max %5.2f ms  %3u fps",
                     (double)s_rp_sum_us / 1000.0 / (double)s_rp_frames,
                     (double)s_rp_max_us / 1000.0, (unsigned)s_rp_frames);
        }
        s_rp_frames = 0;
        s_rp_sum_us = 0;
        s_rp_max_us = 0;
        s_rp_next_report = now + 1000000;
    }
}

/* ---------------- CPU 占用统计（PPA 的价值要看这个，不是墙钟） ----------------
 * PPA 是 DMA 引擎：渲染任务在等 DMA 时，墙钟不变但 CPU 时间是空出来的。
 * 所以要量的是"每个任务真正吃掉的 CPU 微秒"，用 FreeRTOS 的运行时间计数器算。
 * 前提：CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS + USE_TRACE_FACILITY（本工程已开）。 */
static void cpu_stat_task(void *arg)
{
    (void)arg;
    const UBaseType_t nmax = 40;
    TaskStatus_t *ts = calloc(nmax, sizeof(TaskStatus_t));
    if (ts == NULL) {
        ESP_LOGE(TAG, "cpu_stat: no mem");
        vTaskDelete(NULL);
        return;
    }

    uint32_t prev_total = 0;
    uint32_t prev_lvgl = 0;
    int64_t  prev_t = esp_timer_get_time();

    vTaskDelay(pdMS_TO_TICKS(3000));

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(2000));

        uint32_t total = 0;
        const UBaseType_t n = uxTaskGetSystemState(ts, nmax, &total);
        uint32_t lvgl_now = 0;
        for (UBaseType_t i = 0; i < n; i++) {
            if (ts[i].pcTaskName != NULL && strcmp(ts[i].pcTaskName, "lvgl") == 0) {
                lvgl_now = ts[i].ulRunTimeCounter;
                break;
            }
        }

        const int64_t now = esp_timer_get_time();
        const uint32_t elapsed = (uint32_t)(now - prev_t);
        if (elapsed > 0 && prev_total != 0) {
            /* lvgl 任务固定在一个核上：它的 runtime/墙钟 × 核数 = 占"一整核"的百分比 */
            const double lvgl_core = (double)(uint32_t)(lvgl_now - prev_lvgl) * 100.0
                                     / (double)elapsed * (double)portNUM_PROCESSORS;
            ESP_LOGI(TAG, "cpu: lvgl %5.1f%% of one core   (%u tasks, %u us window)",
                     lvgl_core, (unsigned)n, (unsigned)elapsed);
        }
        prev_total = total;
        prev_lvgl  = lvgl_now;
        prev_t     = now;
    }
}

void board_diag_start(void)
{
    /* ★04:8x **默认不建 touchprobe / cpustat**：触摸坐标每动一下打一次 ESP_LOGI，
     *   手指滚动时串口(115200)被坐标日志刷屏阻塞 ⇒ 界面明显顿(用户"感觉没40-50帧"真因之一)。
     *   cpustat 同样每2秒刷日志。只保留 fps(每2秒1条, 轻)。要调触摸坐标/CPU 时临时开下面两行。 */
    /* xTaskCreate(touch_probe_task, "touchprobe", 4096, NULL, 2, NULL); */
    xTaskCreate(fps_task, "fps", 3072, NULL, 1, NULL);

    /* xTaskCreate(cpu_stat_task, "cpustat", 4096, NULL, 1, NULL); */


    /* 渲染耗时计：挂到 display 上（LVGL 9 把这两个事件发给 display） */
    if (ui_lock()) {
        lv_display_t *disp = lv_display_get_default();
        if (disp != NULL) {
            lv_display_add_event_cb(disp, render_perf_cb, LV_EVENT_RENDER_START, NULL);
            lv_display_add_event_cb(disp, render_perf_cb, LV_EVENT_RENDER_READY, NULL);
        }
        ui_unlock();
    }
    ESP_LOGI(TAG, "diagnostics ON (fps + touch probe + render perf)");

#if CONFIG_BOARD_DIAG_CRASH_TEST
    xTaskCreate(crash_test_task, "crashtest", 4096, NULL, 2, NULL);
#endif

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

#if CONFIG_BOARD_DIAG_WAV_PLAYER && CONFIG_BOARD_DIAG_WAV_PLAYER_UI
    /* 临时播放界面（3 首 + STOP）。
     * ★ 2026-12-07 起默认不建：我们自己有播放页，这套按钮会压在新页面之上（实测整屏叠两层）。
     *   需要它时（没有自己的界面）打开 BOARD_DIAG_WAV_PLAYER_UI。 */
    board_diag_player_init();
#endif

#if CONFIG_BOARD_DIAG_FULLSCREEN_LOAD
    vTaskDelay(pdMS_TO_TICKS(300));
    board_diag_fullscreen_load();
#endif
}

#if CONFIG_BOARD_DIAG_FULLSCREEN_LOAD
/* 全屏重绘负载：一块 100% 大小、30% 不透明度的矩形缓慢移动。
 * 每帧都会让整屏失效 ⇒ 测出"全屏一帧"的真实代价，用来推算局部刷新的收益。 */
void board_diag_fullscreen_load(void)
{
    if (!ui_lock()) {
        return;
    }
    lv_obj_t *scr = lv_screen_active();
    lv_obj_t *b = lv_obj_create(scr);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(b, lv_color_hsv_to_rgb(200, 60, 40), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_30, 0);       /* 半透明 ⇒ 走混合路径 */
    lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_IGNORE_LAYOUT);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, b);
    lv_anim_set_values(&a, 0, 8);
    lv_anim_set_duration(&a, 120);
    lv_anim_set_playback_duration(&a, 120);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_exec_cb(&a, (lv_anim_exec_xcb_t)lv_obj_set_y);
    lv_anim_start(&a);
    ui_unlock();
    ESP_LOGI(TAG, "fullscreen load ON (100%% area, opa 30%%, whole-screen redraw)");
}
#endif
#else /* !CONFIG_BOARD_DIAG_ENABLE —— 三个 API 退化为空，调用方不用 #ifdef */

void board_diag_start(void) {}
void board_diag_color_flash(uint32_t hex, uint32_t ms) { (void)hex; (void)ms; }



void board_diag_stress_boxes(void) {}
void board_diag_fullscreen_load(void) {}

#endif
