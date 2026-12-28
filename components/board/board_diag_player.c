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
#include "esp_attr.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <dirent.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#if CONFIG_BOARD_DIAG_WAV_PLAYER

static const char *TAG = "wavui";

#define TRACK_MAX 24
#define MUSIC_DIR "/sdcard/music"

typedef struct {
    char path[160];
    char name[48];
    /* 2026-12-26 新增：扫描时顺手从 WAV 头解析（给新播放页的 SPECS / 歌单时长用） */
    uint32_t dur_ms;
    uint32_t size_kb;
    uint16_t rate;
    uint8_t  bits;
    uint8_t  ch;
} track_t;

/* ★ 2026-12-10 03:1x：不再写死 3 首。改成**扫描 /sdcard/music 下所有 .wav**，
 *   因为用户会自己换歌（并把旧的 44.1k 三首删掉，统一 48k）。
 *   名字按字母序排（qsort）；非 ASCII 名字（中文）界面显示成 "Track N"，
 *   因为生成的字体只含画布上出现过的字，中文必成方块。 */
static track_t s_tracks[TRACK_MAX];
static int     s_track_n = 0;
static bool    s_scanned = false;

static bool is_ascii(const char *s)
{
    for (; *s; s++) {
        if ((unsigned char)*s >= 0x80) {
            return false;
        }
    }
    return true;
}

static int track_cmp(const void *a, const void *b)
{
    return strcasecmp(((const track_t *)a)->name, ((const track_t *)b)->name);
}

/* ★★★ 2026-12-11 00:2x：**SD 重新挂载就作废旧曲目表**。
 *   用户报"换了卡/加了歌之后播放不了"：因为 s_scanned 一旦置 true 就永不重置，
 *   板子一直用旧表（里面还留着卡上已删/已坏的文件）。这里在每次进播放循环前
 *   对比挂载状态，**从"未挂载"变成"已挂载"就重置扫描标志**，下次播放自动重扫。 */
static bool s_last_mounted = false;

