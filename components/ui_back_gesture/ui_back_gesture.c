/**
 * @file    ui_back_gesture.c
 * @brief   底部上划返回（照微雪 phone 例程 esp_brookesia 的手势判据与指示条）
 *
 * 参考值（ref/waveshare-7b/.../stylesheets/1024_600/dark/gesture_data.hpp）：
 *   vertical_edge=20, direction_vertical=50, direction_angle=60, duration_short_ms=800
 *   底部指示条：高 10 / 最大宽 50% / 圆角 5 / 底 #1A1A1A + 白内条 / 拖动时随距离长出来
 * 实现只取"短促上划 = 返回"这一条（phone 例程里它对应回主页）；长按上划(最近任务)没做。
 */
#include "ui_back_gesture.h"

#include <string.h>

#define EDGE_H       20   /* 起点必须落在底部 20px 内 */
#define DIST_MIN     50   /* 上划至少 50px 才算 */
#define DUR_SHORT_MS 800  /* 必须在 800ms 内完成 */

struct ui_back_gesture_handle
{
    ui_back_gesture_cb_t cb;
    lv_obj_t *strip;
    lv_obj_t *track;
    lv_obj_t *fill;
    int32_t   w_max;
    int32_t   start_x;
    int32_t   start_y;
    uint32_t  t0;
    bool      dragging;
    bool      enabled;
};

typedef struct ui_back_gesture_handle bg_gest_t;

static void fill_set(bg_gest_t *g, int32_t pct)   /* pct: 0..1000 */
{
    if (pct < 0)    pct = 0;
    if (pct > 1000) pct = 1000;
    int32_t w = (g->w_max - 4) * pct / 1000;
    if (w < 1)
    {
        lv_obj_add_flag(g->fill, LV_OBJ_FLAG_HIDDEN);
    }
    else
    {
        lv_obj_remove_flag(g->fill, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_width(g->fill, w);
    }
}

static void strip_cb(lv_event_t *e)
{
    bg_gest_t *g = (bg_gest_t *)lv_event_get_user_data(e);
    lv_event_code_t code = lv_event_get_code(e);

    if (!g->enabled)
    {
        return;
    }

    if (code == LV_EVENT_PRESSED)
    {
        lv_indev_t *indev = lv_indev_active();
        if (indev == NULL)
        {
            return;
        }
        lv_point_t p;
        lv_indev_get_point(indev, &p);
        g->start_x = p.x;
        g->start_y = p.y;
        g->t0 = lv_tick_get();
        g->dragging = true;
        fill_set(g, 0);
        lv_obj_remove_flag(g->track, LV_OBJ_FLAG_HIDDEN);
    }
    else if (code == LV_EVENT_PRESSING)
    {
        if (!g->dragging)
        {
            return;
        }
        lv_indev_t *indev = lv_indev_active();
        if (indev == NULL)
        {
            return;
        }
        lv_point_t p;
        lv_indev_get_point(indev, &p);
        int32_t dy = g->start_y - p.y;
        fill_set(g, dy < 0 ? 0 : (dy * 1000 / DIST_MIN));
    }
    else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST)
    {
        if (!g->dragging)
        {
            return;
        }
        g->dragging = false;
        lv_obj_add_flag(g->track, LV_OBJ_FLAG_HIDDEN);
        fill_set(g, 0);

        if (code != LV_EVENT_RELEASED)
        {
            return;
        }
        lv_indev_t *indev = lv_indev_active();
        if (indev == NULL)
        {
            return;
        }
        lv_point_t p;
        lv_indev_get_point(indev, &p);
        int32_t dy = g->start_y - p.y;
        int32_t dx = p.x - g->start_x;
        if (dx < 0)
        {
            dx = -dx;
        }
        uint32_t dur = lv_tick_elaps(g->t0);
        if (dy >= DIST_MIN && dx <= dy && dur <= DUR_SHORT_MS && g->cb != NULL)
        {
            g->cb();
        }
    }
}

