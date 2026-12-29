/*
 * p4_desktop — 板子入口（只做装配，不画控件）
 *
 * 流程：board 初始化（显示 / 触摸 / LVGL / 背光）
 *       → aidogui_init()（AiDoGUI 生成的界面，generated/ui_p4）
 *       → WiFi 启动（非阻塞）→ 后台任务：状态同步 / 时钟
 *
 * ★ UI 是**生成的**（generated/ui_p4，重新导出会覆盖，勿手改）。
 *   手写的 components/ui 已于 2026-12-07 退役，不再参与固件构建。
 * ★ 所有 LVGL 调用必须在 esp_lv_adapter_lock() 临界区内。
 */
#include "board.h"
#include "board_usb_msc.h"
#include "aidogui_ui.h"
#include "settings_page.h"   /* ★ 设置页（独立组件，绕开 AiDoGUI） */      /* ★ AiDoGUI 导出的 UI（generated/ui_p4），入口 aidogui_init() */
#include "ui_bili_page.h"    /* ★ B站热搜页（独立组件，同样绕开 AiDoGUI） */
#include "ui_back_gesture.h" /* ★ 底部上滑返回手势 */
#include "bili_hot.h"        /* ★ B站热搜抓取任务 */
#include "ui_hf_page.h"      /* ★ 开源 AI 热榜页（HF Trending） */
#include "hf_trend.h"        /* ★ HF 热榜抓取任务 */
#include "ui_ai_page.h"      /* ★ 国内 AI 产品榜页（AICPB） */
#include "ui_pc_page.h"      /* ★ PC 监控页（PC VITALS，数据走 net_pcmon） */
#include "pcmon_sprites.h"   /* ★ Q 版爱弥斯精灵包（assets 分区 → PSRAM 预载） */
#include "pcmon_net.h"
#include "ai_rank.h"         /* ★ 国内 AI 榜抓取任务 */
#include "net_wifi.h"
#include <stdlib.h>
#include <time.h>
#include "net_time.h"
#include "player_page.h"      /* 播放页（照出厂 demo 移植的那版） */
#include "spectrum_gen.h"     /* 真频谱：PCM → FFT → 4 频带 */
#include "ui_theme.h"
/* ★ 播放页实现选择：1 = AiDoGUI 导出界面，0 = 旧的手写 player_page */
#define UI_USE_AIDO_PLAYER 1
#include "ui_player_bind.h"
#include "web_portal.h"
#include "ui_icons.h"   /* AiDoGUI 导出的播放器界面（generated/ui_player） */
#include "spectrum_page.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_lcd_ek79007.h"
#include "driver/usb_serial_jtag.h"

#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "nvs_flash.h"
#if CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH
#include "esp_core_dump.h"
#endif
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"

static const char *TAG = "app";

/* 播放页 root / 是否在前台（手势与导航都要用，提前声明） */
static lv_obj_t *s_player;
static volatile bool s_player_visible = false;

/* 播放页底部上划返回：频谱页开着先关频谱，否则回首页（手势回调已持锁，直接 load） */
static void gesture_player_back(void)
{
    if (spectrum_page_visible()) {
        spectrum_page_show(false);
        return;
    }
    if (aidogui_ui.screen1.root != NULL && s_player != NULL && lv_screen_active() == s_player) {
        s_player_visible = false;
        lv_screen_load(aidogui_ui.screen1.root);
    }
}

/* 首页「开源榜」方块的回调 */
static void hf_open_cb(lv_event_t *e)
{
    (void)e;
    ui_hf_show_from_cb();
}

/* 首页「AI榜」方块的回调 */
static void ai_open_cb(lv_event_t *e)
{
    (void)e;
    ui_ai_show_from_cb();
}

/* 首页「PC监控」方块的回调 */
static void pcmon_open_cb(lv_event_t *e)
{
    (void)e;
    ui_pc_show_from_cb();
}

/* 首页「热搜」方块的回调：同 settings_open_cb，必须是 from_cb 版本（回调内已持锁） */
static void bili_open_cb(lv_event_t *e)
{
    (void)e;
    ui_bili_show_from_cb();
}

/* 首页"设置"方块的回调（运行时绑定，见 aidogui_init 之后） */
static void settings_open_cb(lv_event_t *e)
{
    (void)e;
    /* ★ 这是 LVGL 事件回调：锁已持有，必须用 from_cb 版本（再 lock 会自锁 → fps=0） */
    settings_page_show_from_cb();
}





/* ★ 把"这次重启是谁造成的"写进日志（2026-12-07 用户被"重启"搞糊涂过）：
 *   USB/UART/EXT  = 烧录或工具复位（我干的）
 *   PANIC / 看门狗 = 程序自己崩了（要看 backtrace）
 *   没这行日志，就只能靠猜。 */
static const char *reset_reason_str(esp_reset_reason_t r)
{
    switch (r) {
    case ESP_RST_POWERON:  return "POWERON 上电";
    case ESP_RST_EXT:      return "EXT 外部引脚复位";
    case ESP_RST_SW:       return "SW 软件重启(esp_restart)";
    case ESP_RST_PANIC:    return "PANIC 程序崩溃 ★";
    case ESP_RST_INT_WDT:  return "INT_WDT 中断看门狗 ★";
    case ESP_RST_TASK_WDT: return "TASK_WDT 任务看门狗 ★";
    case ESP_RST_WDT:      return "WDT 其它看门狗 ★";
    case ESP_RST_DEEPSLEEP:return "DEEPSLEEP 深睡唤醒";
    case ESP_RST_BROWNOUT: return "BROWNOUT 欠压 ★";
    case ESP_RST_SDIO:     return "SDIO 复位";
    case ESP_RST_USB:      return "USB 串口复位（烧录 / 工具抓日志）";
    default:               return "UNKNOWN 未识别";
    }
}