static void scan_tracks(void)
{
    if (s_scanned) {
        return;
    }
    s_track_n = 0;

    if (board_sd_mount() != ESP_OK) {
        ESP_LOGW(TAG, "SD 没挂上，无法扫描曲目");
        return;
    }
    DIR *d = opendir(MUSIC_DIR);
    if (d == NULL) {
        ESP_LOGW(TAG, "%s 打不开（目录不存在？）", MUSIC_DIR);
        return;
    }
    struct dirent *de;
    while ((de = readdir(d)) != NULL && s_track_n < TRACK_MAX) {
        if (de->d_type == DT_DIR) {
            continue;
        }
        const char *n = de->d_name;
        const size_t L = strlen(n);
        if (L < 5 || strcasecmp(n + L - 4, ".wav") != 0) {
            continue;
        }
        snprintf(s_tracks[s_track_n].path, sizeof(s_tracks[0].path), MUSIC_DIR "/%s", n);
        snprintf(s_tracks[s_track_n].name, sizeof(s_tracks[0].name), "%.*s", (int)(L - 4), n);
        /* ★ 2026-12-11 00:0x：扫描时打印**大小**。
         *   用户报"有一首播放不了但屏幕上不显示歌名，判断不出是哪首"。
         *   有了 size 就能和电脑上的文件对比：卡上偏小 ⇒ 拷贝被截断（不是播放器的问题）。 */
        {
            struct stat st;
            const char *full = s_tracks[s_track_n].path;
            track_t *tr = &s_tracks[s_track_n];
            tr->dur_ms = 0; tr->size_kb = 0; tr->rate = 0; tr->bits = 0; tr->ch = 0;
            if (stat(full, &st) == 0) {
                tr->size_kb = (uint32_t)((st.st_size + 1023) / 1024);
                /* ★ 再试一次**真正打开 + 读 12 字节头**：stat 能过不代表 fopen 能过
                 *   （中文/日文名在 FAT32 上会退化成 8.3 短名 + GBK 字节）。 */
                FILE *tf = fopen(full, "rb");
                char hdr[12] = {0};
                const bool open_ok = (tf != NULL);
                const bool head_ok = open_ok && fread(hdr, 1, 12, tf) == 12 &&
                                     memcmp(hdr, "RIFF", 4) == 0 && memcmp(hdr + 8, "WAVE", 4) == 0;
                /* 解析 fmt/data 拿真实采样率/位深/声道/时长（失败保持 0，不影响列表） */
                if (head_ok) {
                    fseek(tf, 0, SEEK_SET);
                    board_wav_info_t wi = {0};
                    if (board_wav_read_info(tf, &wi) && wi.rate > 0 && wi.ch > 0 && wi.bits > 0) {
                        tr->rate = (uint16_t)(wi.rate > 65535u ? 65535u : wi.rate);
                        tr->bits = (uint8_t)(wi.bits > 255u ? 255u : wi.bits);
                        tr->ch   = (uint8_t)(wi.ch > 255u ? 255u : wi.ch);
                        const uint32_t bps = wi.rate * (uint32_t)wi.ch * ((uint32_t)wi.bits / 8u);
                        if (bps > 0) {
                            tr->dur_ms = (uint32_t)((uint64_t)wi.data_len * 1000u / bps);
                        }
                    }
                }
                if (tf) { fclose(tf); }
                ESP_LOGI(TAG, "track %2d: %7ld KB  open=%s head=%s  %s",
                         s_track_n, (long)(st.st_size / 1024),
                         open_ok ? "OK" : "FAIL", head_ok ? "OK" : "BAD", n);
                if (!open_ok || !head_ok) {
                    /* ★ 2026-12-11 00:0x：**不把它放进曲目表**。
                     *   用户实测有一首（泽田かおり）open=FAIL——FAT32 长文件名损坏。
                     *   放进去的话按到它就会静默失败/卡住；直接跳过并记日志更安全。 */
                    ESP_LOGE(TAG, "  ^^^ 跳过这首（%s）：%s", open_ok ? "WAV 头不对" : "打不开文件", n);
                    continue;
                }
            } else {
                ESP_LOGW(TAG, "track %2d: stat FAILED  %s", s_track_n, n);
            }
        }
        s_track_n++;
    }
    closedir(d);
    qsort(s_tracks, (size_t)s_track_n, sizeof(s_tracks[0]), track_cmp);
    if (s_track_n > 0) {
        s_scanned = true;      /* 只有扫到了才锁定；否则下次插卡还能再试 */
    }
    ESP_LOGI(TAG, "扫描到 %d 首 wav（%s）", s_track_n, MUSIC_DIR);
    for (int i = 0; i < s_track_n; i++) {
        ESP_LOGI(TAG, "  %2d %s", i + 1, s_tracks[i].name);
    }
}

