/**
 * @file player_page.c
 * @brief 播放页 —— **按出厂 demo 的源码一比一搬**（不是自己发明版面）
 *
 * 来源：ref/waveshare-7b/firmware/brookesia/components/MusicPlayer/gui_music/lv_demo_music_main.c
 * 该文件是 LVGL 官方 lv_demo_music 的移植，`APP_DEMO_MUSIC_LANDSCAPE` 未定义 ⇒
 * 走**竖排单列**分支（第 201-235 行），所以这里也照竖排单列做：
 *
 *   屏底色 0x343247，上面盖一张白卡片 0xFFFFFF；
 *   卡片内（竖排，FR 间隔按 1:3:3:3:3:1）：
 *     标题 / 艺术家 / 流派（居中）
 *     4 个图标（横向均分）
 *     频谱区 250 高：圆盘 176 + 环绕环（基座 82、最大 +53）
 *     控制行：rnd ◁ ▷(play) ▷ loop + 滑块（3px）+ 时间
 *     "ALL TRACKS" + 20×2 拖拽条
 *   上下各 20px 留白
 *
 * 2026-12-07 21:xx：本文件取代之前"左圆右字"的自创版式。
 */
#include "player_page.h"
#include "spectrum_ring.h"
#include "ui_theme.h"

#include <stdio.h>
#include <string.h>
#include "esp_log.h"

static const char *TAG = "player";

/* 控制键回调（固件注册；模拟器为空 ⇒ 点击无副作用） */
static void (*s_ctrl_cb)(int action);

static void (*s_viz_cb)(void);

static void viz_event_cb(lv_event_t *e)
{
    (void)e;
    if (s_viz_cb != NULL) {
        s_viz_cb();
    }
}

static void ctrl_event_cb(lv_event_t *e)
{
    const int action = (int)(intptr_t)lv_event_get_user_data(e);
    if (s_ctrl_cb != NULL) {
        s_ctrl_cb(action);
    }
}

/* ---- demo 的图像资源（从 gui_music/assets 搬来，见 components/player/assets/）---- */
LV_IMAGE_DECLARE(img_lv_demo_music_cover_1);
LV_IMAGE_DECLARE(img_lv_demo_music_btn_play);
LV_IMAGE_DECLARE(img_lv_demo_music_btn_prev);
LV_IMAGE_DECLARE(img_lv_demo_music_btn_next);
LV_IMAGE_DECLARE(img_lv_demo_music_btn_rnd);
LV_IMAGE_DECLARE(img_lv_demo_music_btn_loop);
LV_IMAGE_DECLARE(img_lv_demo_music_slider_knob);
LV_IMAGE_DECLARE(img_lv_demo_music_icon_1);
LV_IMAGE_DECLARE(img_lv_demo_music_icon_2);
LV_IMAGE_DECLARE(img_lv_demo_music_icon_3);
LV_IMAGE_DECLARE(img_lv_demo_music_icon_4);
LV_IMAGE_DECLARE(img_lv_demo_music_wave_top);
LV_IMAGE_DECLARE(img_lv_demo_music_wave_bottom);


/* ---- demo 原始数字（LARGE=0 分支，照抄）---- */
#define D_HANDLE        20      /* APP_DEMO_MUSIC_HANDLE_SIZE */
#define D_DISC          176     /* img_lv_demo_music_cover_1: 176×175 */
#define D_BASE_RADIUS   82      /* BAR_REST_RADIUS */
/* ★ 2026-12-08 调：53 是"手机离线数据"的等效上限，我们实时 FFT 到不了那么满 ⇒ 柱子显矮。
 *   改 72（82+72=154，仍在 176 的盘内），让峰值能真正伸到接近外圈。 */
/* ★ 2026-12-08：72 → 55（最长 82+55=137，比封面 103 只多 34px）。
 *   72 时最长 153、伸出封面 50px，长柱过于抢眼（用户："矮点"）。 */
#define D_MAX_AMP       55
#define D_WEDGE_PM      778     /* deg_space=1 / DEG_STEP=9 ⇒ 7°/9° */
/* ★★ 2026-12-08：250 → 290。容器高度必须容得下"最长柱"，否则柱子被父容器裁掉：
 *   ring 对象高 176（半径 88），柱子最长 82+55=137 ⇒ 超出 ring 边界 49 像素；
 *   容器 250 时上下只余 (250-176)/2 = 37 像素 < 49 ⇒ **最外面 12 像素被切**，
 *   而鼓点弹跳的差值恰好就表现在那一段（用户推断正确）。
 *   290 ⇒ 上下各余 57 > 49，柱子完整可见。 */
