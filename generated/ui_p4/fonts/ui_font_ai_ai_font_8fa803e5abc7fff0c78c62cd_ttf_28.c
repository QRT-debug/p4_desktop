/*******************************************************************************
 * Size: 28 px
 * Bpp: 4
 * Opts: AiDoGUI Designer JavaScript API
 ******************************************************************************/

#ifdef __has_include
    #if __has_include("lvgl.h")
        #ifndef LV_LVGL_H_INCLUDE_SIMPLE
            #define LV_LVGL_H_INCLUDE_SIMPLE
        #endif
    #endif
#endif

#ifdef LV_LVGL_H_INCLUDE_SIMPLE
    #include "lvgl.h"
#else
    #include "lvgl.h"
#endif

#ifndef UI_FONT_AI_AI_FONT_8FA803E5ABC7FFF0C78C62CD_TTF_28
#define UI_FONT_AI_AI_FONT_8FA803E5ABC7FFF0C78C62CD_TTF_28 1
#endif

#if UI_FONT_AI_AI_FONT_8FA803E5ABC7FFF0C78C62CD_TTF_28

#if !(LV_VERSION_CHECK(9, 3, 0) || LVGL_VERSION_MAJOR >= 10)
#error "At least LVGL v9.3 is required to use the stride attribute of the fonts"
#endif

/*-----------------
 *    BITMAPS
 *----------------*/

/*Store the image of the glyphs*/
static LV_ATTRIBUTE_LARGE_CONST const uint8_t glyph_bitmap[] = {
    /* U+0032 "2" */
    0x00, 0x06, 0xbe, 0xfe, 0xb5, 0x00, 0x00,
    0x04, 0xef, 0xff, 0xff, 0xff, 0xb0, 0x00,
    0x1f, 0xff, 0xff, 0xff, 0xff, 0xf9, 0x00,
    0x06, 0xfc, 0x40, 0x05, 0xff, 0xff, 0x00,
    0x00, 0x50, 0x00, 0x00, 0x9f, 0xff, 0x30,
    0x00, 0x00, 0x00, 0x00, 0x6f, 0xff, 0x30,
    0x00, 0x00, 0x00, 0x00, 0x7f, 0xff, 0x10,
    0x00, 0x00, 0x00, 0x00, 0xdf, 0xfd, 0x00,
    0x00, 0x00, 0x00, 0x07, 0xff, 0xf5, 0x00,
    0x00, 0x00, 0x00, 0x4f, 0xff, 0xb0, 0x00,
    0x00, 0x00, 0x03, 0xff, 0xfd, 0x10, 0x00,
    0x00, 0x00, 0x3e, 0xff, 0xd1, 0x00, 0x00,
    0x00, 0x03, 0xef, 0xfd, 0x10, 0x00, 0x00,
    0x00, 0x3e, 0xff, 0xd1, 0x00, 0x00, 0x00,
    0x03, 0xef, 0xfc, 0x10, 0x00, 0x00, 0x00,
    0x2f, 0xff, 0xff, 0xff, 0xff, 0xff, 0xe0,
    0x3f, 0xff, 0xff, 0xff, 0xff, 0xff, 0xe0,
    0x3f, 0xff, 0xff, 0xff, 0xff, 0xff, 0xe0,

    /* U+0036 "6" */
    0x00, 0x00, 0x05, 0xad, 0xef, 0xfd, 0x00,
    0x00, 0x05, 0xef, 0xff, 0xff, 0xfd, 0x00,
    0x00, 0x6f, 0xff, 0xff, 0xdc, 0xca, 0x00,
    0x03, 0xff, 0xfe, 0x50, 0x00, 0x00, 0x00,
    0x0b, 0xff, 0xe1, 0x00, 0x00, 0x00, 0x00,
    0x0f, 0xff, 0x70, 0x00, 0x00, 0x00, 0x00,
    0x4f, 0xff, 0x30, 0x00, 0x00, 0x00, 0x00,
    0x7f, 0xff, 0x6b, 0xef, 0xec, 0x60, 0x00,
    0x8f, 0xff, 0xff, 0xff, 0xff, 0xfd, 0x10,
    0x9f, 0xff, 0xff, 0xcd, 0xff, 0xff, 0xb0,
    0xaf, 0xff, 0x40, 0x00, 0x1d, 0xff, 0xf1,
    0x9f, 0xfe, 0x00, 0x00, 0x04, 0xff, 0xf4,
    0x7f, 0xff, 0x00, 0x00, 0x02, 0xff, 0xf5,
    0x3f, 0xff, 0x50, 0x00, 0x06, 0xff, 0xf3,
    0x0e, 0xff, 0xe2, 0x00, 0x3e, 0xff, 0xd0,
    0x05, 0xff, 0xff, 0xdd, 0xff, 0xff, 0x40,
    0x00, 0x8f, 0xff, 0xff, 0xff, 0xf5, 0x00,
    0x00, 0x03, 0xae, 0xff, 0xd8, 0x10, 0x00
};

