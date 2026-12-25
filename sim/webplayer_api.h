/*
 * webplayer_api.h — p4_sim_webplayer 的对外接口（模拟器设计稿 ↔ 板端调用侧）
 *
 * 分两类：
 *   1) 事件回调 webplayer_set_handlers()：只上报用户操作（不替调用方改状态），
 *      对应板端 ui_player_bind_ctrl / volume handler 的思路；
 *      某个回调留 NULL 时，该项退回模拟器内置演示行为（方便单独点着玩）。
 *   2) 状态 setter webplayer_set_*()：外部把真实播放状态同步到界面（播放/暂停、
 *      进度、音量、静音、随机/循环、当前曲目）+ 小窗口频谱 48 bins。
 *
 * 注意：回调都在 LVGL 线程里执行，别在里面做耗时操作。
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*webplayer_void_fn)(void);

typedef struct {
    webplayer_void_fn on_prev;
    webplayer_void_fn on_play;          /* 点播放键（只上报；显示由 webplayer_set_playing 改） */
    webplayer_void_fn on_next;
    webplayer_void_fn on_spec;          /* 点 SPECTRUM 或小窗口频谱 */
    void (*on_shuffle)(bool on);        /* 想切到的状态（!当前） */
    void (*on_repeat)(bool on);
    void (*on_mute)(bool muted);
    void (*on_volume)(int pct, bool final); /* 0..100；final=true 松手（可写 NVS） */
    void (*on_seek)(int ms, bool final);    /* 拖动进度，毫秒 */
    void (*on_track)(int idx);              /* 点歌单行，0 起 */
} webplayer_handlers_t;

/* 绑定事件回调；传 NULL 或留空字段 = 该操作走内置演示逻辑 */
void webplayer_set_handlers(const webplayer_handlers_t *h);

/* ---------------- 状态 → 界面 ---------------- */
void webplayer_set_playing(bool playing);
void webplayer_set_progress(uint32_t cur_ms, uint32_t total_ms); /* total=0 → 0:00 / --:-- */
void webplayer_set_volume(int pct);                              /* 0..100 */
void webplayer_set_muted(bool muted);
void webplayer_set_shuffle(bool on);
void webplayer_set_repeat(bool on);
/* name = 文件名去扩展名（UTF-8，可含 " - " 自动分艺术家/歌名）；idx<0 不显示序号 */
void webplayer_set_song(const char *name, int idx, int total);

/* ---------------- 小窗口频谱数据（板端 spectrum_gen_step 的 48 bins，0..255） ---------------- */
void webplayer_bins_set(const uint8_t *bins48);
void webplayer_bins_clear(void);

#ifdef __cplusplus
}
#endif