#define D_SPECTRUM_H    290
#define D_SLIDER_H      3
#define D_KNOB_PAD      20

typedef struct {
    lv_obj_t *root;
    lv_obj_t *cover;
    lv_obj_t *ring;
    lv_obj_t *title;
    lv_obj_t *artist;
    lv_obj_t *genre;
    lv_obj_t *time;
    lv_obj_t *bar;
} page_refs_t;

static page_refs_t s_refs;      /* 只有一个播放页，单实例够用 */

static float s_scale = 1.0f;
extern float g_ring_scale_dbg;

static int S(int v)
{
    return (int)((float)v * s_scale + 0.5f);
}

/* 点阵字体不能随比例缩放，按比例换档位 */
static const lv_font_t *font_small(void)
{
    if (s_scale <= 1.15f) {
        return &lv_font_montserrat_12;
    }
    if (s_scale <= 1.65f) {
        return &lv_font_montserrat_18;
    }
    return &lv_font_montserrat_24;
}

static const lv_font_t *font_large(void)
{
    if (s_scale <= 1.15f) {
        return &lv_font_montserrat_16;
    }
    if (s_scale <= 1.65f) {
        return &lv_font_montserrat_24;
    }
    return &lv_font_montserrat_48;
}

static lv_obj_t *spacer(lv_obj_t *parent, int grow)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_width(o, 0);
    lv_obj_set_height(o, 0);
    lv_obj_set_flex_grow(o, (uint8_t)grow);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

