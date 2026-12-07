/*
 * main_player.c — 跑"代码绘制的播放页"（不走 AiDoGUI 导出）
 *
 * 目的：在 PC 上迭代布局/配色/环的观感，截图快，不用烧板。
 * 注意：模拟器不能测性能（无 PSRAM 带宽、无 DSI 扫描），帧率/CPU 一律上板量。
 */
#include "lvgl.h"
#include "player_page.h"
#include "ui_theme.h"
#include "spectrum_gen.h"
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include <stdio.h>

#include <SDL2/SDL.h>
#include <stdio.h>

/* ---- 合成音频：几个正弦 + 缓变包络，用来验证"真 FFT → 环"这条链路 ---- */
#define SYN_N SPEC_FFT_N
static int16_t s_pcm[SYN_N];
static double  s_phase[4];
static uint32_t s_tick;
static int s_use_demo_data;      /* 1: 用例程 spectrum_1，0: 用真 FFT */

static void synth_push(void)
{
    /* 用"粉噪声 + 慢变低音"更像真实音乐：宽带的底 + 鼓点的低频起伏。
     * 之前用的 4 个纯正弦只产生 4 个尖峰和大片空洞，看着像扇子而不是频谱。 */
    static float b0, b1, b2, b3, b4, b5, b6;
    static uint32_t rng = 0x12345678u;
    static double bass_ph;
    const double beat = 0.5 + 0.5 * sin((double)s_tick * 0.09);   /* 慢变鼓点包络 */

    for (int i = 0; i < SYN_N; i++) {
        rng = rng * 1664525u + 1013904223u;
        const float white = ((float)(rng >> 9) / 4194304.0f) - 1.0f;   /* -1..1 */

        /* Paul Kellet 的粉噪声近似（-3dB/oct，接近音乐的频谱斜率） */
        b0 = 0.99886f * b0 + white * 0.0555179f;
        b1 = 0.99332f * b1 + white * 0.0750759f;
        b2 = 0.96900f * b2 + white * 0.1538520f;
        b3 = 0.86650f * b3 + white * 0.3104856f;
        b4 = 0.55000f * b4 + white * 0.5329522f;
        b5 = -0.7616f * b5 - white * 0.0168980f;
        float pink = (b0 + b1 + b2 + b3 + b4 + b5 + b6 + white * 0.5362f) * 0.11f;
        b6 = white * 0.115926f;

        /* 叠一个低音（60~90Hz）表示鼓点，让低频柱子随包络跳 */
        bass_ph += 2.0 * M_PI * (62.0 + 18.0 * beat) / 48000.0;
        const float bass = 0.35f * (float)beat * sinf((float)bass_ph);

        float v = pink * 0.75f + bass;
        if (v > 1.0f) v = 1.0f;
        if (v < -1.0f) v = -1.0f;
        s_pcm[i] = (int16_t)(v * 26000.0f);
    }
    s_tick++;
    spectrum_gen_push(s_pcm, SYN_N);
}

/* ---- 真实音乐：读一个 48k/立体声/16bit 的 WAV，按帧喂给引擎 ---- */
static int16_t *s_wav_mono;
static size_t   s_wav_frames;
static size_t   s_wav_pos;

