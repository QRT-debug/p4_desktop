#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 创建 AiDoGUI 导出的播放器界面（只建屏幕，不加载） */
void ui_player_bind_init(void);

/* 播放器界面的根对象（屏幕）；创建前为 NULL */
lv_obj_t *ui_player_bind_root(void);

/* 绑定三个控制键 + SPECTRUM 入口；传 NULL 表示不绑 */
void ui_player_bind_ctrl(void (*prev_fn)(void), void (*play_fn)(void),
                         void (*next_fn)(void), void (*spec_fn)(void));

/* 更新播放键外观（播放中压暗，表示再按是暂停） */
void ui_player_bind_set_playing(bool playing);

/* 设置音量 0~100：同时改填充条宽度和滑块圆点位置（不碰音频，纯显示） */
void ui_player_bind_set_volume(int pct);

/**
 * @brief 注册音量变化回调：用户点/拖音量条时调
 * @param pct   0~100
 * @param final true = 松手（这一下结束了，可以写 NVS）；false = 还在拖（每帧都会来）
 * @note  回调在 LVGL 线程里跑，内部别做耗时的事（写 flash / 长 I2C 会卡住渲染）。
 */
void ui_player_bind_set_volume_handler(void (*fn)(int pct, bool final));

/**
 * @brief 设置当前曲目（播放页大标题 + 副标题），播放/切歌时由 main 的定时器轮询调用
 * @param name   歌名（UTF-8，不含扩展名）；NULL/空串 → 显示 NO TRACK
 * @param idx    当前曲目号（0 起），<0 或 total<=0 → 不显示序号
 * @param total  曲目总数
 * @note  ★ 画布导出的 song 字体只有 "Inferno" 6 个字母、不能写任意歌名 ⇒ 首次调用时
 *           把标题换成本组件自带的 28px 全量字体 ui_player_song_28（见 fonts/）。
 *           副行 artist/album 也换成内置 Montserrat（画布字体是字面子集，同样缺字）。
 *           文字没变不重设（避免 250ms 一次无谓重排/重绘）。
 */
void ui_player_bind_set_song(const char *name, int idx, int total);

/**
 * @brief 设置播放进度（毫秒）：改填充条宽度、圆点位置、左右两个时间标签
 * @note  total_ms 传 0 表示"还不知道总长" ⇒ 右边显示 `--:--`、进度归零
 */
void ui_player_bind_set_progress(uint32_t cur_ms, uint32_t total_ms);

/**
 * @brief 给任意对象加"按下缩小 + 阴影、松手弹回"的触摸反馈（播放页那套手感）
 * @note  只在 block/按钮这类**自己就是点击目标**的对象上加；
 *        子 label 若不点击会自然穿透到父级，别两边都加（会双重缩放）。
 */
void ui_player_bind_add_press_feedback(lv_obj_t *btn);

#ifdef __cplusplus
}
#endif
