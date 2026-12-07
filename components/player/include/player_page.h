/**
 * @file player_page.h
 * @brief 播放页（纯代码绘制的 LVGL 页面，不走 AiDoGUI 画布）
 *
 * 为什么不走画布：
 *   1) 画布工程已丢失（HANDOFF Open Questions §6），暂时无法编辑；
 *   2) 环形频谱是自定义 draw 回调，画布本来就表达不了。
 *
 * 布局（1024×600，横屏）：
 *   ┌──────────────────────────────────────────┐
 *   │ Music                          23:47     │  56px 顶栏
 *   │        ╭───────╮   NOW PLAYING           │
 *   │       │  圆封面  │   REMEMBER (48px)      │
 *   │       │ +环绕环  │   SawanoHiroyuki[nZk]  │
 *   │        ╰───────╯   ▓▓▓▓░░░░░ 01:58/05:09 │
 *   │                     ◁   ▶   ▷   vol ──   │
 *   ├──────────────────────────────────────────┤
 *   │   Music    Clock    Weather   Settings   │  底部导航
 *   └──────────────────────────────────────────┘
 */
#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 在当前活动屏幕上创建播放页
 * @param parent 父对象；传 NULL 用 lv_screen_active()
 * @return 页面根对象
 */
lv_obj_t *player_page_create(lv_obj_t *parent);

/**
 * @brief 带缩放系数的创建（按出厂 demo 的数字整体放大）
 * @param scale 1.0 = demo 原始尺寸；1.6 / 2.0 用于 1024×600 这种大屏
 * @note  字号是点阵字体，不能随比例连续缩放，按档位切换（12/16、18/24、24/48）
 */
lv_obj_t *player_page_create_ex(lv_obj_t *parent, float scale);

/** 更新曲目信息（ASCII 安全：字库缺字会变方块，所以只传库里有的字符） */
void player_page_set_track(lv_obj_t *page, const char *title, const char *artist,
                           uint32_t pos_sec, uint32_t total_sec);

/** 进度条（0..1000，千分比） */
void player_page_set_progress(lv_obj_t *page, uint32_t permille);

/** 喂频谱数据（0..255 × n），转发给内部环 */
void player_page_set_spectrum(lv_obj_t *page, const uint8_t *vals, int n);

/** 照出厂 demo 排布喂 4 个频带（20 根镜像 40 段） */
void player_page_set_bands4(lv_obj_t *page, const uint8_t bands[4]);

/** ★ 用 48 个真实频带驱动环（代替 4 带）。
 *  4 带只有 4 个自由度，铺到 24 段必然是"4 级台阶"（用户说的"阶梯"）；
 *  48 个 bin 才有真实的连续起伏。 */
void player_page_set_bins48(lv_obj_t *page, const uint8_t *bins, int n);

/**
 * @brief 换封面图（专辑图）
 * @param src 传给 lv_image_set_src 的东西：
 *            - `&img_lv_demo_music_cover_1`（内置资源，编译期就有的 ARGB 图）
 *            - `"S:/music/001.jpg"`（文件路径）—— 需要 ① 打开 LV_USE_FS_* 给盘符
 *              ② 注册解码器（工程里已有 esp_lv_decoder + esp_new_jpeg）
 *            - NULL → 回到内置默认图
 * @note  只有这一个接口：LVGL 本来就能直接吃路径，不需要我们再包一层解码。
 */
void player_page_set_cover_src(lv_obj_t *page, const void *src);

/** 控制键动作：0=上一首 1=播放/暂停 2=下一首 */
typedef void (*player_ctrl_cb_t)(int action);

/** 注册控制键回调（固件里接到 board_diag_player_*；模拟器不注册 = 点了没反应） */
void player_page_set_ctrl_cb(lv_obj_t *page, player_ctrl_cb_t cb);

/** 右上角"频谱"按钮的回调（固件里用来切到全屏频谱页） */
void player_page_set_viz_cb(lv_obj_t *page, void (*cb)(void));

/** 拿内部的环对象（调试用，可 NULL） */
lv_obj_t *player_page_get_ring(lv_obj_t *page);

/**
 * @brief 设封面缩放（出厂用 LV_SCALE_NONE + 低音值 0..76 ⇒ 256..332）
 *        低音为 0 时是 256（1.00×，不重采样）；放大后需要抗锯齿，否则出锯齿。
 */
void player_page_set_cover_scale(lv_obj_t *page, uint16_t scale256);

#ifdef __cplusplus
}
#endif
