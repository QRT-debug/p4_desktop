/*
 * ui.h — 界面层（板子与 PC 模拟器共用）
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

/** @brief 构建并显示主界面（清空当前屏后重建；调用方负责 LVGL 锁） */
void ui_start(void);

/** @brief 更新顶栏右侧的状态文字（NULL 表示留空），用于 WiFi/电量等 */
void ui_set_status(const char *text);

/** @brief 更新顶栏中间的时间（"HH:MM"；NULL 显示占位 "--:--"） */
void ui_set_clock(const char *hhmm);

#ifdef __cplusplus
}
#endif
