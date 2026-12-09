/*
 * board_diag_player.c — 临时 WAV 播放界面（开发用，随时可删）
 *
 * 为什么要它：调试音频时"开机响一声/点一下播 10 秒"不够用，
 * 需要能**选曲、完整播放、能停**。所以做了一个最小的覆盖面板：
 *
 *   [1 Inferno] [2 REMEMBER] [3 TheDOGS] [STOP]
 *                状态贴在屏幕顶部
 *
 * ★ 界面文字**只用 ASCII**：生成的字体只含画布上出现过的字，
 *   这里写中文会渲染成方块（这是本项目最硬的约束之一）。
 * ★ 播放放在独立任务里：写 I2S 会阻塞，绝不能占着 LVGL 的线程。
 * ★ 播放期间禁止叠放：切歌/停止先置 stop，当前流退出后任务再起新的。
 *
 * 开关：CONFIG_BOARD_DIAG_WAV_PLAYER（menuconfig → p4_desktop board → 诊断）
 */
#include "board.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <stdio.h>
#include <stdlib.h>

#if CONFIG_BOARD_DIAG_WAV_PLAYER

static const char *TAG = "wavui";

typedef struct {
    const char *path;
    const char *label;
} track_t;

/* 曲目表：加歌就加一行（文件名必须 ASCII，中文名会显示成方块） */
static const track_t s_tracks[] = {
    { "/sdcard/music/Inferno.wav",                        "1 Inferno"  },
    { "/sdcard/music/SawanoHiroyuki[nZk] - REMEMBER.wav",  "2 REMEMBER" },
    { "/sdcard/music/TheDOGS.wav",                        "3 TheDOGS"  },
};
#define TRACK_N   ((int)(sizeof(s_tracks) / sizeof(s_tracks[0])))
#define BTN_STOP  (TRACK_N)

static volatile int  s_req     = -1;     /* 待播放曲目号，-1 = 空闲 */
static volatile bool s_stop    = false;  /* 请求停止当前播放 */
static volatile bool s_playing = false;  /* 正在播（用于状态显示） */
/* ★ 进度真值：由"已写进 I2S 的字节数 / 字节每秒"算出，每 20ms 更新一次。
 *   单写者在播流任务里，读端（LVGL 定时器）只读两个 uint32 ⇒ 无需加锁。 */
static volatile uint32_t s_cur_ms   = 0;
static volatile uint32_t s_total_ms = 0;
static int s_cur = 0;                   /* 当前曲目号（上一首/下一首用） */
static lv_obj_t     *s_status  = NULL;

static inline bool ui_lock(void)   { return esp_lv_adapter_lock(-1) == ESP_OK; }
static inline void ui_unlock(void) { esp_lv_adapter_unlock(); }

static void set_status(const char *txt)
{
    if (s_status == NULL) {
        return;
    }
    if (ui_lock()) {
        lv_label_set_text(s_status, txt);
        ui_unlock();
    }
}