static void gesture_on_page_deleted(lv_event_t *e)
{
    bg_gest_t *g = (bg_gest_t *)lv_event_get_user_data(e);
    if (g == NULL)
    {
        return;
    }
    /* 页面根被删时要连手势层一起删（挂的是 lv_layer_top，不是 page_root 的子对象） */
    if (g->track != NULL)
    {
        lv_obj_delete(g->track);
    }
    if (g->strip != NULL)
    {
        lv_obj_delete(g->strip);
    }
    lv_free(g);
}

void ui_back_gesture_enable(ui_back_gesture_handle_t *h, bool en)
{
    if (h == NULL || h->strip == NULL)
    {
        return;
    }
    h->enabled = en;
    if (en)
    {
        lv_obj_remove_flag(h->strip, LV_OBJ_FLAG_HIDDEN);
    }
    else
    {
        lv_obj_add_flag(h->strip, LV_OBJ_FLAG_HIDDEN);
        if (h->track != NULL)
        {
            lv_obj_add_flag(h->track, LV_OBJ_FLAG_HIDDEN);
        }
        h->dragging = false;
    }
}

ui_back_gesture_handle_t *ui_back_gesture_attach(lv_obj_t *page_root, ui_back_gesture_cb_t on_back)
{
    if (page_root == NULL)
    {
        return NULL;
    }
    int32_t scr_w = lv_obj_get_width(lv_layer_top());
    int32_t scr_h = lv_obj_get_height(lv_layer_top());
    if (scr_w <= 0 || scr_h <= 0)
    {
        return NULL;
    }

    bg_gest_t *g = (bg_gest_t *)lv_malloc(sizeof(bg_gest_t));
    if (g == NULL)
    {
        return NULL;
    }
    memset(g, 0, sizeof(*g));
    g->cb = on_back;
    g->enabled = true;
    g->w_max = scr_w / 2;
    if (g->w_max < 40)
    {
        g->w_max = 40;
    }

    lv_obj_t *top = lv_layer_top();

    /* 指示条轨道（底 #1A1A1A，高 10，圆角 5，贴底上方 10px，居中） */
    lv_obj_t *track = lv_obj_create(top);
    lv_obj_remove_style_all(track);
    lv_obj_set_size(track, g->w_max, 10);
    lv_obj_set_pos(track, (scr_w - g->w_max) / 2, scr_h - 10 - 10);
    lv_obj_set_style_radius(track, 5, 0);
    lv_obj_set_style_bg_color(track, lv_color_hex(0x1A1A1A), 0);
    lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
    lv_obj_remove_flag(track, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(track, LV_OBJ_FLAG_HIDDEN);
    g->track = track;

    lv_obj_t *fill = lv_obj_create(track);
    lv_obj_remove_style_all(fill);
    lv_obj_set_pos(fill, 2, 2);
    lv_obj_set_size(fill, 1, 6);
    lv_obj_set_style_radius(fill, 3, 0);
    lv_obj_set_style_bg_color(fill, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(fill, LV_OPA_COVER, 0);
    lv_obj_remove_flag(fill, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    g->fill = fill;

    /* 底部识别带（透明，盖在最上层） */
    lv_obj_t *strip = lv_obj_create(top);
    lv_obj_remove_style_all(strip);
    lv_obj_set_size(strip, scr_w, EDGE_H);
    lv_obj_set_pos(strip, 0, scr_h - EDGE_H);
    lv_obj_set_style_bg_opa(strip, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(strip, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(strip, LV_OBJ_FLAG_SCROLLABLE);
    g->strip = strip;

    lv_obj_add_event_cb(strip, strip_cb, LV_EVENT_PRESSED, g);
    lv_obj_add_event_cb(strip, strip_cb, LV_EVENT_PRESSING, g);
    lv_obj_add_event_cb(strip, strip_cb, LV_EVENT_RELEASED, g);
    lv_obj_add_event_cb(strip, strip_cb, LV_EVENT_PRESS_LOST, g);

    /* 页面销毁 → 手势层跟着销毁 */
    lv_obj_add_event_cb(page_root, gesture_on_page_deleted, LV_EVENT_DELETE, g);
    return g;
}
