#pragma once

#include "lvgl.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * 播放页（新版式，复刻 design/web_player.html @1024x600）的绑定层。
 * 界面全部在本组件内用 LVGL 代码搭建（不再依赖 AiDoGUI 导出的 player 屏）。
 */

/* 创建播放器界面（只建屏幕，不加载）；重复调用安全 */
void ui_player_bind_init(void);

/* 播放器界面的根对象（屏幕）；创建前为 NULL */
lv_obj_t *ui_player_bind_root(void);

/* 绑定三个控制键 + SPECTRUM 入口；传 NULL 表示不绑 */
void ui_player_bind_ctrl(void (*prev_fn)(void), void (*play_fn)(void),
                         void (*next_fn)(void), void (*spec_fn)(void));

/* 点歌单某一行（0 起）时的回调；不设则只高亮 */
void ui_player_bind_set_track_handler(void (*fn)(int idx));

/* 更新播放键外观（播放中显示 ⏸，停着显示 ▶） */
void ui_player_bind_set_playing(bool playing);

/* 设置音量 0~100：同时改填充条宽度和滑块圆点位置（不碰音频，纯显示） */
void ui_player_bind_set_volume(int pct);

/**
 * @brief 注册音量变化回调：用户点/拖音量条时调
 * @param pct   0~100
 * @param final true = 松手（这一下结束了，可以写 NVS）；false = 还在拖
 * @note  回调在 LVGL 线程里跑，内部别做耗时的事（写 flash / 长 I2C 会卡住渲染）。
 */
void ui_player_bind_set_volume_handler(void (*fn)(int pct, bool final));

/**
 * @brief 设置当前曲目（大标题 + 艺术家 + 路径 + 序号 + 歌单高亮）
 * @param name   歌名（UTF-8，不含 .wav；可含 " - " 自动分艺术家/歌名）；NULL/空串 → NO TRACK
 * @param idx    当前曲目号（0 起），<0 或 total<=0 → 不显示序号
 * @param total  曲目总数
 * @note  标题/艺术家按缓存完整字符串比较，重复调用无变化不重排。
 */
void ui_player_bind_set_song(const char *name, int idx, int total);

/**
 * @brief 设置当前曲目的 WAV 元信息（左栏 SPECS 用）；0 表示未知 → 显示 --
 */
void ui_player_bind_set_track_meta(uint32_t dur_ms, uint32_t size_kb, int rate, int bits, int ch);

/**
 * @brief 设置播放进度（毫秒）：改填充条宽度、圆点位置、左右时间
 * @note  total_ms 传 0 表示"还不知道总长" ⇒ 右边显示 `--:--`、进度归零
 */
void ui_player_bind_set_progress(uint32_t cur_ms, uint32_t total_ms);

/**
 * @brief 填/更新歌单第 idx 行（最多 24 行；行按需创建）
 * @param dur_ms 时长毫秒；0 → 显示 --
 */
void ui_player_bind_queue_set_row(int idx, const char *name, uint32_t dur_ms);

/* 顶栏时钟（"HH:MM"） */
void ui_player_bind_set_clock(const char *hhmm);

/**
 * @brief 小窗口 24 柱频谱数据（板端 spectrum_gen_step 的 48 bins，0..255）
 * @note  界面内部做 48→24 插值 + 逐帧平滑 + 峰值保持；不调用时显示静默柱
 */
void ui_player_bind_set_bins(const uint8_t *bins48);

/**
 * @brief 给任意对象加"按下缩小 + 阴影、松手弹回"的触摸反馈（首页方块也在用）
 * @note  只在 block/按钮这类**自己就是点击目标**的对象上加。
 */
void ui_player_bind_add_press_feedback(lv_obj_t *btn);

#ifdef __cplusplus
}
#endif
