/*
 * ui_page.h — 页面接口
 *
 * ★ 一个页面 = 一个 .c 文件 + 一个 ui_page_t 常量。
 *   加页面只需三步：写 page_xxx.c → 在 ui_main.c 的 s_pages[] 里加一项
 *   → 在 CMakeLists.txt 的 SRCS 里加一行。外壳代码不用动。
 *
 * build() 收到的 parent 是"内容区容器"：已被清空、已扣掉顶栏和导航栏，
 * 尺寸就是可用区域，所以页面内坐标一律从 (0,0) 开始算。
 */
#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    /** 底部导航上显示的文字（中文，建议 2 字） */
    const char *name;

    /** 构建页面内容；parent 已清空，尺寸 = 内容区 */
    void (*build)(lv_obj_t *parent);

    /** 可选：时间变化时回调（"HH:MM"，永不为 NULL）。
     *  只在该页存活期间调用；离开页面后不会再调。 */
    void (*on_clock)(const char *hhmm);

    /** 可选：顶栏状态变化时回调（WiFi 等）。同上，只在存活期间调用。 */
    void (*on_status)(const char *text);
} ui_page_t;

/* 各页面（页面自己在 .c 末尾定义） */
extern const ui_page_t ui_page_home;
extern const ui_page_t ui_page_media;
extern const ui_page_t ui_page_clock;
extern const ui_page_t ui_page_set;

#ifdef __cplusplus
}
#endif