/* 同步播放一首（会阻塞本任务，直到播完 / 被要求停止 / 出错） */
static void stream_wav(const char *path, int idx)
{
    if (board_sd_mount() != ESP_OK) {
        set_status("no sdcard");
        return;
    }

    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        ESP_LOGE(TAG, "打不开 %s", path);
        set_status("open failed");
        return;
    }

    board_wav_info_t w = {0};
    if (!board_wav_read_info(f, &w)) {
        ESP_LOGE(TAG, "不是可解析的 WAV: %s", path);
        set_status("bad wav");
        fclose(f);
        return;
    }
    if (w.ch != 1 || w.bits != 16) {
        ESP_LOGE(TAG, "只支持 mono/16bit（%u ch / %u bit）", w.ch, w.bits);
        ESP_LOGE(TAG, "  ⇒ 这首会被跳过，先转换格式再用");
        set_status("unsupported");
        fclose(f);
        return;
    }
    if (board_audio_set_fs(w.rate) != ESP_OK) {
        ESP_LOGE(TAG, "board_audio_set_fs(%u) 失败", (unsigned)w.rate);
        set_status("codec fail");
        fclose(f);
        return;
    }

    fseek(f, w.data_off, SEEK_SET);
    const uint32_t bps   = w.rate * 2u;        /* 字节/秒（mono 16bit） */
    const size_t   chunk = bps / 50u;          /* 20 ms（恢复原值：大块会让一次读坏就丢一大段） */
    const uint32_t total_sec = w.data_len / bps;

    /* 进度条要的两个数：总长按字节精确算（不是整秒），当前位置每块更新 */
    s_cur_ms   = 0;
    s_total_ms = (uint32_t)((uint64_t)w.data_len * 1000u / bps);

    int16_t *buf = malloc(chunk);
    if (buf == NULL) {
        ESP_LOGE(TAG, "malloc(%u) 失败", (unsigned)chunk);
        set_status("no mem");
        fclose(f);
        return;
    }

    ESP_LOGI(TAG, "play %d: %u Hz, %u s", idx + 1, (unsigned)w.rate, (unsigned)total_sec);

    uint32_t done = 0;
    int tick = 0;
    s_playing = true;

    while (done < w.data_len) {
        if (s_stop) {
            break;
        }
        size_t n = fread(buf, 1, chunk, f);
        /* 读卡偶发错误：清标志 + 回到正确位置 + 稍等，最多重试 3 次 */
        for (int tries = 0; n == 0 && ferror(f) && tries < 3; tries++) {
            ESP_LOGW(TAG, "fread 出错(done=%u)，第 %d 次重试", (unsigned)done, tries + 1);
            clearerr(f);
            fseek(f, (long)(w.data_off + done), SEEK_SET);
            vTaskDelay(pdMS_TO_TICKS(20));
            n = fread(buf, 1, chunk, f);
        }
        if (n == 0) {
            ESP_LOGW(TAG, "fread=0  done=%u / data_len=%u  ftell=%ld  feof=%d  ferror=%d",
                     (unsigned)done, (unsigned)w.data_len, (long)ftell(f),
                     feof(f), ferror(f));
            break;
        }
        if (board_audio_write(buf, n) != n) {
            ESP_LOGE(TAG, "write err: 只写进部分数据（播放卡顿/中断的原因）");
            set_status("write err");
            break;
        }
        done += n;
        s_cur_ms = (uint32_t)((uint64_t)done * 1000u / bps);

        if (++tick >= 20) {                      /* 每 2 秒（100ms×20）打一行进度日志 */
            tick = 0;
            char t[48];
            snprintf(t, sizeof(t), "playing %d  %us / %us",
                     idx + 1, (unsigned)(done / bps), (unsigned)total_sec);
            set_status(t);
            ESP_LOGI(TAG, "%s  (done=%u 秒)", t, (unsigned)(done / bps));
        }
    }

    free(buf);
    fclose(f);
    s_playing = false;
    ESP_LOGW(TAG, "stream 结束：done=%u / %u 字节，s_stop=%d",
             (unsigned)done, (unsigned)w.data_len, (int)s_stop);

    char t[32];
    snprintf(t, sizeof(t), s_stop ? "stopped %d" : "done %d", idx + 1);
    set_status(t);
}