/* ---------------- 播放页 + 真频谱（2026-12-07 上板验证）----------------
 * 数据链：WAV 解码 → board_audio_write() ─┬→ codec 放音
 *                                        └→ board_audio_set_tap() → spectrum_gen_push()
 *        30fps LVGL 定时器：spectrum_gen_step_bands4() → player_page_set_bands4()
 * ⇒ 音频线程只做 memcpy，FFT 在 UI 定时器里做（不阻塞放音）。 */
static bool s_player_ready;

static void on_pcm_tap(const int16_t *pcm, int frames)
{
    spectrum_gen_push(pcm, frames);
}

/* 播放页按键 → 板级播放控制（上一首 / 播放暂停 / 下一首） */
static void on_player_ctrl(int action)
{
    switch (action) {
    case 0: board_diag_player_prev();   break;
    case 1: board_diag_player_toggle(); break;
    case 2: board_diag_player_next();   break;
    default: break;
    }
}

/* 三个薄封装：给 ui_player_bind_ctrl() 用（它要的是 void(*)(void)） */
static void aido_ctrl_prev(void) { board_diag_player_prev();   }
static void aido_ctrl_play(void) { board_diag_player_toggle(); }
static void aido_ctrl_next(void) { board_diag_player_next();   }

/* 点歌单某一行 → 点播第 idx 首（新版播放页用） */
static void on_track_pick(int idx)
{
    ESP_LOGI(TAG, "queue tap -> play %d", idx + 1);
    board_diag_player_play(idx);
}

/* ---------------- 音量：UI 拖动 → codec，并记住上次的值 ----------------
 * 参考微雪 7B 仓库 phone 例程（11_esp_brookesia_phone）的做法：音量值存 NVS，
 * 开机先读出来再应用；区别是那边只有 4 档图标，我们这条是连续 0~100。
 * ★ 拖动时 PRESSING 会 60Hz 地来，全都转给 codec 会把 I2C（触摸也在这条总线）
 *   压满 ⇒ 50ms 节流；松手（final）一定补发一次，并只在松手时写 NVS（省 flash）。 */
#define VOL_NVS_NS  "ui"
#define VOL_NVS_KEY "vol"