#define BTN_PREV (-2)
#define BTN_PLAY (-3)
#define BTN_NEXT (-4)
#define BTN_STOP (-5)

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

    /* 关掉 stdio 缓冲（默认 1~4KB 内部 RAM）；fread 每次 20ms 直接进 FatFs，SD 读 10MB/s 足够 */
    setvbuf(f, NULL, _IONBF, 0);
    fseek(f, w.data_off, SEEK_SET);
    const uint32_t bps   = w.rate * 2u;        /* 字节/秒（mono 16bit） */
    const size_t   chunk = bps / 50u;          /* 20 ms（恢复原值：大块会让一次读坏就丢一大段） */
    const uint32_t total_sec = w.data_len / bps;

    /* 进度条要的两个数：总长按字节精确算（不是整秒），当前位置每块更新 */
    s_cur_ms   = 0;
    s_total_ms = (uint32_t)((uint64_t)w.data_len * 1000u / bps);

    /* 20ms PCM 块缓冲放 PSRAM（静态，最多 8KB），不再占内部 RAM / 不依赖 malloc 成功 */
    static EXT_RAM_BSS_ATTR int16_t s_pcm_chunk[8192 / 2];
    int16_t *buf = (chunk <= sizeof(s_pcm_chunk)) ? s_pcm_chunk : (int16_t *)malloc(chunk);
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
            char t[64];
            const char *nm = s_tracks[idx].name;
            if (is_ascii(nm) && strlen(nm) < 22) {
                snprintf(t, sizeof(t), "%d/%d %s  %us/%us",
                         idx + 1, s_track_n, nm, (unsigned)(done / bps), (unsigned)total_sec);
            } else {
                snprintf(t, sizeof(t), "%d/%d Track %d  %us/%us",
                         idx + 1, s_track_n, idx + 1, (unsigned)(done / bps), (unsigned)total_sec);
            }
            set_status(t);
            ESP_LOGI(TAG, "%s  (done=%u 秒)", t, (unsigned)(done / bps));
        }
    }

    if (buf != s_pcm_chunk) free(buf);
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
    bool auto_scan_tried = false;   /* 每次挂载后自动扫一次曲目表（不点播放也要填歌单/基本信息） */
    for (;;) {
        /* ★ SD 从"未挂载"恢复 ⇒ 曲目表作废，下次播放重新扫描（换卡/加歌不必重启） */
        const bool now_mounted = board_sd_mounted();
        if (now_mounted && !s_last_mounted) {
            s_scanned = false;
            auto_scan_tried = false;
            ESP_LOGI(TAG, "SD 重新挂载，曲目表作废（下次播放重扫）");
        }
        s_last_mounted = now_mounted;

        /* ★ 2026-12-26：进播放页不点播放也要显示歌单/基本信息 → 挂上卡就后台扫一次。
         *   只试一次（空卡不反复扫目录）；播放请求仍保留 scan_tracks() 每次兜底。 */
        if (now_mounted && !s_scanned && !auto_scan_tried) {
            auto_scan_tried = true;
            scan_tracks();
        }

        if (s_req >= 0) {
            scan_tracks();                       /* 第一次播放前扫一遍（SD 这时才挂上） */
            const int idx = s_req;
            s_req   = -1;
            if (idx < 0 || idx >= s_track_n) {
                set_status("no tracks - put .wav in /music");
                vTaskDelay(pdMS_TO_TICKS(200));
                continue;
            }
            s_stop  = false;
            ESP_LOGI(TAG, "request %d/%d -> %s", idx + 1, s_track_n, s_tracks[idx].path);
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
    switch ((int)i) {
    case BTN_STOP:
        s_stop = true;
        return;
    case BTN_PLAY:
        if (s_playing) {
            s_stop = true;
        } else if (s_track_n > 0) {
            s_req = s_cur;
        }
        return;
    case BTN_PREV:
    case BTN_NEXT:
        /* ★★★ 2026-12-10 16:4x 用户报的 bug：开机后**先按上一首/下一首没反应**，
         *   必须先点"播放"才行。原因：此时 s_track_n 还是 0（曲目表要等第一次播放
         *   请求时 scan_tracks() 才扫描），而这里 `if (s_track_n > 0)` 直接吞掉了按键；
         *   "播放"键走的是 board_diag_player_toggle()，那条路不检查 s_track_n ⇒ 它触发扫描。
         *   ⇒ 改成：**没扫描过也照样发请求**（s_cur 取 0），由 player_task 先扫描再播。
         *     扫描后发现没歌，会显示 "no tracks - put .wav in /music"。 */
        if (s_track_n > 0) {
            s_cur = ((int)i == BTN_NEXT) ? (s_cur + 1) % s_track_n
                                         : (s_cur + s_track_n - 1) % s_track_n;
        } else {
            s_cur = 0;              /* 还没扫描：从第 1 首开始 */
        }
        s_stop = true;
        s_req  = s_cur;
        return;
    default:
        s_stop = true;      /* 切歌：先让当前流退出，任务回头再起新的 */
        s_req  = (int)i;
        return;
    }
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

    /* 歌数不固定 ⇒ 不再"一歌一键"，改成 4 个功能键 */
    const struct { const char *txt; int id; uint32_t color; int w; } btns[] = {
        { "PREV", BTN_PREV, 0x333333, 120 },
        { "PLAY", BTN_PLAY, 0x1E5A3C, 120 },
        { "NEXT", BTN_NEXT, 0x333333, 120 },
        { "STOP", BTN_STOP, 0x8B1A1A, 110 },
    };
    for (int i = 0; i < (int)(sizeof(btns) / sizeof(btns[0])); i++) {
        lv_obj_t *b = lv_button_create(panel);
        lv_obj_set_size(b, btns[i].w, 64);
        lv_obj_set_style_bg_color(b, lv_color_hex(btns[i].color), 0);
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, btns[i].txt);
        lv_obj_center(l);
        lv_obj_add_event_cb(b, on_btn, LV_EVENT_CLICKED, (void *)(intptr_t)btns[i].id);
    }

    s_status = lv_label_create(scr);
    lv_label_set_text(s_status, "idle - tap PLAY");
    lv_obj_align(s_status, LV_ALIGN_TOP_MID, 0, 10);

    ui_unlock();
    ESP_LOGI(TAG, "WAV player UI ready (PREV/PLAY/NEXT/STOP, ASCII labels only)");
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
    /* ★ 2026-12-11 00:3x 诊断：用户报"点播放不放歌"，点击回调确实收到了。
     *   怀疑 s_playing 卡在 true（上次 stream 没退出）⇒ 每次点击都只走"停止"分支。
     *   这行把三个状态打出来，一眼就能确认。 */
    ESP_LOGI(TAG, "toggle: playing=%d stop=%d cur=%d n=%d",
             (int)s_playing, (int)s_stop, s_cur, s_track_n);
    if (s_playing) {
        s_stop = true;          /* 正在放 → 停 */
    } else {
        s_req = s_cur;          /* 停着 → 从上次那首继续 */
    }
}