static void player_task(void *arg)
{
    (void)arg;
    for (;;) {
        if (s_req >= 0) {
            const int idx = s_req;
            s_req   = -1;
            s_stop  = false;
            ESP_LOGI(TAG, "request %d -> %s", idx + 1, s_tracks[idx].path);
            s_cur = idx;
            stream_wav(s_tracks[idx].path, idx);
            /* ★ 不做"播完自动接下一首"：stream_wav 出错会立刻返回，
             *   自动接下一首就变成"反复切歌"（实测：用户说老是自动切歌）。
             *   只在用户按 上一首/下一首 时切。 */
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

static void on_btn(lv_event_t *e)
{
    const intptr_t i = (intptr_t)lv_event_get_user_data(e);
    if (i == BTN_STOP) {
        s_stop = true;
        return;
    }
    s_stop = true;      /* 切歌：先让当前流退出，任务回头再起新的 */
    s_req  = (int)i;
}

static void build_ui(void)
{
    if (!ui_lock()) {
        return;
    }
    lv_obj_t *scr = lv_screen_active();

    lv_obj_t *panel = lv_obj_create(scr);
    lv_obj_set_size(panel, 760, 150);
    lv_obj_align(panel, LV_ALIGN_BOTTOM_MID, 0, -12);
    lv_obj_set_style_bg_color(panel, lv_color_hex(0x1E1E1E), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_90, 0);
    lv_obj_set_style_border_width(panel, 0, 0);
    lv_obj_set_style_radius(panel, 12, 0);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(panel, LV_FLEX_ALIGN_SPACE_EVENLY,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    for (int i = 0; i < TRACK_N; i++) {
        lv_obj_t *b = lv_button_create(panel);
        lv_obj_set_size(b, 170, 64);
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, s_tracks[i].label);
        lv_obj_center(l);
        lv_obj_add_event_cb(b, on_btn, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }

    lv_obj_t *bs = lv_button_create(panel);
    lv_obj_set_size(bs, 110, 64);
    lv_obj_set_style_bg_color(bs, lv_color_hex(0x8B1A1A), 0);
    lv_obj_t *ls = lv_label_create(bs);
    lv_label_set_text(ls, "STOP");
    lv_obj_center(ls);
    lv_obj_add_event_cb(bs, on_btn, LV_EVENT_CLICKED, (void *)(intptr_t)BTN_STOP);

    s_status = lv_label_create(scr);
    lv_label_set_text(s_status, "idle - tap a track");
    lv_obj_align(s_status, LV_ALIGN_TOP_MID, 0, 10);

    ui_unlock();
    ESP_LOGI(TAG, "WAV player UI ready (3 tracks + STOP, ASCII labels only)");
}

void board_diag_player_play(int idx)
{
    s_stop = true;
    s_req  = idx;
}


bool board_diag_player_is_playing(void)
{
    return s_playing;
}

bool board_diag_player_progress(uint32_t *cur_ms, uint32_t *total_ms)
{
    const uint32_t tot = s_total_ms;
    if (tot == 0) {
        return false;               /* 还没载入过曲目 */
    }
    if (cur_ms)   *cur_ms   = s_cur_ms > tot ? tot : s_cur_ms;
    if (total_ms) *total_ms = tot;
    return true;
}

void board_diag_player_toggle(void)
{
    if (s_playing) {
        s_stop = true;          /* 正在放 → 停 */
    } else {
        s_req = s_cur;          /* 停着 → 从上次那首继续 */
    }
}

void board_diag_player_next(void)
{
    s_cur = (s_cur + 1) % TRACK_N;
    s_stop = true;
    s_req  = s_cur;
}

void board_diag_player_prev(void)
{
    s_cur = (s_cur + TRACK_N - 1) % TRACK_N;
    s_stop = true;
    s_req  = s_cur;
}

/* 只起播放任务，**不建那套按钮 UI** —— 给"用自己界面"的场合 */
esp_err_t board_diag_player_start_audio(int idx)
{
    /* ★ 钉在 core 0、优先级 4：高于 LVGL 的渲染任务但低于中断级；
     *   与 FFT（core 1，优先级 1）分核，互不抢。 */
    xTaskCreatePinnedToCore(player_task, "wavplay", 8192, NULL, 4, NULL, 0);
    s_req = idx;
    return ESP_OK;
}

esp_err_t board_diag_player_init(void)
{
    build_ui();
    xTaskCreate(player_task, "wavplay", 8192, NULL, 5, NULL);
    return ESP_OK;
}

#else  /* 未启用：空实现，调用方不用 #ifdef */

esp_err_t board_diag_player_init(void) { return ESP_OK; }
void board_diag_player_play(int idx) { (void)idx; }
bool board_diag_player_is_playing(void) { return false; }

bool board_diag_player_progress(uint32_t *cur_ms, uint32_t *total_ms)
{
    (void)cur_ms; (void)total_ms;
    return false;               /* 没启用播放器 ⇒ 永远没有进度 */
}

void board_diag_player_toggle(void) {}
void board_diag_player_next(void) {}
void board_diag_player_prev(void) {}
esp_err_t board_diag_player_start_audio(int idx) { (void)idx; return ESP_OK; }

#endif
