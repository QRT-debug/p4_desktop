/*
 * AiDoGUI 导出的播放器界面（generated/ui_player）的绑定层。
 *
 * 为什么需要这一层：
 *   generated/ui_player 和 generated/ui_p4 都会导出 aidogui_p_objects.h / ui.h，
 *   同名头文件同时暴露给 main 会撞。这里把 ui_player 的 include 路径设为
 *   **私有**（PRIV_INCLUDE_DIRS），只对外暴露本文件的两个函数。
 *
 * ★ 2026-12-09 符号冲突：生成目录里所有 aidogui_ 已批量改成 aidogui_p_，
 *   和 ui_p4（时钟首页）彻底隔离。**重新导出后要重跑**
 *   tools/fix_ui_player_symbols.py，否则又会 multiple definition。
 */

#include "ui_player_bind.h"
#include "esp_log.h"
#include "aidogui_ui.h"
#include <stdio.h>
#include <string.h>           /* 单一导出：Screen1 + Player（generated/ui_p4） */

static void (*s_prev)(void);
static void (*s_play)(void);
static void (*s_next)(void);
static void (*s_spec)(void);
#define VOL_DOT 14              /* 圆点直径：和画布 volDot 一致 */
#define PROG_KNOB 20            /* 进度圆点直径：画布 knob 是 20×20 */
static lv_obj_t *s_play_icon;   /* 播放键上的矢量图标（▶ / ⏸） */
static lv_obj_t *s_vol_track;   /* 画布导出的音量轨道（160×3） */
static lv_obj_t *s_vol_fill;    /* 画布导出的音量填充条（宽度=音量） */
static lv_obj_t *s_vol_dot;     /* 音量滑块圆点（运行时新建，见 vol_apply） */
static lv_obj_t *s_vol_hit;     /* 音量的触摸命中区（36px 高，透明） */
static int       s_vol_dot_size = VOL_DOT;   /* 圆点当前直径（按下 18、松手 14） */
static int       s_vol_pct = 50;
static void    (*s_vol_cb)(int pct, bool final);   /* 最后一次决定时 final=true */

static lv_obj_t *s_prog_track;  /* 进度轨道（470×3） */
static lv_obj_t *s_prog_fill;   /* 已播进度条 */
static lv_obj_t *s_prog_knob;   /* 进度圆点 */
static lv_obj_t *s_prog_t1;     /* 当前时间 */
static lv_obj_t *s_prog_t2;     /* 总时长 */

LV_FONT_DECLARE(ui_player_song_28);   /* 28px 全量字库：ASCII+假名+简体一级+繁体补集+二级字 */

static bool s_song_font_ready;
/* ★ 2026-12-26：上次设过的**完整**歌名（不能拿 lv_label_get_text(song) 来比！
 *   LV_LABEL_LONG_DOT 下 lv_label_set_dots() 会把 label->text 原地改成 "Wo...\0"
 *   （lv_label.c），与完整歌名永远不相等 ⇒ 250ms 轮询每次都重设文字 → 截断尾部闪一下）。
 *   曲目名上限 48 字节（board_diag_player.c name[48]），留余量取 96。 */
static char s_song_title[96];
static bool s_song_title_valid;
static void on_prev(lv_event_t *e) { (void)e; if (s_prev) s_prev(); }
static void on_play(lv_event_t *e)
{
    (void)e;
    /* ★ 2026-12-11 00:4x：诊断日志。用户报"播放键点多少次都没反应"，
     *   这一行能立刻区分：**没点到按钮**（无日志）vs **点到了但回调是空**（第二行）。 */
    ESP_LOGI("ui.click", "play button TAPPED");
    if (s_play) {
        s_play();
    } else {
        ESP_LOGE("ui.click", "play callback is NULL (ui_player_bind_ctrl 没执行到)");
    }
}
static void on_next(lv_event_t *e) { (void)e; if (s_next) s_next(); }
static void on_spec(lv_event_t *e) { (void)e; if (s_spec) s_spec(); }

/* 按下反馈：像手机那样"按下去凹一点、松开弹回来"。
 * 实现：
 *   PRESSED  → 缩放 0.94 + 加一圈投影（凹进去的感觉）
 *   RELEASED → lv_anim 用 overshoot 曲线弹回 1.0（有回弹，不是线性恢复）
 *   CLICKED  → 补一次闪烁（白色高亮 80ms），短按也能看到反馈 */