void board_diag_player_next(void)
{
    if (s_track_n > 0) {
        s_cur = (s_cur + 1) % s_track_n;
    } else {
        s_cur = 0;                  /* 未扫描：先发请求，让任务去扫描 */
    }
    s_stop = true;
    s_req  = s_cur;
}

void board_diag_player_prev(void)
{
    if (s_track_n > 0) {
        s_cur = (s_cur + s_track_n - 1) % s_track_n;
    } else {
        s_cur = 0;
    }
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

/* ---------------- 只读曲目表（给 web 门户列歌单用） ----------------
 * ★ 读的是 s_tracks 静态表；懒触发 scan_tracks()（只在播放任务里扫过）。
 *   并发风险：最多读到"还没扫完"的中间态（count 偏小），不会越界/野指针。 */
int board_diag_player_track_count(void)
{
    if (!s_scanned && board_sd_mounted()) {
        scan_tracks();
    }
    return s_track_n;
}

bool board_diag_player_track_name(int idx, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return false;
    }
    if (!s_scanned && board_sd_mounted()) {
        scan_tracks();
    }
    if (idx < 0 || idx >= s_track_n) {
        return false;
    }
    snprintf(out, cap, "%s", s_tracks[idx].name);
    return true;
}

/* ★ 2026-12-26：新播放页的 SPECS / 歌单时长用 —— 只读内存表，不碰 SD */
bool board_diag_player_track_meta(int idx, board_track_meta_t *out)
{
    if (out == NULL) return false;
    if (!s_scanned || idx < 0 || idx >= s_track_n) return false;
    out->dur_ms  = s_tracks[idx].dur_ms;
    out->size_kb = s_tracks[idx].size_kb;
    out->rate    = s_tracks[idx].rate;
    out->bits    = s_tracks[idx].bits;
    out->ch      = s_tracks[idx].ch;
    return true;
}

/* ★ 2026-12-26：给播放页显示"当前歌名"用。只读 s_scanned/s_cur/s_track_n/s_tracks，
 *   不触发 scan（不像 track_name 那样懒扫；LVGL 定时器里不能做 SD 扫描）。 */
bool board_diag_player_current_track(char *name, size_t name_cap, int *idx, int *total)
{
    if (!s_scanned || s_track_n <= 0) {
        return false;
    }
    const int i = s_cur;
    if (i < 0 || i >= s_track_n) {
        return false;
    }
    if (name != NULL && name_cap > 0) {
        snprintf(name, name_cap, "%s", s_tracks[i].name);
    }
    if (idx != NULL)   { *idx = i; }
    if (total != NULL) { *total = s_track_n; }
    return true;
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
int board_diag_player_track_count(void) { return 0; }
bool board_diag_player_track_name(int idx, char *out, size_t cap) { (void)idx; (void)out; (void)cap; return false; }
bool board_diag_player_track_meta(int idx, board_track_meta_t *out) { (void)idx; (void)out; return false; }
bool board_diag_player_current_track(char *name, size_t name_cap, int *idx, int *total)
{
    (void)name; (void)name_cap; (void)idx; (void)total;
    return false;
}

#endif