static bool wav_load(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        return false;
    }
    unsigned char hdr[12];
    if (fread(hdr, 1, sizeof(hdr), f) != sizeof(hdr) || memcmp(hdr, "RIFF", 4) != 0) {
        fclose(f);
        return false;
    }
    int ch = 0, bits = 0;
    long rate = 0;
    unsigned char ck[8];
    while (fread(ck, 1, 8, f) == 8) {
        const unsigned sz = (unsigned)ck[4] | ((unsigned)ck[5] << 8) | ((unsigned)ck[6] << 16) | ((unsigned)ck[7] << 24);
        if (memcmp(ck, "fmt ", 4) == 0) {
            unsigned char fm[16];
            if (fread(fm, 1, sizeof(fm), f) != sizeof(fm)) break;
            ch   = (int)(fm[2] | (fm[3] << 8));
            rate = (long)(fm[4] | (fm[5] << 8) | (fm[6] << 16) | ((unsigned)fm[7] << 24));
            bits = (int)(fm[14] | (fm[15] << 8));
            fseek(f, (long)sz - 16, SEEK_CUR);
        } else if (memcmp(ck, "data", 4) == 0) {
            const size_t n = sz;
            unsigned char *raw = malloc(n);
            if (raw == NULL || fread(raw, 1, n, f) != n) { free(raw); break; }
            const int bytes = bits / 8;
            const size_t frames = n / (size_t)(ch * bytes);
            s_wav_mono = malloc(frames * sizeof(int16_t));
            if (s_wav_mono != NULL) {
                for (size_t i = 0; i < frames; i++) {
                    int acc = 0;
                    for (int c = 0; c < ch; c++) {
                        acc += ((int16_t *)raw)[i * ch + c];
                    }
                    s_wav_mono[i] = (int16_t)(acc / ch);
                }
                s_wav_frames = frames;
                s_wav_pos = 0;
            }
            free(raw);
            break;
        } else {
            fseek(f, (long)sz, SEEK_CUR);
        }
    }
    fclose(f);
    printf("[wav] loaded %zu frames, ch=%d rate=%ld bits=%d\n", s_wav_frames, ch, rate, bits);
    fflush(stdout);
    return s_wav_mono != NULL;
}

static void wav_push(void)
{
    static int16_t buf[SYN_N];
    for (int i = 0; i < SYN_N; i++) {
        buf[i] = (s_wav_frames > 0) ? s_wav_mono[s_wav_pos] : 0;
        if (++s_wav_pos >= s_wav_frames) {
            s_wav_pos = 0;
        }
    }
    spectrum_gen_push(buf, SYN_N);
}


/* ---- 例程的假数据：直接从 ref 的 spectrum_1.h 里读 444 帧 × 4 频带 ---- */
#define DEMO_FRAMES_MAX 512
static uint16_t s_demo_frames[DEMO_FRAMES_MAX][4];
static int      s_demo_n;

static void load_demo_frames(void)
{
    const char *path = "C:/Users/Admin/Desktop/p4_desktop/ref/waveshare-7b/firmware/brookesia/"
                       "components/MusicPlayer/gui_music/assets/spectrum_1.h";
    FILE *f = fopen(path, "r");
    if (f == NULL) {
        printf("[demo] 读不到 spectrum_1.h\n");
        return;
    }
    static char buf[1 << 20];
    const size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    buf[n] = '\0';
    fclose(f);

    /* ★ 不能靠 fscanf 的固定格式：文件里是 "{ 0, 0, 0, 0, }," 这种松散写法，
     *   格式串差一个逗号就一条都读不到（实测载入 0 帧，环全灭）。
     *   这里按 '{' 分段、用 strtol 抓 4 个整数。 */
    const char *p = buf;
    while (*p != '\0' && s_demo_n < DEMO_FRAMES_MAX) {
        if (*p != '{') {
            p++;
            continue;
        }
        p++;
        long v[4] = {0, 0, 0, 0};
        int k = 0;
        while (k < 4 && *p != '\0') {
            char *endp = NULL;
            const long x = strtol(p, &endp, 10);
            if (endp == p) {
                if (*p == '}') {
                    break;
                }
                p++;
                continue;
            }
            v[k++] = x;
            p = endp;
        }
        if (k == 4) {
            for (int i = 0; i < 4; i++) {
                s_demo_frames[s_demo_n][i] = (uint16_t)v[i];
            }
            s_demo_n++;
        }
    }
    printf("[demo] 载入 %d 帧\n", s_demo_n);
    fflush(stdout);
}