/*---------------------
 *  GLYPH DESCRIPTION
 *--------------------*/

static const lv_font_fmt_txt_glyph_dsc_t glyph_dsc[] = {
    {.bitmap_index = 0, .adv_w = 0, .box_w = 0, .box_h = 0, .ofs_x = 0, .ofs_y = 0} /* id = 0 reserved */,
    {.bitmap_index = 0, .adv_w = 246, .box_w = 13, .box_h = 18, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 126, .adv_w = 246, .box_w = 14, .box_h = 18, .ofs_x = 1, .ofs_y = 0}
};

/*---------------------
 *  CHARACTER MAPPING
 *--------------------*/

static const uint16_t unicode_list_0[] = {
    0x00, 0x04
};

/*Collect the unicode lists and glyph_id offsets*/
static const lv_font_fmt_txt_cmap_t cmaps[] =
{
    {
        .range_start = 50, .range_length = 5, .glyph_id_start = 1,
        .unicode_list = unicode_list_0, .glyph_id_ofs_list = NULL, .list_length = 2, .type = LV_FONT_FMT_TXT_CMAP_SPARSE_TINY
    }
};



/*--------------------
 *  ALL CUSTOM DATA
 *--------------------*/

#if LVGL_VERSION_MAJOR == 8
/*Store all the custom data of the font*/
static  lv_font_fmt_txt_glyph_cache_t cache;
#endif

#if LVGL_VERSION_MAJOR >= 8
static const lv_font_fmt_txt_dsc_t font_dsc = {
#else
static lv_font_fmt_txt_dsc_t font_dsc = {
#endif
    .glyph_bitmap = glyph_bitmap,
    .glyph_dsc = glyph_dsc,
    .cmaps = cmaps,
    .kern_dsc = NULL,
    .kern_scale = 0,
    .cmap_num = 1,
    .bpp = 4,
    .kern_classes = 0,
    .bitmap_format = 0,
#if LVGL_VERSION_MAJOR == 8
    .cache = &cache
#endif
    .stride = 1
};

extern const lv_font_t lv_font_montserrat_14;


/*-----------------
 *  PUBLIC FONT
 *----------------*/

/*Initialize a public general font descriptor*/
#if LVGL_VERSION_MAJOR >= 8
const lv_font_t ui_font_ai_ai_font_8fa803e5abc7fff0c78c62cd_ttf_28 = {
#else
lv_font_t ui_font_ai_ai_font_8fa803e5abc7fff0c78c62cd_ttf_28 = {
#endif
    .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,    /*Function pointer to get glyph's data*/
    .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,    /*Function pointer to get glyph's bitmap*/
    .line_height = 33,          /*The maximum line height required by the font*/
    .base_line = 8,             /*Baseline measured from the bottom of the line*/
#if LV_VERSION_CHECK(9, 6, 0) || LVGL_VERSION_MAJOR >= 10
    .cap_height = 18,           /*Cap height of the font*/
    .x_height = 14,               /*x-height of the font*/
#endif
#if !(LVGL_VERSION_MAJOR == 6 && LVGL_VERSION_MINOR == 0)
    .subpx = LV_FONT_SUBPX_NONE,
#endif
#if LV_VERSION_CHECK(7, 4, 0) || LVGL_VERSION_MAJOR >= 8
    .underline_position = -3,
    .underline_thickness = 3,
#endif

#if LV_VERSION_CHECK(9, 3, 0) || LVGL_VERSION_MAJOR >= 10
    .static_bitmap = 1,    /*Bitmaps are stored as const so they are always static if not compressed */
#endif

    .dsc = &font_dsc,          /*The custom font data. Will be accessed by `get_glyph_bitmap/dsc` */
#if LV_VERSION_CHECK(8, 2, 0) || LVGL_VERSION_MAJOR >= 9
    .fallback = &lv_font_montserrat_14,
#endif
    .user_data = NULL,
};



#endif /*#if UI_FONT_AI_AI_FONT_8FA803E5ABC7FFF0C78C62CD_TTF_28*/
