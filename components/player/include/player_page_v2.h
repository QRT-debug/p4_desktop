/**
 * @file player_page_v2.h
 * @brief 播放页 v2（左右分栏布局，深色，纯代码绘制）
 *
 * 为什么重写 v1：
 *   v1 是照 480x272 的出厂 demo 等比放大到 1024x600 的，结果元素之间全空开、
 *   环绕立方块变得粗糙、白色卡片在暗环境刺眼。
 *   1024x600 是横屏 16:9 附近，正确的做法是**左右分栏**：
 *     左：260 圆形封面 + 环绕频谱
 *     右：歌名/歌手/流派 + 进度条 + 时间
 *     底：上一首 / 播放 / 下一首 / 音量
 */
#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

lv_obj_t *player_page_v2_create(lv_obj_t *parent);

/* 曲目信息（title 可为中文，走 cn18 字库） */
void player_page_v2_set_track(lv_obj_t *page, const char *title, const char *artist, const char *genre);

/* 进度 0..1000（千分比） */
void player_page_v2_set_progress(lv_obj_t *page, uint32_t permille);

/* 时间文本，如 "01:58" / "05:09" */
void player_page_v2_set_times(lv_obj_t *page, const char *cur, const char *total);

/* 四段频谱 0..255（旧的 4 段镜像排布） */
void player_page_v2_set_bands4(lv_obj_t *page, const uint8_t bands[4]);

/* ★ 48 段独立频谱（与全屏频谱页同一条数据路径，柱子更细腻） */
void player_page_v2_set_bins48(lv_obj_t *page, const uint8_t *bins, int n);

/* 控制按钮回调；nullptr 时按钮只做视觉反馈 */
typedef void (*player_v2_ctrl_cb_t)(int action);   /* 0=prev 1=play/pause 2=next */
void player_page_v2_set_ctrl_cb(lv_obj_t *page, player_v2_ctrl_cb_t cb);

/* 进度条被点击/拖动；permille = 0..1000。拖动过程中会连续回调 ⇒ 实现方可做"松手才 seek" */
typedef void (*player_v2_seek_cb_t)(uint32_t permille, bool released);
void player_page_v2_set_seek_cb(lv_obj_t *page, player_v2_seek_cb_t cb);

/* 切播放/暂停图标（true=正在播放 ⇒ 显示暂停图标） */
void player_page_v2_set_playing(lv_obj_t *page, bool playing);

/* 点击封面外的频谱环 → 进全屏频谱（入口在页内，桌面上不再单独放"频谱"图标） */
typedef void (*player_v2_viz_cb_t)(void);
void player_page_v2_set_viz_cb(lv_obj_t *page, player_v2_viz_cb_t cb);

/* 直接控制音量条显示/隐藏（正常由点图标触发；此处供演示与外部状态同步） */
void player_page_v2_set_volume_visible(lv_obj_t *page, bool visible);

#ifdef __cplusplus
}
#endif