/* 例程数据的量纲：band0 max 17 / band1 58 / band2 76 / band3 56 ⇒ 归一到 0..255 */
static void demo_bands(uint8_t out[4], uint32_t frame)
{
    /* 统一按 76 归一（各带归一会把 band0 放大 4.5 倍，柱长比出厂长一截） */
    if (s_demo_n <= 0) {
        out[0] = out[1] = out[2] = out[3] = 0;
        return;
    }
    const uint16_t *row = s_demo_frames[frame % (uint32_t)s_demo_n];
    for (int i = 0; i < 4; i++) {
        int v = (int)((float)row[i] * 255.0f / 76.0f);
        out[i] = (uint8_t)((v > 255) ? 255 : v);
    }
}

static lv_obj_t *s_page;
static int s_zero_bands;   /* argv[3]=zero ⇒ 喂全零频带（观察静音时是否旋转） */

static void spectrum_tick_cb(lv_timer_t *t)
{
    (void)t;
    if (s_wav_frames > 0) {
        wav_push();
    } else {
        synth_push();
    }
    uint8_t bands4[4];
    if (s_zero_bands == 3) {          /* stairs：高低交替，最容易看出台阶 */
        bands4[0] = 200; bands4[1] = 150; bands4[2] = 60; bands4[3] = 30;
    } else if (s_zero_bands == 2) {          /* 低电平：柱子刚探出封面，用来观察慢转 */
        bands4[0] = 86; bands4[1] = 70; bands4[2] = 52; bands4[3] = 38;  /* 矮柱刚露出封面 */
    } else if (s_zero_bands) {
        memset(bands4, 0, sizeof(bands4));
    } else if (s_use_demo_data) {
        demo_bands(bands4, s_tick++);
    } else {
        spectrum_gen_step_bands4(bands4);
    }
    player_page_set_bands4(s_page, bands4);

        /* 临时诊断：4 个频带 */
    static int dbg;
    if ((dbg++ % 30) == 0) {
        printf("[spec] bands=%u,%u,%u,%u\n", bands4[0], bands4[1], bands4[2], bands4[3]);
        fflush(stdout);
    }
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    lv_init();
    lv_display_t *disp = lv_sdl_window_create(1024, 600);
    if (disp == NULL) {
        fprintf(stderr, "[player] window create failed\n");
        return 1;
    }
    lv_sdl_window_set_title(disp, "p4 player page (code)");
    lv_sdl_mouse_create();
    lv_sdl_keyboard_create();

    float scale = (argc > 1) ? (float)atof(argv[1]) : 1.0f;
    s_use_demo_data = (argc > 2) ? atoi(argv[2]) : 0;   /* 0=真FFT 1=例程数据 */
    s_zero_bands = 0;
    if (argc > 3 && strcmp(argv[3], "zero") == 0) s_zero_bands = 1;
    if (argc > 3 && strcmp(argv[3], "low") == 0)  s_zero_bands = 2;
    if (argc > 3 && strcmp(argv[3], "stairs") == 0) s_zero_bands = 3;
    if (s_use_demo_data) {
        load_demo_frames();
    }
    /* demo 是白卡片配色 ⇒ 用 LIGHT 主题才复刻得到位 */
    ui_theme_set(&UI_THEME_LIGHT, NULL);

    lv_obj_t *page = player_page_create_ex(NULL, scale);
    if (page == NULL) {
        fprintf(stderr, "[player] page create failed\n");
        return 1;
    }
    s_page = page;
    spectrum_gen_init(48000);
    if (!wav_load("C:/Users/Admin/Desktop/p4_desktop/managed_components/espressif__usb_host_uac/test_app/main/new_epic.wav")) {
        printf("[wav] 没找到，退回合成信号\n");
    }
    lv_timer_create(spectrum_tick_cb, 33, NULL);   /* 30fps */
    printf("[player] page ready 1024x600\n");
    fflush(stdout);

    while (1) {
        uint32_t idle = lv_timer_handler();
        if (idle < 1) idle = 1;
        if (idle > 16) idle = 16;
        SDL_Delay(idle);
        if (lv_display_get_default() == NULL) {
            break;
        }
    }
    return 0;
}