lv_obj_t *player_page_create_ex(lv_obj_t *parent, float scale)
{
    s_scale = (scale < 0.5f) ? 1.0f : scale;
    g_ring_scale_dbg = s_scale;

    if (parent == NULL) {
        parent = lv_screen_active();
    }
    const ui_theme_t *th = ui_theme_get();

    /* 母版底：屏幕色（demo 是 0x343247），卡片盖在上面 */
    lv_obj_set_style_bg_color(parent, th->bg, 0);
    lv_obj_set_style_bg_opa(parent, LV_OPA_COVER, 0);

    lv_obj_t *card = lv_obj_create(parent);
    lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(card, lv_pct(100), lv_pct(100));
    lv_obj_center(card);
    lv_obj_set_style_bg_color(card, th->card, 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(card, 0, 0);
    lv_obj_set_style_radius(card, 0, 0);
    lv_obj_set_style_pad_all(card, 0, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    memset(&s_refs, 0, sizeof(s_refs));
    s_refs.root = card;

    /* ---- 上下波浪装饰（demo: create_wave_images，272×42 平铺）---- */
    lv_obj_t *wave_top = lv_image_create(card);
    lv_image_set_src(wave_top, &img_lv_demo_music_wave_top);
    lv_image_set_inner_align(wave_top, LV_IMAGE_ALIGN_TILE);
    lv_obj_set_width(wave_top, lv_pct(100));
    lv_obj_align(wave_top, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_add_flag(wave_top, LV_OBJ_FLAG_IGNORE_LAYOUT);

    lv_obj_t *wave_bottom = lv_image_create(card);
    lv_image_set_src(wave_bottom, &img_lv_demo_music_wave_bottom);
    lv_image_set_inner_align(wave_bottom, LV_IMAGE_ALIGN_TILE);
    lv_obj_set_width(wave_bottom, lv_pct(100));
    lv_obj_align(wave_bottom, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_add_flag(wave_bottom, LV_OBJ_FLAG_IGNORE_LAYOUT);

    /* 上留白 = 20 */
    lv_obj_t *pad_top = lv_obj_create(card);
    lv_obj_remove_style_all(pad_top);
    lv_obj_set_size(pad_top, 0, S(D_HANDLE));

    spacer(card, 1);

    /* ---- 标题盒：三行居中（demo 的 create_title_box）---- */
    lv_obj_t *title_box = lv_obj_create(card);
    lv_obj_remove_style_all(title_box);
    lv_obj_set_size(title_box, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(title_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(title_box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    s_refs.title = lv_label_create(title_box);
    lv_label_set_text(s_refs.title, "Waiting for true love");
    lv_obj_set_style_text_font(s_refs.title, font_large(), 0);
    lv_obj_set_style_text_color(s_refs.title, th->text, 0);

    s_refs.artist = lv_label_create(title_box);
    lv_label_set_text(s_refs.artist, "The John Smith Band");
    lv_obj_set_style_text_font(s_refs.artist, font_small(), 0);
    lv_obj_set_style_text_color(s_refs.artist, th->text, 0);

    s_refs.genre = lv_label_create(title_box);
    lv_label_set_text(s_refs.genre, "Post Rock");
    lv_obj_set_style_text_font(s_refs.genre, font_small(), 0);
    lv_obj_set_style_text_color(s_refs.genre, th->text_muted, 0);

    spacer(card, 3);

    /* ---- 图标行：4 个均分（demo 用 4 张图标 PNG，这里先用灰点占位）---- */
    lv_obj_t *icon_box = lv_obj_create(card);
    lv_obj_remove_style_all(icon_box);
    lv_obj_set_size(icon_box, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(icon_box, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(icon_box, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    /* 右上角"频谱"按钮：三个小矩形拼一个柱状图标（不依赖字体/素材） */
    {
        lv_obj_t *vb = lv_obj_create(card);
        lv_obj_remove_style_all(vb);
        lv_obj_set_size(vb, S(56), S(56));
        lv_obj_align(vb, LV_ALIGN_TOP_RIGHT, -S(12), S(12));
        lv_obj_set_style_radius(vb, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(vb, th->text_muted, 0);   /* 淡色底，不抢眼 */
        lv_obj_set_style_bg_opa(vb, LV_OPA_50, 0);
        lv_obj_add_flag(vb, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(vb, viz_event_cb, LV_EVENT_CLICKED, NULL);

        for (int i = 0; i < 3; i++) {
            lv_obj_t *bb = lv_obj_create(vb);
            lv_obj_remove_style_all(bb);
            const int hh[3] = {10, 18, 13};
            lv_obj_set_size(bb, S(4), S(hh[i]));
            lv_obj_align(bb, LV_ALIGN_CENTER, (i - 1) * S(8), S(3));
            lv_obj_set_style_radius(bb, 1, 0);
            lv_obj_set_style_bg_color(bb, th->accent, 0);
            lv_obj_set_style_bg_opa(bb, LV_OPA_COVER, 0);
        }
    }

    const void *icons[4] = {&img_lv_demo_music_icon_1, &img_lv_demo_music_icon_2,
                            &img_lv_demo_music_icon_3, &img_lv_demo_music_icon_4};
    for (int i = 0; i < 4; i++) {
        lv_obj_t *im = lv_image_create(icon_box);
        lv_image_set_src(im, icons[i]);
        lv_image_set_scale(im, (uint32_t)(256 * s_scale));
    }

    spacer(card, 3);

    /* ---- 频谱区：高 250，圆盘 176 + 环绕环 ---- */
    lv_obj_t *spec_holder = lv_obj_create(card);
    lv_obj_remove_style_all(spec_holder);
    lv_obj_set_size(spec_holder, lv_pct(100), S(D_SPECTRUM_H));
    lv_obj_remove_flag(spec_holder, LV_OBJ_FLAG_SCROLLABLE);

    spectrum_ring_cfg_t cfg = {
        .diameter       = S(D_DISC),
        .base_radius    = S(D_BASE_RADIUS),
        .max_len        = S(D_MAX_AMP),
        .wedge_permille = D_WEDGE_PM,
    };
    s_refs.ring = spectrum_ring_create(spec_holder, &cfg);
    if (s_refs.ring != NULL) {
        lv_obj_center(s_refs.ring);
        /* 圆盘底色 = 封面底色；再贴 demo 的 176×175 封面（ARGB，自带圆形 alpha） */
        lv_obj_set_style_bg_color(s_refs.ring, lv_color_mix(th->card, th->text_muted, 235), 0);
        lv_obj_t *cover = lv_image_create(s_refs.ring);
        s_refs.cover = cover;
        lv_image_set_src(cover, &img_lv_demo_music_cover_1);
        /* ★ 必须开抗锯齿：封面要按低音放大（≠1.0×），关掉就是最近邻放大，
         *   PNG 自己的柔和 alpha 边会被放成锯齿。出厂在 scale=256 时不重采样，所以看不出来。 */
        lv_image_set_antialias(cover, true);
        /* ★ 出厂会按低音把封面放大：lv_image_set_scale(album, LV_SCALE_NONE + spectrum[i][0])
         *   ★ 实测：band0（低音）最大只有 17，不是 76 ⇒ 出厂封面实际只在 **1.00~1.07×** 之间。
         *   默认就用 256（1.00×，不重采样，边缘光滑）；接真数据后再由喂数据的一方驱动。 */
        /* ★ 封面 PNG 的可见照片只占画布约 85%（176 画布里照片约 150），
         *   而柱脚从半径 88 开始 ⇒ 75..88 会露出一圈白缝（板上 dump 实测可见）。
         *   放大到 300（≈1.17×）让照片圆周正好顶到柱脚。 */
        lv_image_set_scale(cover, 300);
        lv_obj_center(cover);
        lv_obj_remove_flag(cover, LV_OBJ_FLAG_CLICKABLE);
    }

    spacer(card, 3);

    /* ---- 控制行（demo: rnd/prev/play/next/loop + 滑块 + 时间）---- */
    lv_obj_t *ctrl = lv_obj_create(card);
    lv_obj_remove_style_all(ctrl);
    lv_obj_set_size(ctrl, lv_pct(100), LV_SIZE_CONTENT);
    static const int32_t cols[] = {LV_GRID_FR(2), LV_GRID_FR(3), LV_GRID_FR(5),
                                   LV_GRID_FR(5), LV_GRID_FR(5), LV_GRID_FR(3),
                                   LV_GRID_FR(2), LV_GRID_TEMPLATE_LAST};
    static const int32_t rows[] = {LV_GRID_CONTENT, LV_GRID_CONTENT, LV_GRID_TEMPLATE_LAST};
    lv_obj_set_grid_dsc_array(ctrl, cols, rows);

    const void *ctrl_img[5] = {&img_lv_demo_music_btn_rnd, &img_lv_demo_music_btn_prev,
                               &img_lv_demo_music_btn_play, &img_lv_demo_music_btn_next,
                               &img_lv_demo_music_btn_loop};
    for (int i = 0; i < 5; i++) {
        lv_obj_t *o = lv_image_create(ctrl);
        lv_image_set_src(o, ctrl_img[i]);
        lv_obj_set_grid_cell(o, LV_GRID_ALIGN_CENTER, i + 1, 1, LV_GRID_ALIGN_CENTER, 0, 1);
        lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
        /* i=1 上一首 / i=2 播放 / i=3 下一首 */
        if (i >= 1 && i <= 3) {
            lv_obj_add_event_cb(o, ctrl_event_cb, LV_EVENT_CLICKED, (void *)(intptr_t)(i - 1));
        }
    }

    s_refs.bar = lv_slider_create(ctrl);
    lv_obj_set_height(s_refs.bar, S(D_SLIDER_H));
    lv_obj_set_grid_cell(s_refs.bar, LV_GRID_ALIGN_STRETCH, 1, 4, LV_GRID_ALIGN_CENTER, 1, 1);
    lv_slider_set_range(s_refs.bar, 0, 1000);
    lv_slider_set_value(s_refs.bar, 380, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(s_refs.bar, th->text_muted, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_refs.bar, LV_OPA_30, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_refs.bar, th->accent, LV_PART_INDICATOR);
    lv_obj_set_style_bg_image_src(s_refs.bar, &img_lv_demo_music_slider_knob, LV_PART_KNOB);
    lv_obj_set_style_bg_opa(s_refs.bar, LV_OPA_TRANSP, LV_PART_KNOB);
    /* demo 的 knob 是圆形 PNG（bg_opa=transparent + pad 20 让图形居中）；
     * 我们用纯色 knob，pad 20 会得到一个 41px 的大球 ⇒ 改 7（≈17px），观感才接近 */
    lv_obj_set_style_pad_all(s_refs.bar, S(7), LV_PART_KNOB);
    lv_obj_set_style_radius(s_refs.bar, LV_RADIUS_CIRCLE, LV_PART_KNOB);

    s_refs.time = lv_label_create(ctrl);
    lv_label_set_text(s_refs.time, "0:00");
    lv_obj_set_style_text_font(s_refs.time, font_small(), 0);
    lv_obj_set_style_text_color(s_refs.time, th->text_muted, 0);
    lv_obj_set_grid_cell(s_refs.time, LV_GRID_ALIGN_END, 5, 1, LV_GRID_ALIGN_CENTER, 1, 1);

    spacer(card, 3);

    /* ---- 底部手柄 ---- */
    lv_obj_t *handle = lv_obj_create(card);
    lv_obj_remove_style_all(handle);
    lv_obj_set_size(handle, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(handle, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(handle, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *hl = lv_label_create(handle);
    lv_label_set_text(hl, "ALL TRACKS");
    lv_obj_set_style_text_font(hl, font_small(), 0);
    lv_obj_set_style_text_color(hl, th->text_muted, 0);

    lv_obj_t *hr = lv_obj_create(handle);
    lv_obj_remove_flag(hr, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(hr, S(20), S(2));
    lv_obj_set_style_radius(hr, 1, 0);
    lv_obj_set_style_bg_color(hr, th->text_muted, 0);
    lv_obj_set_style_bg_opa(hr, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(hr, 0, 0);

    spacer(card, 1);

    lv_obj_t *pad_bottom = lv_obj_create(card);
    lv_obj_remove_style_all(pad_bottom);
    lv_obj_set_size(pad_bottom, 0, S(D_HANDLE));

    /* 临时诊断：把环/封面的真实几何打出来（对照放大图看不出数值时用这个） */
    if (s_refs.ring != NULL) {
        lv_area_t a;
        lv_obj_get_coords(s_refs.ring, &a);
        ESP_LOGW("DBG", "ring %dx%d at (%d,%d) base=%d",
                 (int)lv_obj_get_width(s_refs.ring), (int)lv_obj_get_height(s_refs.ring),
                 (int)a.x1, (int)a.y1, (int)cfg.base_radius);
        if (s_refs.cover != NULL) {
            ESP_LOGW("DBG", "cover %dx%d scale=%d  img=%dx%d",
                     (int)lv_obj_get_width(s_refs.cover), (int)lv_obj_get_height(s_refs.cover),
                     (int)lv_image_get_scale(s_refs.cover),
                     (int)img_lv_demo_music_cover_1.header.w,
                     (int)img_lv_demo_music_cover_1.header.h);
        }
    }
    ESP_LOGI(TAG, "player page (demo layout) scale=%.2f", (double)s_scale);
    return card;
}

lv_obj_t *player_page_create(lv_obj_t *parent)
{
    return player_page_create_ex(parent, 1.0f);
}

void player_page_set_track(lv_obj_t *page, const char *title, const char *artist,
                           uint32_t pos_sec, uint32_t total_sec)
{
    (void)page;
    (void)total_sec;
    if (title != NULL) {
        lv_label_set_text(s_refs.title, title);
    }
    if (artist != NULL) {
        lv_label_set_text(s_refs.artist, artist);
    }
    char buf[16];
    snprintf(buf, sizeof(buf), "%u:%02u", (unsigned)(pos_sec / 60), (unsigned)(pos_sec % 60));
    lv_label_set_text(s_refs.time, buf);
}

void player_page_set_progress(lv_obj_t *page, uint32_t permille)
{
    (void)page;
    if (s_refs.bar != NULL) {
        lv_slider_set_value(s_refs.bar, (int32_t)permille, LV_ANIM_OFF);
    }
}

void player_page_set_spectrum(lv_obj_t *page, const uint8_t *vals, int n)
{
    (void)page;
    if (s_refs.ring != NULL) {
        spectrum_ring_set_values(s_refs.ring, vals, n);
    }
}

lv_obj_t *player_page_get_ring(lv_obj_t *page)
{
    (void)page;
    return s_refs.ring;
}

void player_page_set_cover_scale(lv_obj_t *page, uint16_t scale256)
{
    (void)page;
    if (s_refs.cover == NULL) {
        return;
    }
    lv_image_set_scale(s_refs.cover, (scale256 < 256U) ? 256U : scale256);
}

void player_page_set_bands4(lv_obj_t *page, const uint8_t bands[4])
{
    (void)page;
    if (s_refs.ring != NULL) {
        spectrum_ring_set_bands4(s_refs.ring, bands);
    }
}

void player_page_set_cover_src(lv_obj_t *page, const void *src)
{
    (void)page;
    if (s_refs.cover == NULL) {
        return;
    }
    lv_image_set_src(s_refs.cover, (src != NULL) ? src : (const void *)&img_lv_demo_music_cover_1);
    lv_obj_center(s_refs.cover);
}

void player_page_set_ctrl_cb(lv_obj_t *page, void (*cb)(int action))
{
    (void)page;
    s_ctrl_cb = cb;
}

void player_page_set_viz_cb(lv_obj_t *page, void (*cb)(void))
{
    (void)page;
    s_viz_cb = cb;
}
