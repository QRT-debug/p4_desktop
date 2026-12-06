/*
 * ui.h — 界面层对外 API（板子与 PC 模拟器共用）
 *
 * ★ 这一个组件同时被两处编译：
 *     - 板子：components/ui → 由 main/main.c 调用（在 esp_lv_adapter_lock 内）
 *     - PC ：sim/CMakeLists.txt 直接编这里的 .c（无锁概念）
 *   ⇒ 组件内**不碰任何板级/SDL/ESP-IDF API**，只用 LVGL。
 *
 * 锁的约定：ui_* 系列函数内部不加锁，由调用方负责（板子侧必须在
 * `esp_lv_adapter_lock()` 保护的临界区里调用；PC 侧无锁可直接调）。
 */
#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------- 生命周期 ---------------- */

/** @brief 构建外壳（顶栏 + 内容区 + 底部导航）并显示首页；调用方负责 LVGL 锁 */
void ui_start(void);

/* ---------------- 顶栏内容 ---------------- */

/** @brief 顶栏右侧状态文字（NULL 表示留空）——WiFi/电量等 */
void ui_set_status(const char *text);

/** @brief 读最近一次设置的顶栏状态（页面里要显示网络信息时用），返回空串表示无 */
const char *ui_status_text(void);

/** @brief 顶栏中间时间 "HH:MM"（NULL 显示 "--:--"）；同时通知当前页面 */
void ui_set_clock(const char *hhmm);

/** @brief 读最近一次设置的时间（永不为 NULL，未设置时是 "--:--"） */
const char *ui_clock_text(void);

/* ---------------- 页面切换 ---------------- */

/** @brief 切到第 index 页（越界忽略）。页面内容会被销毁重建 */
void ui_goto(int index);

/** @brief 当前页序号（-1 表示正在重建中） */
int ui_page_index(void);

/** @brief 页面总数（等于底部导航项数） */
int ui_page_count(void);

/* ---------------- 内容区尺寸（页面里算布局用） ---------------- */

/** @brief 内容区可用宽（已扣左右边距）。
 *  ★ 不要用 lv_obj_get_content_width(parent) —— 页面刚建时 LVGL 还没跑 layout，
 *    那个值会是 0，卡片会被算成 0×0 而完全看不见。 */
int32_t ui_content_width(void);

/** @brief 内容区可用高（已扣顶栏、导航栏与上下边距） */
int32_t ui_content_height(void);

/* ---------------- 可选：板级功能挂钩 ---------------- */

/** @brief 背光调节请求（0~100）。
 *  UI 只管发请求，真正调硬件由板子侧注册；模拟器不注册则只更新界面数值。 */
typedef void (*ui_backlight_fn)(uint8_t percent);
void ui_set_backlight_handler(ui_backlight_fn fn);

/** @brief 当前滑杆值（页面重建时用它恢复位置） */
uint8_t ui_backlight_value(void);

/** @brief 请求设背光 0~100（页面里的滑杆调它） */
void ui_backlight_set(uint8_t percent);

#ifdef __cplusplus
}
#endif