#define PRESS_SCALE  236      /* 256 = 1.0 */
#define NORMAL_SCALE 256

static void anim_scale_cb(void *obj, int32_t v)
{
    lv_obj_set_style_transform_scale((lv_obj_t *)obj, v, LV_PART_MAIN);
}

static void anim_shadow_cb(void *obj, int32_t v)
{
    lv_obj_set_style_shadow_width((lv_obj_t *)obj, v, LV_PART_MAIN);
    lv_obj_set_style_shadow_opa((lv_obj_t *)obj, v * 8 > 255 ? 255 : v * 8, LV_PART_MAIN);
}

static void bounce_back(lv_obj_t *btn)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, btn);
    lv_anim_set_exec_cb(&a, anim_scale_cb);
    lv_anim_set_values(&a, PRESS_SCALE, NORMAL_SCALE);
    lv_anim_set_time(&a, 180);
    lv_anim_set_path_cb(&a, lv_anim_path_overshoot);   /* ★ 回弹的关键 */
    lv_anim_start(&a);

    lv_anim_t s;
    lv_anim_init(&s);
    lv_anim_set_var(&s, btn);
    lv_anim_set_exec_cb(&s, anim_shadow_cb);
    lv_anim_set_values(&s, 16, 0);
    lv_anim_set_time(&s, 180);
    lv_anim_start(&s);
}