static int vol_load(void)
{
    nvs_handle_t h;
    uint8_t v = 0;
    if (nvs_open(VOL_NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return CONFIG_BOARD_AUDIO_DEFAULT_VOL;
    }
    int out = (nvs_get_u8(h, VOL_NVS_KEY, &v) == ESP_OK) ? v : CONFIG_BOARD_AUDIO_DEFAULT_VOL;
    nvs_close(h);
    return out;
}

static void vol_save(int pct)
{
    nvs_handle_t h;
    if (nvs_open(VOL_NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    nvs_set_u8(h, VOL_NVS_KEY, (uint8_t)pct);
    nvs_commit(h);
    nvs_close(h);
}

static void on_volume(int pct, bool final)
{
    static uint32_t last_ms;
    static int applied = -1;

    if (pct < 0)   pct = 0;
    if (pct > 100) pct = 100;

    uint32_t now = lv_tick_get();
    if (final || (pct != applied && (now - last_ms) >= 50)) {
        last_ms = now;
        applied = pct;
        board_audio_set_volume((uint8_t)pct);
        settings_page_set_volume(pct);   /* ★ 设置页开着时同步它的滑条（单一数据源） */
    }
    if (final) {
        vol_save(pct);
        ESP_LOGI(TAG, "volume %d%% (saved)", pct);
    }
}

/* ★ FFT 单独跑在 core 1：LVGL 在 core 0 只管画。
 *   实测两个挤一个核时 CPU 101%、帧率从 51 掉到 35。 */
static volatile uint8_t g_bands4[4];
static volatile uint8_t g_bins48[48];

static void audio_fft_task(void *arg)
{
    (void)arg;
    for (;;) {
        /* ★ 2026-12-09 省电：只有"有人看"的时候才算 FFT。
         *   新 UI 没有频谱环，b48 只在全屏频谱页可见时才有接收方；
         *   没人看就降到 10Hz，省掉 80% 的 2048 点 FFT（也少发热）。 */
        /* 2026-12-26：新版播放页左下角 24 柱小频谱也要 FFT（播放页在前台且在播时） */
        const bool need = spectrum_page_visible() || (s_player_visible && board_diag_player_is_playing());
        uint8_t b4[4] = {0};
        uint8_t b48[48] = {0};
        if (need) {
#if !UI_USE_AIDO_PLAYER
            spectrum_gen_step_bands4(b4);      /* 旧 UI 的环要用；新 UI 没环，省掉这组 sqrt/log */
#endif
            spectrum_gen_step(b48);
        }
        for (int i = 0; i < 4; i++) {
            g_bands4[i] = b4[i];
        }
        for (int i = 0; i < 48; i++) {
            g_bins48[i] = b48[i];
        }
        vTaskDelay(pdMS_TO_TICKS(need ? 16 : 100));
    }
}

static void player_spec_tick(lv_timer_t *t)
{
    (void)t;
    if (!s_player_ready || s_player == NULL) {
        return;
    }
    uint8_t bins48[48];
    for (int i = 0; i < 48; i++) {
        bins48[i] = g_bins48[i];
    }
    uint8_t bands[4];
    for (int i = 0; i < 4; i++) {
        bands[i] = g_bands4[i];
    }


    /* ★ 两个视图**互斥**：只更新当前可见的那个（全屏页开着时不必再算环）。 */
    if (spectrum_page_visible()) {
        spectrum_page_set_bins(bins48);
        spectrum_page_step();
    }
    /* 新版播放页的小窗口 24 柱：每 20ms 喂一次 48 bins（全屏页盖着时不用刷） */
    if (!spectrum_page_visible() && s_player != NULL && lv_screen_active() == s_player) {
        ui_player_bind_set_bins(bins48);
    }
#if !UI_USE_AIDO_PLAYER
    else {
        player_page_set_bands4(s_player, bands);   /* 只有旧的手写界面才有环 */
    }
#endif

    /* 播放键外观跟随播放状态（只在变化时改，避免每帧重绘） */
    {
        static bool last_playing;
        bool now = board_diag_player_is_playing();
        if (now != last_playing) {
            last_playing = now;
            ui_player_bind_set_playing(now);
        }
    }

    /* ★ 播放进度（2026-12-09）：**真进度** = 已写进 I2S 的字节数 ÷ 字节每秒，
     *   由 board_diag_player_progress() 提供（不是每帧自增——卡顿会越走越超前）。
     *   250ms 刷一次：标签改字要重排版，30fps 刷没意义还占渲染。 */
#if UI_USE_AIDO_PLAYER
    {
        static uint32_t last_ms;
        uint32_t now = lv_tick_get();
        if (now - last_ms >= 250) {
            last_ms = now;
            uint32_t cur, tot;
            if (board_diag_player_progress(&cur, &tot)) {
                ui_player_bind_set_progress(cur, tot);
            }
            /* 当前曲目名（点播 / 上一首 / 下一首 都跟着变；只读内存快照，不触发扫卡） */
            {
                char nm[80];
                int ti = -1, tn = 0;
                if (board_diag_player_current_track(nm, sizeof(nm), &ti, &tn)) {
                    ui_player_bind_set_song(nm, ti, tn);
                    /* 当前曲目 WAV 元信息（SPECS 真值：采样率/位深/声道/文件大小） */
                    board_track_meta_t cm;
                    if (board_diag_player_track_meta(ti, &cm)) {
                        ui_player_bind_set_track_meta(cm.dur_ms, cm.size_kb,
                                                      (int)cm.rate, (int)cm.bits, (int)cm.ch);
                    }
                    /* 歌单：曲目数变化时整表填一次（名字 + 时长，全来自已扫描内存表） */
                    static int q_total_last = -1;
                    if (tn != q_total_last && tn > 0) {
                        q_total_last = tn;
                        for (int qi = 0; qi < tn && qi < 24; qi++) {
                            char qn[80];
                            if (!board_diag_player_track_name(qi, qn, sizeof(qn))) continue;
                            board_track_meta_t qm;
                            const uint32_t qd = board_diag_player_track_meta(qi, &qm) ? qm.dur_ms : 0u;
                            ui_player_bind_queue_set_row(qi, qn, qd);
                        }
                    }
                } else {
                    ui_player_bind_set_song(NULL, -1, 0);
                }
            }
        }
    }
#else
    {
        static uint32_t prog;
        prog = (prog + 3) % 1000;
        player_page_set_progress(s_player, prog);
    }
#endif
}

/* ---------------- 帧缓冲转储（临时诊断：把面板上的真画面发到串口）----------------
 * 为什么这么做：我一直在模拟器里改，看不到真机渲染结果 —— 必须让板子自己"截图"。
 * 直接读 DSI 的 framebuffer，就是面板正在显示的内容（不需要开 LV_USE_SNAPSHOT）。
 * 协议：FBBEGIN <w> <h> <idx>\n + 原始 RGB565(小端) + \nFBEND\n */
static bool s_usbjtag_ready;

static void fb_dump_once(int idx)
{
    esp_lcd_panel_handle_t panel = board_display_panel();
    if (panel == NULL) {
        return;
    }
    void *fb[3] = {0};
    if (esp_lcd_dpi_panel_get_frame_buffer(panel, 3, &fb[0], &fb[1], &fb[2]) != ESP_OK || fb[0] == NULL) {
        return;
    }
    const int w = 1024, h = 600;
    /* 关键：先把日志全关，否则日志会插进二进制流里 */
    esp_log_level_set("*", ESP_LOG_NONE);
    if (!s_usbjtag_ready) {
        usb_serial_jtag_driver_config_t cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
        usb_serial_jtag_driver_install(&cfg);
        s_usbjtag_ready = true;
    }
    const int rx0 = 0, ry0 = 0, rw = 1024, rh = 600;
    char hdr[48];
    const int hlen = snprintf(hdr, sizeof(hdr), "FBBEGIN %d %d %d %d %d %d %d\n",
                              1024, 600, idx, rx0, ry0, rw, rh);
    usb_serial_jtag_write_bytes(hdr, (size_t)hlen, pdMS_TO_TICKS(1000));
    /* ★ 不能一次 fwrite 1.2MB：VFS 单次写有上限，实测只吐了个头、数据全丢。
     *   改 4KB 一块，边写边 flush。 */
    {
        /* ★ 只发环形区域（x 304..720 / y 96..512），1/4 的数据量；
         *   小块 64B 写 —— 大块写会直接返回 0（实测只吐出表头）。 */
        const uint8_t *base = (const uint8_t *)fb[idx % 3];   /* ★ 双/三缓冲：当前显示的不是 fb[0] */
        const size_t stride = (size_t)1024 * 2;
        for (int yy = 0; yy < rh; yy++) {
            const uint8_t *row = base + (size_t)(ry0 + yy) * stride + (size_t)rx0 * 2;
            size_t left = (size_t)rw * 2;
            while (left > 0) {
                const size_t n = (left > 64) ? 64 : left;
                const int wrote = usb_serial_jtag_write_bytes(row, n, pdMS_TO_TICKS(200));
                if (wrote <= 0) {
                    yy = rh;    /* 失败就退出 */
                    break;
                }
                row += wrote;
                left -= (size_t)wrote;
            }
        }
    }
    usb_serial_jtag_write_bytes("\nFBEND\n", 7, pdMS_TO_TICKS(1000));
    esp_log_level_set("*", ESP_LOG_INFO);
}

static void fb_dump_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(15000));
    for (;;) {
        for (int i = 0; i < 3; i++) {
            fb_dump_once(i);          /* 三个缓冲都吐一遍，挑有画面的那张 */
            vTaskDelay(pdMS_TO_TICKS(300));
        }
        vTaskDelay(pdMS_TO_TICKS(120000));  /* 373KB/120s ≈ 3KB/s，对播放几乎无影响，
                                             * 但比 60 秒一次明显温和（之前会卡顿） */
    }
}

static inline bool ui_lock(void)   { return esp_lv_adapter_lock(-1) == ESP_OK; }
static inline void ui_unlock(void) { esp_lv_adapter_unlock(); }

/* 从频谱页返回：把播放页显示回来 */
static void on_close_spectrum(void)
{
    /* ★ 这个回调由 LVGL 事件触发 ⇒ 本来就在 LVGL 任务里，不需要再加锁。
     *   在刷新进行中再去抢适配层的锁，实测会让刷新回调等锁 ⇒ 主循环停摆（fps 归零）。 */
    /* 打开时没有隐藏播放页，这里不需要恢复；频谱页自己会被 delete_async 销毁。 */
    (void)0;
}

/* 右上角按钮 → 全屏频谱页（必须在 ui_lock/ui_unlock 定义之后） */
static void on_open_spectrum(void)
{
    /* ★ 同上：事件回调在 LVGL 任务里，**不要加锁**（加了会在刷新中互等）。 */
    /* 每次打开都尝试创建；页面退出时已销毁，create 内部会判空后重建。 */
    if (spectrum_page_create(NULL) == NULL) {
        return;
    }
    spectrum_page_set_close_cb(on_close_spectrum);
    /* ★★★ 2026-12-11 20:5x：**打开频谱页前先清空 FFT 输出缓存**。
     *   用户报"歌停了再进频谱页，还是会弹一帧旧频谱"。
     *   原因：spectrum_page_show() 只清了页面自己的 s_bins，
     *   而 g_bins48 还留着上一首的最后一帧；player_spec_tick 在 16ms 后
     *   把这份旧值喂进来 ⇒ 第一帧照着旧数据画。
     *   这里把 FFT 输出和 4 段环的缓存一起清零，进页就是空的。 */
    for (int i = 0; i < 48; i++) {
        g_bins48[i] = 0;
    }
    for (int i = 0; i < 4; i++) {
        g_bands4[i] = 0;
    }
    /* ★★ 2026-12-09 修白屏：频谱页是**当前屏幕的子对象**（spectrum_page_create(NULL)
     *   用的是 lv_screen_active()，而当前屏幕就是 s_player 这个 root）。
     *   原来这里把 s_player 整个 HIDDEN 掉 ⇒ 连它的子对象（频谱页）一起看不见 ⇒ 白屏。
     *   现在不隐藏，让频谱页铺满全屏盖在上面即可。 */
    spectrum_page_show(true);
}

/* WiFi 状态 → 顶栏（每秒查一次，状态变化才改 UI，避免无谓重绘） *//* ---- 主界面 ⇄ 播放页 导航 ------------------------------------------------
 * ★ 事件回调都在 LVGL 线程里 ⇒ **不要加锁**（见 on_open_spectrum 上面那条教训）。
 * ★ 让 label/图标都能点：LVGL 只把点击派给 CLICKABLE 的对象，图标 label 默认不可点，
 *   所以要么给 block 加（父级接得住），要么把 label 也设成可点。
 */
static void nav_to_player(lv_event_t *e)
{
    (void)e;
    if (s_player == NULL) {
        return;
    }
    s_player_visible = true;
    lv_screen_load(s_player);
}

static void nav_to_home(lv_event_t *e)
{
    (void)e;
    if (aidogui_ui.screen1.root == NULL) {
        return;
    }
    s_player_visible = false;
    lv_screen_load(aidogui_ui.screen1.root);
}

/* 右上角两个状态图标：连上/插卡就绿，否则灰。
 * ★ 只改**颜色**，不改文字 —— 图标是图标字体里的私有码点，运行时换字要重出字库。 */
/* WiFi 三档图标：按 RSSI 切图（1/2/3 段弧）。断开时显示 1 档但染成暗色。 */
/* 画布上的 WiFi 图标（generated/ui_p4/images/ui_img_wifi_l3_1_png.c，无独立头文件） */
extern const lv_image_dsc_t ui_img_wifi_l3_1_png;

static void wifi_icon_update(int wifi_state)
{
    lv_obj_t *img = aidogui_ui.screen1.imgWifi;
    if (img == NULL) {
        return;
    }
    /* ★★★ 2026-12-12 04:4x：**只用画布上那张 WiFi 图标**（ui_img_wifi_l3_1_png）。
     *   原来这里按 RSSI 切成 ui_icon_wifi_l1/l2/l3（我自己用 tools/make_wifi_icon.py
     *   画的三格），每次刷新都把用户画布上的设计覆盖掉（用户："为什么还留着老的三格"）。
     *   现在形状固定 = 画布那张，只靠 recolor 表达"连上/断开"。 */
    const lv_image_dsc_t *src = &ui_img_wifi_l3_1_png;
    bool on = (wifi_state == NET_WIFI_CONNECTED);
    /* ★★ 2026-12-10 01:5x：**必须清 padding**。lv_obj 默认 padAll=18，
     *   图片会被推到控件外 20 多像素处露出一小块（真机 framebuffer 实测：
     *   控件 x=899，可 x=876 处多出一个孤立的点）。 */
    lv_obj_set_style_pad_all(img, 0, 0);
    lv_obj_set_size(img, 26, 26);
    /* ★★ 2026-12-10 01:5x：画布上残留了我早前自绘 WiFi 时建的 `wifiDot`（4×4 圆点，
     *   坐标 876,45）——真机 framebuffer 里那个"左边多出来的点"就是它。
     *   这里先隐藏；正式清理要在画布上删掉这个控件。 */
    if (aidogui_ui.screen1.wifiDot_1 != NULL) {
        lv_obj_add_flag(aidogui_ui.screen1.wifiDot_1, LV_OBJ_FLAG_HIDDEN);
    }
    if (lv_image_get_src(img) != src) {
        lv_image_set_src(img, src);
    }
    lv_obj_set_style_image_recolor(img, lv_color_hex(on ? 0x3ECF8E : 0x3A4050), 0);
    lv_obj_set_style_image_recolor_opa(img, (lv_opa_t)255, 0);
}

static void status_icons_update(int wifi_state)
{
    static int last_wifi = -2;
    static int last_sd = -2;
    int sd   = board_sd_mounted() ? 1 : 0;

    if (wifi_state == last_wifi && sd == last_sd) {
        return;                       /* 没变化就不碰，省一次重绘 */
    }

    if (!ui_lock()) {
        return;                       /* ★ 拿不到锁**不要**记 last_*：否则这一版状态永远不生效 */
    }
    last_wifi = wifi_state;
    last_sd   = sd;

    lv_color_t on  = lv_color_hex(0x3ECF8E);   /* 正常 */
    lv_color_t off = lv_color_hex(0x3A4050);   /* 断开 / 信号弱 / 没插卡 */

    /* ★ WiFi：三档图标（1/2/3 段弧），连上绿、断开暗 */
    wifi_icon_update(wifi_state);
    if (aidogui_ui.screen1.lblSd) {
        lv_obj_set_style_text_color(aidogui_ui.screen1.lblSd, sd ? on : off, 0);
    }
    ui_unlock();

    ESP_LOGI(TAG, "status icons: wifi=%d(%s) sd=%s",
             wifi_state, wifi_state == NET_WIFI_CONNECTED ? "on" : "off",
             sd ? "mounted" : "no-card");
}

static void net_status_task(void *arg)
{
    (void)arg;
    int last = -1;
    bool sntp_started = false;

    while (1) {
        int st = (int)net_wifi_state();

        status_icons_update(st);

        /* 第一次拿到 IP → 启动 SNTP 校时 + 板载小网站（有网才能用） */
        if (!sntp_started && st == NET_WIFI_CONNECTED) {
            sntp_started = true;
            net_time_start();
            /* ★ 板子当 Web 服务器：浏览器打开 http://<IP>/ 就能看状态、控音量/播放 */
            esp_err_t we = web_portal_start();
            if (we != ESP_OK) {
                ESP_LOGW(TAG, "web portal start failed: %s", esp_err_to_name(we));
            } else {
                net_wifi_info_t wi;
                if (net_wifi_get_info(&wi)) {
                    ESP_LOGI(TAG, "★ 浏览器打开: http://%s/", wi.ip);
                }
            }
        }

        if (st != last) {
            last = st;

            char buf[64];
            if (st == NET_WIFI_CONNECTED) {
                net_wifi_info_t info;
                if (net_wifi_get_info(&info)) {
                    snprintf(buf, sizeof(buf), "%s  %s  %d dBm",
                             net_wifi_state_text(st), info.ip, info.rssi);
                } else {
                    snprintf(buf, sizeof(buf), "%s", net_wifi_state_text(st));
                }
            } else {
                snprintf(buf, sizeof(buf), "%s", net_wifi_state_text(st));
            }

            if (ui_lock()) {
                /* ★ 接数据的位置就在这（现在故意留空，不是漏写）：
                 *   目标控件见 aidogui_objects.h —— 顶栏还没有 WiFi 文案控件，
                 *   要加必须先回画布加（字库只含画布出现过的字），见 docs/HANDOFF.md §21。 */
                ui_unlock();
            }
            ESP_LOGI(TAG, "topbar status: %s", buf);
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

/* 顶栏时钟：每分钟变一次，变了才重绘 */
static void clock_task(void *arg)
{
    (void)arg;
    char last[8] = "";

    while (1) {
        char buf[8];
        if (net_time_get_hhmm(buf, sizeof(buf)) && strcmp(buf, last) != 0) {
            snprintf(last, sizeof(last), "%s", buf);
            if (ui_lock()) {
                /* ★ 2026-12-09：现在可以接了 —— 新画布里放了字库银行
                 *   （glyphBank96 含 `0123456789:`、glyphBank24 含日期用字），
                 *   所以 96px 的 lblTime / 24px 的 lblDate 写任意数字都不会出方块。 */
                if (aidogui_ui.screen1.lblTime) {
                    lv_label_set_text(aidogui_ui.screen1.lblTime, buf);
                }
                ui_player_bind_set_clock(buf);   /* 新版播放页右上角时钟 */
                ui_unlock();
            }
            ESP_LOGI(TAG, "clock: %s", buf);
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

/* ★ 诊断代码（触摸坐标探针 / FPS 统计 / 三色快检 / 压力方块）已搬到
 *   components/board/board_diag.c —— 原来这 4 段占了本文件约 103 行。
 *   默认关闭（CONFIG_BOARD_DIAG_ENABLE），打开方式见 board.h 里 board_diag_* 的注释。 */

void app_main(void)
{
    /* ★ 2026-12-12 20:1x：时区必须在这里设，不能等 net_time_start()（它要联网后才调）。
     *   之前 TZ=CST-8 写在 net_time_start 里 ⇒ 没联网时从未执行 ⇒ 时钟显示 UTC（比北京时间少 8h）。 */
    setenv("TZ", "CST-8", 1);
    tzset();

    ESP_LOGI(TAG, "=== p4_desktop (board layer + generated ui + wifi) ===");
    ESP_LOGI(TAG, "reset reason: %s [%d]", reset_reason_str(esp_reset_reason()),
             (int)esp_reset_reason());

#if CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH
    /* 开机自检：flash 里是不是躺着一份上次的崩溃现场。有就直接告诉人怎么取，
     * 否则"崩过一次"这件事会随着复位一起蒸发（2026-12-07 加）。 */
    {
        size_t dump_addr = 0, dump_size = 0;
        if (esp_core_dump_image_check() == ESP_OK &&
            esp_core_dump_image_get(&dump_addr, &dump_size) == ESP_OK) {
            ESP_LOGW(TAG, "★ 上次崩溃的现场还在 flash：%u 字节 @0x%x",
                     (unsigned)dump_size, (unsigned)dump_addr);
            ESP_LOGW(TAG, "  查看： idf.py coredump-info -p COM7");
            ESP_LOGW(TAG, "  清掉： python -m esptool --chip esp32p4 -p COM7 "
                          "erase-region 0x1ff0000 0x10000");
        }
    }
#endif
    ESP_LOGI(TAG, "PSRAM free = %u KB", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));

    /* ★ 2026-12-13：USB MSC（J1 USB-A 当 U 盘）驱动先装好。
     *   必须在 SD 卡挂载之前——board_sd.c 拿到 card 后会调 board_usb_msc_on_card_ready()
     *   把 FATFS 挂到 /sdcard（MOUNT_APP）。插电脑时 TinyUSB ATTACHED 事件切成 MOUNT_USB。 */
    esp_err_t msc_err = board_usb_msc_init();
    if (msc_err != ESP_OK) {
        ESP_LOGW(TAG, "USB MSC init failed (%s) —— U 盘功能不可用，SD 卡仍走本地",
                 esp_err_to_name(msc_err));
    }

    /* 板级初始化：按 board_devices.c 里的注册表顺序执行。
     * 关键设备（display/lvgl）失败才算致命；触摸/背光失败只降级，继续启动。 */
    esp_err_t board_err = board_init_all();

    /* ★★★ 2026-12-10 16:0x：**再打一次复位原因**。
     *   app_main 开头那行（第 508 行）在 USB CDC 枚举完成之前就打出去了，
     *   拔插 USB 冷启动时**物理上抓不到**（实测：冷启动日志第一条是 1.17s 的 ek79007）。
     *   这里在板级初始化之后（约 1.4s）补打一次，PC 无论何时连上都看得到。
     *   判据：POWERON=1（真冷启动） / USB=0x17（我或工具复位） / SW=3（esp_restart）。 */
    ESP_LOGI(TAG, "boot: reset_reason=%s [%d]  ← 1=POWERON 冷启动 / 0x17=USB 复位",
             reset_reason_str(esp_reset_reason()), (int)esp_reset_reason());
    if (board_err != ESP_OK) {
        ESP_LOGE(TAG, "关键板级设备失败 (%s) —— 3 秒后重启", esp_err_to_name(board_err));
        vTaskDelay(pdMS_TO_TICKS(3000));
        esp_restart();
    }

    if (!board_device_ok("gt911")) {
        ESP_LOGW(TAG, "触摸不可用：界面仍会显示，但无法交互");
    }

    /* ★ 2026-12-30：爱弥斯精灵包在启动时一次性读进 PSRAM。
     *   不能在页面回调（LVGL 任务）里 mmap/读 flash —— 会触发 cache_utils.c:114 断言崩溃。 */
    if (!pcmon_sprites_preload()) {
        ESP_LOGW(TAG, "aemeath sprite assets unavailable（PC 页将无小人）");
    }

    /* 三色快检（早期验证 MIPI 时序用，默认不做）
     * 需要排查时序/颜色时：menuconfig 打开 BOARD_DIAG_ENABLE，再放开这三行。
     *   board_diag_color_flash(0xFF0000, 250);
     *   board_diag_color_flash(0x00FF00, 250);
     *   board_diag_color_flash(0x0000FF, 250);
     */

    /* 生成的界面（AiDoGUI 导出） */
    if (ui_lock()) {
        aidogui_init();

        /* ★ 2026-12-10 23:4x：重新绑定（锁问题已修：回调走无锁入口）。
         *   只在运行时绑事件，不动 generated/ui_p4。 */
        if (aidogui_ui.screen1.blkSet != NULL) {
            lv_obj_add_event_cb(aidogui_ui.screen1.blkSet, settings_open_cb,
                                LV_EVENT_CLICKED, NULL);
        }

        /* ★ 2026-12-09：旧首页（调试表格 + 温度弧 + ledNet）已被新画布取代，
         *   那几条运行期修补（隐藏 ledNet / 加高 tblParam）随之作废，删掉。
         *   新首页 = 大时钟 + 音乐/设置 + 右上 WiFi/SD 图标。 */

        /* ★ 必须在初始化之后关掉 screen 的滚动：
         *   生成的代码把 screen 建成默认可滚动对象，手指拖动会让整个画面偏移，
         *   右边缘的控件（比如状态灯）会被裁掉看起来像"消失"。
         *   工具只能改组件的 scrolling，screen 本身不在组件树里，所以在这里补。 */
        lv_obj_t *scr = lv_screen_active();
        if (scr) {
            lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_scrollbar_mode(scr, LV_SCROLLBAR_MODE_OFF);
        }
        ui_unlock();
    }
    ESP_LOGI(TAG, "aidogui_init done (generated/ui_p4)");

    /* ---------------- 播放页（照出厂 demo 移植）+ 真频谱 ---------------- */
    /* 顺序很重要：先在 aidogui 屏上把 WAV 播放器 UI 建好（它用 lv_screen_active()），
     * 再新建一屏放播放页并切过去，这样两者互不干扰。 */
    /* 起播放任务，但**不自动播放**：由界面上的播放键控制（用户："改个开关"）。
     * 想开机自动放，就加一句 board_diag_player_start_audio(0);
     */
    board_diag_player_start_audio(-1);   /* 不自动播放；用界面播放键控制 */
    /* TF 卡热插拔（软件轮询；原理图上没有可用的卡检测脚，见 board_sd.c 顶部注释） */
    board_sd_hotplug_start();

    if (ui_lock()) {
        /* ★ 2026-12-12：按设置页保存的"深色模式"偏好决定初始主题（默认浅色）。 */
        ui_theme_set(settings_load_dark() ? &UI_THEME_DARK : &UI_THEME_LIGHT, NULL);
        /* ★ 2026-12-09：播放页换成 AiDoGUI 导出的界面（generated/ui_player）。
         *   旧的手写界面 components/player/player_page.c **保留不删**，需要时把下面
         *   两段对调即可切回（宏 UI_USE_AIDO_PLAYER 控制）。 */
#if UI_USE_AIDO_PLAYER
        /* ★ 2026-12-26：播放页换成新版式（复刻 design/web_player.html，整页在 ui_player 组件里自建，
         *   不再用 AiDoGUI 导出的 Player 屏）。开机仍停在主界面，点「音乐」才进播放页。 */
        ui_player_bind_init();
        s_player = ui_player_bind_root();
        if (s_player != NULL) {
            /* 三个控制键 + SPECTRUM 入口，回调走板级播放控制 */
            ui_player_bind_ctrl(aido_ctrl_prev, aido_ctrl_play, aido_ctrl_next, on_open_spectrum);
            ui_player_bind_set_track_handler(on_track_pick);
            /* 音量：拖条 → codec + NVS；开机把上次的值恢复到界面和 codec */
            ui_player_bind_set_volume_handler(on_volume);
            int vol = vol_load();
            ui_player_bind_set_volume(vol);
            board_audio_set_volume((uint8_t)vol);
            ESP_LOGI(TAG, "volume restored: %d%%", vol);
            s_player_ready = true;

            /* 主界面「音乐」→ 播放页；「设置」暂时没有页面，但按下也要有反馈。
             * ★ 只给 block 绑：图标/文字 label 默认不可点，点它们会穿透到父级 block，
             *   这样缩放的是整块而不是单个字（两边都绑会双重缩放）。 */
            if (aidogui_ui.screen1.blkMusic != NULL) {
                ui_player_bind_add_press_feedback(aidogui_ui.screen1.blkMusic);
                lv_obj_add_event_cb(aidogui_ui.screen1.blkMusic, nav_to_player,
                                    LV_EVENT_CLICKED, NULL);
            }
            if (aidogui_ui.screen1.blkSet != NULL) {
                ui_player_bind_add_press_feedback(aidogui_ui.screen1.blkSet);
                /* ★ 2026-12-10 23:4x：旧的 on_set_tap 已删（只打日志）。
                 *   设置入口统一由 settings_open_cb 处理，避免同一控件两个回调同时触发。 */
            }
            if (aidogui_ui.screen1.blkBili != NULL) {
                /* ★ 2026-12-15：首页「热搜」方块 → B站热搜页（B站小电视图标） */
                ui_player_bind_add_press_feedback(aidogui_ui.screen1.blkBili);
                lv_obj_add_event_cb(aidogui_ui.screen1.blkBili, bili_open_cb,
                                    LV_EVENT_CLICKED, NULL);
            }
            if (aidogui_ui.screen1.blkHF != NULL) {
                /* ★ 2026-12-21：首页「开源榜」方块 → HuggingFace Trending 页 */
                ui_player_bind_add_press_feedback(aidogui_ui.screen1.blkHF);
                lv_obj_add_event_cb(aidogui_ui.screen1.blkHF, hf_open_cb,
                                    LV_EVENT_CLICKED, NULL);
            }
            if (aidogui_ui.screen1.blkAI != NULL) {
                /* ★ 2026-12-21：首页「AI榜」方块 → 国内 AI 产品榜页（AICPB） */
                ui_player_bind_add_press_feedback(aidogui_ui.screen1.blkAI);
                lv_obj_add_event_cb(aidogui_ui.screen1.blkAI, ai_open_cb,
                                    LV_EVENT_CLICKED, NULL);
            }
            if (aidogui_ui.screen1.blkPC != NULL) {
                /* 2026-12-28：首页「PC监控」方块 → PC VITALS 遥测页（/metrics JSON） */
                ui_player_bind_add_press_feedback(aidogui_ui.screen1.blkPC);
                lv_obj_add_event_cb(aidogui_ui.screen1.blkPC, pcmon_open_cb,
                                    LV_EVENT_CLICKED, NULL);
            }
            /* ★ 底部上划返回（播放页）：新版播放页 root 是常驻屏，手势层常驻；
             *   首页上滑会被 gesture_player_back 的屏幕判断挡掉，只有播放页才生效。
             *   （新版式没有左上角返回键，返回统一走上滑手势。） */
            ui_back_gesture_attach(s_player, gesture_player_back);
        }
#else
        s_player = player_page_create(NULL);
        if (s_player != NULL) {
            /* ★ 频谱页**不在启动时创建**：它要 84 个对象，会占内部 RAM，
             *   而 SD 的 DMA 缓冲只能用内部 RAM（之前就是这样把读卡搞坏的）。
             *   改成第一次按按钮时再建。 */
            player_page_set_viz_cb(s_player, on_open_spectrum);
            player_page_set_ctrl_cb(s_player, on_player_ctrl);
            s_player_ready = true;
        }
#endif
        ui_unlock();
    }

    if (s_player_ready) {
        spectrum_gen_init(BOARD_AUDIO_SAMPLE_RATE);
        board_audio_set_tap(on_pcm_tap);
        lv_timer_create(player_spec_tick, 20, NULL);
        /* ★ 优先级 1（原 4）：FFT 高于播放任务时会把它饿死 ⇒ 进频谱页就停歌。
         *   FFT 是"尽力而为"，晚一帧无所谓，音频不能。 */
        xTaskCreatePinnedToCore(audio_fft_task, "fft", 4096, NULL, 1, NULL, 1);   /* 50fps：渲染 16ms + FFT 在另一个核 */

        ESP_LOGI(TAG, "player page up, spectrum tap armed");
    } else {
        ESP_LOGE(TAG, "player page create failed");
    }

    /* 动画压力测试：board_diag_stress_boxes()，用 CONFIG_BOARD_DIAG_STRESS_BOXES 打开 */

    /* WiFi（非阻塞；SSID 为空则不启动，顶栏显示"WiFi 未配置"） */
    /* SSID 为空也调用：只初始化栈、不自动连（用户在设置里手动选网络） */
    esp_err_t err = net_wifi_start(CONFIG_APP_WIFI_SSID, CONFIG_APP_WIFI_PASSWORD);
    ESP_LOGI(TAG, "net_wifi_start -> %s", esp_err_to_name(err));

    /* B站热搜后台任务：等 WiFi 连上才开抓（任务内部自己等，不阻塞开机） */
    bili_start();
    /* ★ 2026-12-21：开源 AI 热榜（HF Trending，hf-mirror）—— 与 bili 共用 net_gate 串行 TLS */
    hf_start();
    /* ★ 2026-12-21：国内 AI 产品榜（AICPB，aicpb.com）—— 第 3 个 HTTPS 任务，共用 net_gate；首拉错峰 15s */
    ai_rank_start();
    /* ★ 2026-12-28：PC 监控遥测任务（等 WiFi，页面可见时 1Hz 拉 /metrics） */
    pcmon_net_start();

    xTaskCreate(net_status_task, "net_status", 4096, NULL, 3, NULL);
    xTaskCreate(clock_task, "clock", 3072, NULL, 2, NULL);
    /* ★ 临时诊断（2026-12-10）：让板子把 framebuffer 通过 USB 串口吐出来，
     *   这样我能看到**真机渲染**，不用再靠模拟器/画布截图猜。看完删掉这行。 */
    /* ★ 真机截图：临时打开（每次开机 15s 后把 3 个 framebuffer 各吐一遍，约 3.6MB）。
     *   平时关掉，需要看真机画面时取消注释、烧一版，用 tools/fb_capture.py 接收。 */
    // xTaskCreate(fb_dump_task, "fbdump", 4096, NULL, 1, NULL);


    /* 抓图任务**不启动**：400KB 走 USB 会抢带宽、拖住界面（用户："一直卡着不动"）。
     * 需要看真面板时再临时打开。 */

    /* 诊断任务（fps / 触摸探针）——默认关闭，Kconfig 打开后才会真的起任务 */
    board_diag_start();

    /* ★★★ 2026-12-10 16:3x：**复位原因挂在第一次心跳上**。
     *   独立任务试过 4s / 12s 都没打出来（怀疑 xTaskCreate 失败），而这条心跳日志
     *   从开机到现在**从没丢过一行** ⇒ 挂在它身上最可靠。
     *   判据：1=POWERON 真冷启动 / 11=USB 复位 / 3=SW。 */
    bool first_alive = true;
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(10000));
        if (first_alive) {
            first_alive = false;
            ESP_LOGI(TAG, "alive, free heap = %u KB | internalDMA=%u KB min=%u KB | BOOT: reset_reason=%s [%d]",
                     (unsigned)(esp_get_free_heap_size() / 1024),
                     (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA) / 1024),
                     (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA) / 1024),
                     reset_reason_str(esp_reset_reason()), (int)esp_reset_reason());
        } else {
            ESP_LOGI(TAG, "alive, free heap = %u KB | internalDMA=%u KB min=%u KB",
                     (unsigned)(esp_get_free_heap_size() / 1024),
                     (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA) / 1024),
                     (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA) / 1024));
        }
    }
}