static void press_cb(lv_event_t *e)
{
    lv_obj_t *btn = lv_event_get_target(e);
    lv_obj_set_style_transform_scale(btn, PRESS_SCALE, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(btn, 16, LV_PART_MAIN);
    lv_obj_set_style_shadow_opa(btn, 130, LV_PART_MAIN);
    lv_obj_set_style_shadow_color(btn, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_shadow_ofs_y(btn, 6, LV_PART_MAIN);
}

static void release_cb(lv_event_t *e)
{
    bounce_back(lv_event_get_target(e));
}

/* 按下时缩小 + 阴影；松开弹回。不改生成的静态样式，全部走运行时。 */
void ui_player_bind_add_press_feedback(lv_obj_t *btn)
{
    if (btn == NULL) return;
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_transform_pivot_x(btn, lv_pct(50), LV_PART_MAIN);
    lv_obj_set_style_transform_pivot_y(btn, lv_pct(50), LV_PART_MAIN);
    lv_obj_add_event_cb(btn, press_cb,   LV_EVENT_PRESSED,  NULL);
    lv_obj_add_event_cb(btn, release_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(btn, release_cb, LV_EVENT_PRESS_LOST, NULL);
}

/* ---- 音量：填充条宽度 + 圆点位置 ------------------------------------------
 * ★ 画布里的 volDot（14×14，x=628,y=474）**位置是错的**：它建在 root 上，
 *   而 volTrack/volFill 建在 root_2 上 —— 既被 root_2 盖住、坐标又对不上轨道，
 *   画布截图里那个点飘在 x≈824（轨道末端之外），所以运行时把它隐藏、自己画。
 * ★ 几何全部从 volTrack 读（x/宽度/中心线 y），画布重导出后自动跟着变。
 */
static void vol_apply(int pct)
{
    if (pct < 0)   pct = 0;
    if (pct > 100) pct = 100;
    if (s_vol_track == NULL) return;

    s_vol_pct = pct;

    int tx = lv_obj_get_x(s_vol_track);
    int tw = lv_obj_get_width(s_vol_track);
    int ty = lv_obj_get_y(s_vol_track) + lv_obj_get_height(s_vol_track) / 2;
    int fw = (tw * pct + 50) / 100;          /* 四舍五入到像素 */

    if (s_vol_fill != NULL) {
        lv_obj_set_width(s_vol_fill, fw);
    }
    if (s_vol_dot != NULL) {
        /* ★ 用自己的尺寸变量，**不要** lv_obj_get_width()：LVGL 9 的 get_width 读的是
         *   obj->coords，而新建对象在首次 layout 前 coords 是 0 ⇒ 拿回来 0 ⇒
         *   圆点少了 d/2 的偏移，正好"右移一格、下移一格"（实测就是差 7px）。
         *   实测补丁前后的坐标：dot 应在 632..645/502..515，实际落在 639..652/509..522。 */
        int d = s_vol_dot_size;
        lv_obj_set_x(s_vol_dot, tx + fw - d / 2);    /* 圆心压在填充末端 */
        lv_obj_set_y(s_vol_dot, ty - d / 2);
    }
}

void ui_player_bind_set_volume(int pct)
{
    vol_apply(pct);
}

void ui_player_bind_set_volume_handler(void (*fn)(int pct, bool final))
{
    s_vol_cb = fn;
}

/* 触摸命中区：轨道只有 3px 高，手指点不中 ⇒ 在它上面盖一个 36px 高的透明区。
 * 换算用 **轨道** 的坐标（不是命中区），所以在左右那 12px 余量里按到也会夹到 0/100。 */
static int vol_pct_at(lv_point_t p)
{
    lv_area_t a;
    lv_obj_get_coords(s_vol_track, &a);
    int w = lv_area_get_width(&a);
    if (w <= 0) return s_vol_pct;
    int pct = (int)(((p.x - a.x1) * 100 + w / 2) / w);   /* 四舍五入 */
    if (pct < 0)   pct = 0;
    if (pct > 100) pct = 100;
    return pct;
}

static void vol_touch_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        s_vol_dot_size = VOL_DOT + 4;
        if (s_vol_dot != NULL) lv_obj_set_size(s_vol_dot, s_vol_dot_size, s_vol_dot_size);
        vol_apply(s_vol_pct);
    }

    lv_indev_t *indev = lv_indev_active();
    if (indev == NULL) return;            /* 理论上不会，别让空指针把 UI 打死 */
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    int pct = vol_pct_at(p);
    vol_apply(pct);                       /* 先跟手，回调慢一点也不卡视觉 */
    if (s_vol_cb) s_vol_cb(pct, false);
}

static void vol_touch_done_cb(lv_event_t *e)
{
    (void)e;
    s_vol_dot_size = VOL_DOT;
    if (s_vol_dot != NULL) lv_obj_set_size(s_vol_dot, s_vol_dot_size, s_vol_dot_size);
    vol_apply(s_vol_pct);
    if (s_vol_cb) s_vol_cb(s_vol_pct, true);   /* final=true ⇒ 上层可以存 NVS */
}

/* ---- 进度：填充条 + 圆点 + 两个时间标签 ------------------------------------
 * ★ 2026-12-09：画布里的进度是"假"的 —— fill 写死 188px、t1/t2 写死 "1:24"/"4:35"。
 *   这里改成按真实播放位置驱动。
 * ★★ 字体必须换成 montserrat_16：**画布字体只含画布出现过的字**
 *   （"1:24"/"4:35" ⇒ 只有 1 2 3 4 5 :)，写 0/6/7/8/9 会渲染成方块。
 * ★ 那个 seekDot(20px @620,279) 和 volDot 一样是建在 root 上的错位件，直接隐藏。
 */
static void fmt_mmss(char *buf, size_t n, uint32_t ms)
{
    uint32_t s = (ms + 500u) / 1000u;          /* 四舍五入到秒，和显示口径一致 */
    lv_snprintf(buf, n, "%u:%02u", (unsigned)(s / 60u), (unsigned)(s % 60u));
}

void ui_player_bind_set_progress(uint32_t cur_ms, uint32_t total_ms)
{
    if (s_prog_track == NULL) return;

    int tx = lv_obj_get_x(s_prog_track);
    int tw = lv_obj_get_width(s_prog_track);
    int ty = lv_obj_get_y(s_prog_track) + lv_obj_get_height(s_prog_track) / 2;

    uint32_t tot = total_ms;
    int fw = 0;
    if (tot != 0) {
        if (cur_ms > tot) cur_ms = tot;
        fw = (int)((uint64_t)tw * cur_ms / tot);
    }

    if (s_prog_fill != NULL) lv_obj_set_width(s_prog_fill, fw);
    if (s_prog_knob != NULL) {
        /* ★ 用常量，不用 lv_obj_get_width()：见 vol_apply 里的同一条坑 */
        const int d = PROG_KNOB;
        lv_obj_set_x(s_prog_knob, tx + fw - d / 2);   /* 圆心压在已播末端 */
        lv_obj_set_y(s_prog_knob, ty - d / 2);
    }

    if (s_prog_t1 != NULL) {
        char a[8];
        fmt_mmss(a, sizeof(a), cur_ms);
        if (lv_strcmp(lv_label_get_text(s_prog_t1), a) != 0) lv_label_set_text(s_prog_t1, a);
    }
    if (s_prog_t2 != NULL) {
        char b[8];
        if (tot != 0) {
            fmt_mmss(b, sizeof(b), tot);
        } else {
            lv_strlcpy(b, "--:--", sizeof(b));
        }
        if (lv_strcmp(lv_label_get_text(s_prog_t2), b) != 0) lv_label_set_text(s_prog_t2, b);
    }
}

void ui_player_bind_init(void)
{
    /* ★ 2026-12-09：改成**单一导出**后，Screen1 + Player 都在 generated/ui_p4 里，
     *   `aidogui_init()` 已经把两个屏都建好了（ui.c: ui_screen1_screen_init +
     *   ui_player_screen_init）⇒ 这里不能再建一次，只保留接口给 main 调用。 */
}

lv_obj_t *ui_player_bind_root(void)
{
    return aidogui_ui.player.root;
}

void ui_player_bind_ctrl(void (*prev_fn)(void), void (*play_fn)(void),
                         void (*next_fn)(void), void (*spec_fn)(void))
{
    s_prev = prev_fn;
    s_play = play_fn;
    s_next = next_fn;
    s_spec = spec_fn;

    lv_obj_t *prev = aidogui_ui.player.btnPrev;
    lv_obj_t *play = aidogui_ui.player.btnPlay;
    lv_obj_t *next = aidogui_ui.player.btnNext;

    /* ★ 2026-12-09：两侧按钮原来 #1f1f1f，和页面 #121212 太接近 ⇒ 看不出是按钮。
     *   提亮到 #3a3a3a 再加 1px 半透明描边，边界清楚但不抢播放键。 */
    lv_obj_t *side[2] = { prev, next };
    for (int i = 0; i < 2; i++) {
        if (side[i] == NULL) continue;
        lv_obj_set_style_bg_color(side[i], lv_color_hex(0x3A3A3A), LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_bg_opa(side[i], 255, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_border_width(side[i], 1, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_border_color(side[i], lv_color_hex(0xFFFFFF), LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_border_opa(side[i], 40, LV_PART_MAIN | LV_STATE_DEFAULT);
    }

    /* ★★ 关键：画布导出的图标 PNG 是**不透明**的（圆外填了 #1f1f1f），
     *   它盖在按钮上，把按钮背景整个挡住 —— 所以改背景色"看不出变化"。
     *   这里直接隐藏 PNG，用 LVGL 内置符号字体画图标（天然透明、任意缩放清晰）。 */
    lv_obj_t *ics[2] = { aidogui_ui.player.icPrev, aidogui_ui.player.icNext };
    const char *syms[2] = { LV_SYMBOL_PREV, LV_SYMBOL_NEXT };
    for (int i = 0; i < 2; i++) {
        if (ics[i] != NULL) lv_obj_add_flag(ics[i], LV_OBJ_FLAG_HIDDEN);
        if (side[i] == NULL) continue;
        lv_obj_t *lb = lv_label_create(side[i]);
        lv_label_set_text(lb, syms[i]);
        lv_obj_center(lb);
        /* ★ 默认字体只有 14px，在 44px 的圆里太小 ⇒ 换 26px 再放大 1.08 倍 ≈ 28px */
        lv_obj_set_style_text_font(lb, &lv_font_montserrat_26, LV_PART_MAIN);
        lv_obj_set_style_text_color(lb, lv_color_hex(0xE8E8E8), LV_PART_MAIN);
    }

    /* ★ 播放键也换成矢量图标（和两侧统一风格，且能切换 ▶/⏸）
     *   PNG 三角是实心的，和两侧的线条箭头不搭，隐藏掉。 */
    if (aidogui_ui.player.icPlay != NULL) {
        lv_obj_add_flag(aidogui_ui.player.icPlay, LV_OBJ_FLAG_HIDDEN);
    }
    if (play != NULL) {
        s_play_icon = lv_label_create(play);
        lv_label_set_text(s_play_icon, LV_SYMBOL_PLAY);
        lv_obj_center(s_play_icon);
        /* ★ 2026-12-09：26px 实测三角只有 23×26，在 88px 白圆里显得空 ⇒ 换 40 号，
         *   三角高≈40px（用户定稿）。**不要用 transform_scale 放大**：位图放大会糊。 */
        lv_obj_set_style_text_font(s_play_icon, &lv_font_montserrat_40, LV_PART_MAIN);
        lv_obj_set_style_text_color(s_play_icon, lv_color_hex(0x1A1A1A), LV_PART_MAIN);  /* 黑，衬白圆 */
        /* ★ 三角的视觉重心偏左（竖边在左、尖在右）⇒ 整体右移 2px 才"看着居中"；
         *   暂停是两根对称竖条，不需要偏移，切换时归零（见 set_playing）。 */
        lv_obj_set_style_translate_x(s_play_icon, 2, LV_PART_MAIN);
    }

    /* ---- 音量条：隐藏位置错误的画布圆点，自己画一个白点压在填充末端 ---- */
    s_vol_track = aidogui_ui.player.volTrack;
    s_vol_fill  = aidogui_ui.player.volFill;
    if (aidogui_ui.player.volDot != NULL) {
        lv_obj_add_flag(aidogui_ui.player.volDot, LV_OBJ_FLAG_HIDDEN);
    }
    if (s_vol_track != NULL) {
        lv_obj_t *par = lv_obj_get_parent(s_vol_track);
        s_vol_dot = lv_obj_create(par);          /* 建在轨道之后 ⇒ 盖在填充条上层 */
        lv_obj_remove_style_all(s_vol_dot);
        lv_obj_set_size(s_vol_dot, VOL_DOT, VOL_DOT);
        lv_obj_set_style_radius(s_vol_dot, LV_RADIUS_CIRCLE, LV_PART_MAIN);
        lv_obj_set_style_bg_color(s_vol_dot, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(s_vol_dot, 255, LV_PART_MAIN);
        lv_obj_remove_flag(s_vol_dot, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

        /* 触摸命中区：轨道 160×3 太细，手指按不中 ⇒ 盖一层 36px 高的透明区。
         * 建在圆点之后再往前往上盖，保证收得到触摸（视觉上全透明，看不出）。 */
        int ty = lv_obj_get_y(s_vol_track) + lv_obj_get_height(s_vol_track) / 2;
        s_vol_hit = lv_obj_create(par);
        lv_obj_remove_style_all(s_vol_hit);
        lv_obj_set_size(s_vol_hit, lv_obj_get_width(s_vol_track) + 24, 36);
        lv_obj_set_pos(s_vol_hit, lv_obj_get_x(s_vol_track) - 12, ty - 18);
        lv_obj_set_style_bg_opa(s_vol_hit, 0, LV_PART_MAIN);
        lv_obj_add_flag(s_vol_hit, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(s_vol_hit, vol_touch_cb,      LV_EVENT_PRESSED,  NULL);
        lv_obj_add_event_cb(s_vol_hit, vol_touch_cb,      LV_EVENT_PRESSING, NULL);
        lv_obj_add_event_cb(s_vol_hit, vol_touch_done_cb, LV_EVENT_RELEASED, NULL);
        lv_obj_add_event_cb(s_vol_hit, vol_touch_done_cb, LV_EVENT_PRESS_LOST, NULL);

        vol_apply(s_vol_pct);                    /* 画布默认 fill=80/160 = 50% */
    }

    /* ---- 进度条：真进度（由 main 的定时器喂 board_diag_player_progress） ---- */
    s_prog_track = aidogui_ui.player.track;
    s_prog_fill  = aidogui_ui.player.fill;
    s_prog_knob  = aidogui_ui.player.knob;
    s_prog_t1    = aidogui_ui.player.t1;
    s_prog_t2    = aidogui_ui.player.t2;

    if (aidogui_ui.player.seekDot != NULL) {
        lv_obj_add_flag(aidogui_ui.player.seekDot, LV_OBJ_FLAG_HIDDEN);
    }
    /* ★★ 两个时间标签换 montserrat_16：画布字体缺 0/6/7/8/9，
     *   运行时要写任意时间 ⇒ 不换必出方块。 */
    lv_obj_t *t[2] = { s_prog_t1, s_prog_t2 };
    for (int i = 0; i < 2; i++) {
        if (t[i] == NULL) continue;
        lv_obj_set_style_text_font(t[i], &lv_font_montserrat_16, LV_PART_MAIN);
    }
    if (s_prog_knob != NULL) {
        lv_obj_remove_flag(s_prog_knob, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    }
    ui_player_bind_set_progress(0, 0);           /* 0:00 / --:--，圆点回到起点 */

    /* 三个控制键：按下反馈 + 事件 */
    if (prev != NULL) { ui_player_bind_add_press_feedback(prev); lv_obj_add_event_cb(prev, on_prev, LV_EVENT_CLICKED, NULL); }
    if (play != NULL) { ui_player_bind_add_press_feedback(play); lv_obj_add_event_cb(play, on_play, LV_EVENT_CLICKED, NULL); }
    if (next != NULL) { ui_player_bind_add_press_feedback(next); lv_obj_add_event_cb(next, on_next, LV_EVENT_CLICKED, NULL); }

    /* 底部四个入口：全部给按下反馈；只有 SPECTRUM 有实际功能 */
    lv_obj_t *acts[4] = {
        aidogui_ui.player.actLike,
        aidogui_ui.player.actQueue,
        aidogui_ui.player.actSpec,
        aidogui_ui.player.actMore,
    };
    for (int i = 0; i < 4; i++) {
        ui_player_bind_add_press_feedback(acts[i]);
    }
    if (acts[2] != NULL) {
        lv_obj_add_event_cb(acts[2], on_spec, LV_EVENT_CLICKED, NULL);
    }

    /* 画布上的 "Inferno / SawanoHiroyuki[nZk] / 2nd Album" 都是假数据 ⇒ 初始先显示未播放，
     * 真正曲目由 main 的 250ms 轮询（board_diag_player_current_track）写进来 */
    ui_player_bind_set_song(NULL, -1, 0);
}

/* 首次调用：把歌名/副行/专辑行从画布字面子集换成能写任意文字的内置字体 */
static void song_prepare(void)
{
    if (s_song_font_ready) { return; }
    s_song_font_ready = true;

    lv_obj_t *song = aidogui_ui.player.song;
    if (song != NULL) {
        lv_obj_set_style_text_font(song, &ui_player_song_28, LV_PART_MAIN);
        lv_label_set_long_mode(song, LV_LABEL_LONG_DOT);   /* 一行放不下：末尾省略号 */
        lv_obj_set_y(song, 155);   /* 28px 行高 31，在 y150..194 的 44 高框里视觉居中 */
    }
    lv_obj_t *artist = aidogui_ui.player.artist;
    if (artist != NULL) {
        lv_obj_set_style_text_font(artist, &lv_font_montserrat_20, LV_PART_MAIN);
    }
    lv_obj_t *album = aidogui_ui.player.album;
    if (album != NULL) {
        lv_obj_set_style_text_font(album, &lv_font_montserrat_16, LV_PART_MAIN);
    }
}

void ui_player_bind_set_song(const char *name, int idx, int total)
{
    lv_obj_t *song = aidogui_ui.player.song;
    if (song == NULL) { return; }
    song_prepare();

    const char *title = (name != NULL && name[0] != '\0') ? name : "NO TRACK";
    if (!s_song_title_valid || strcmp(s_song_title, title) != 0) {
        snprintf(s_song_title, sizeof(s_song_title), "%s", title);
        s_song_title_valid = true;
        lv_label_set_text(song, title);
    }

    char sub[64];
    if (idx >= 0 && total > 0) {
        snprintf(sub, sizeof(sub), "LOCAL WAV  -  %02d / %02d", idx + 1, total);
    } else {
        snprintf(sub, sizeof(sub), "LOCAL WAV");
    }
    lv_obj_t *artist = aidogui_ui.player.artist;
    if (artist != NULL && lv_strcmp(lv_label_get_text(artist), sub) != 0) {
        lv_label_set_text(artist, sub);
    }

    lv_obj_t *album = aidogui_ui.player.album;
    if (album != NULL && lv_strcmp(lv_label_get_text(album), "SD CARD  -  MUSIC") != 0) {
        lv_label_set_text(album, "SD CARD  -  MUSIC");
    }
}

void ui_player_bind_set_playing(bool playing)
{
    lv_obj_t *play = aidogui_ui.player.btnPlay;
    if (play == NULL) return;

    /* 图标切换：播放中显示 ⏸，停止时显示 ▶（矢量字体，换字符串就行） */
    if (s_play_icon != NULL) {
        lv_label_set_text(s_play_icon, playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
        lv_obj_center(s_play_icon);
        /* ▶ 右移 2px 修视觉重心；⏸ 对称，不需要 */
        lv_obj_set_style_translate_x(s_play_icon, playing ? 0 : 2, LV_PART_MAIN);
    }
    /* 白圆保持纯白（暂停时也一样），只换图标 */
    lv_obj_set_style_bg_opa(play, 255, LV_PART_MAIN | LV_STATE_DEFAULT);
}
