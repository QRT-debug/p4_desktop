/**
 * @file spectrum_gen.c
 * @brief PCM → 48 频带值的实现（环形缓冲 + Hann 窗 + radix-2 FFT + 对数分带 + 平滑）
 */
#include "spectrum_gen.h"

#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* 环形缓冲：留 8 帧余量，防止 UI 卡一下就把数据冲掉 */
#define RB_LEN  (SPEC_FFT_N * 8)

static int16_t s_rb[RB_LEN];
static volatile int s_rb_w;          /* 写入位置（只由音频线程推进） */
static volatile int s_rb_count;      /* 已写入但未被消费的样本数 */

static float    s_hann[SPEC_FFT_N];
static float    s_re[SPEC_FFT_N];
static float    s_im[SPEC_FFT_N];
static float    s_tw_re[SPEC_FFT_N / 2];
static float    s_tw_im[SPEC_FFT_N / 2];
static int      s_bitrev[SPEC_FFT_N];

/* 每个频带对应的 FFT bin 区间（对数分布，低频窄、高频宽） */
static int      s_band_lo[SPEC_BINS];
static int      s_band_hi[SPEC_BINS];

static uint8_t  s_out[SPEC_BINS];
static int      s_sample_rate = 48000;
static bool     s_inited;

static void fft_init_tables(void)
{
    for (int i = 0; i < SPEC_FFT_N; i++) {
        s_hann[i] = 0.5f * (1.0f - cosf(2.0f * (float)M_PI * (float)i / (float)(SPEC_FFT_N - 1)));
    }
    for (int i = 0; i < SPEC_FFT_N / 2; i++) {
        const float a = -2.0f * (float)M_PI * (float)i / (float)SPEC_FFT_N;
        s_tw_re[i] = cosf(a);
        s_tw_im[i] = sinf(a);
    }
    /* 位反转表 */
    int bits = 0;
    while ((1 << bits) < SPEC_FFT_N) {
        bits++;
    }
    for (int i = 0; i < SPEC_FFT_N; i++) {
        int r = 0;
        for (int b = 0; b < bits; b++) {
            if (i & (1 << b)) {
                r |= 1 << (bits - 1 - b);
            }
        }
        s_bitrev[i] = r;
    }
}

/* 原地 radix-2 复数 FFT（输入已在 s_re/s_im） */
static void fft_radix2(void)
{
    for (int i = 0; i < SPEC_FFT_N; i++) {
        const int j = s_bitrev[i];
        if (j > i) {
            float t = s_re[i]; s_re[i] = s_re[j]; s_re[j] = t;
            t = s_im[i];       s_im[i] = s_im[j]; s_im[j] = t;
        }
    }
    for (int len = 2; len <= SPEC_FFT_N; len <<= 1) {
        const int half = len >> 1;
        const int step = SPEC_FFT_N / len;
        for (int i = 0; i < SPEC_FFT_N; i += len) {
            for (int k = 0; k < half; k++) {
                const float wr = s_tw_re[k * step];
                const float wi = s_tw_im[k * step];
                const int   a = i + k;
                const int   b = a + half;
                const float tr = s_re[b] * wr - s_im[b] * wi;
                const float ti = s_re[b] * wi + s_im[b] * wr;
                s_re[b] = s_re[a] - tr;
                s_im[b] = s_im[a] - ti;
                s_re[a] += tr;
                s_im[a] += ti;
            }
        }
    }
}

void spectrum_gen_init(int sample_rate)
{
    s_sample_rate = (sample_rate > 8000) ? sample_rate : 48000;
    if (!s_inited) {
        fft_init_tables();
        s_inited = true;
    }
    memset(s_rb, 0, sizeof(s_rb));
    s_rb_w = 0;
    s_rb_count = 0;
    memset(s_out, 0, sizeof(s_out));

    /* 对数分带：50 Hz .. 16 kHz，48 段，**严格递进不重叠**。
     * 之前相邻频带会落进同一个 FFT bin ⇒ 出现 237,237,237 这种重复值，
     * 画出来像一根特别粗的柱子（低频段尤其明显）。 */
    const double nyq = (double)s_sample_rate / 2.0;
    double f_lo = 50.0;
    double f_hi = (nyq < 16000.0) ? nyq : 16000.0;
    const double bin_hz = (double)s_sample_rate / (double)SPEC_FFT_N;
    int prev_hi = 1;
    for (int i = 0; i < SPEC_BINS; i++) {
        const double r0 = pow(f_hi / f_lo, (double)i / (double)SPEC_BINS);
        const double r1 = pow(f_hi / f_lo, (double)(i + 1) / (double)SPEC_BINS);
        int lo = (int)(f_lo * r0 / bin_hz);
        int hi = (int)(f_lo * r1 / bin_hz);
        if (lo < prev_hi) {
            lo = prev_hi;                 /* 关键：至少比上一段高 */
        }
        if (hi <= lo) {
            hi = lo + 1;
        }
        if (hi > SPEC_FFT_N / 2 - 1) {
            hi = SPEC_FFT_N / 2 - 1;
        }
        if (lo >= hi) {
            lo = hi - 1;                  /* 到顶了就退一格，避免空段 */
        }
        s_band_lo[i] = lo;
        s_band_hi[i] = hi;
        prev_hi = hi;
    }
}

void spectrum_gen_push(const int16_t *pcm, int n)
{
    if (pcm == NULL || n <= 0) {
        return;
    }
    if (n > RB_LEN) {
        pcm += (n - RB_LEN);
        n = RB_LEN;
    }
    for (int i = 0; i < n; i++) {
        s_rb[s_rb_w] = pcm[i];
        s_rb_w = (s_rb_w + 1) % RB_LEN;
    }
    /* 只有一写一读，计数可能短暂不准，够用即可 */
    s_rb_count += n;
    if (s_rb_count > RB_LEN) {
        s_rb_count = RB_LEN;
    }
}

bool spectrum_gen_ready(void)
{
    return s_rb_count >= SPEC_FFT_N;
}

bool spectrum_gen_step(uint8_t *out)
{
    if (out == NULL) {
        return false;
    }
    if (s_rb_count < SPEC_FFT_N) {
        /* 数据不够：让值缓慢回落，而不是突然归零 */
        for (int i = 0; i < SPEC_BINS; i++) {
            s_out[i] = (uint8_t)((s_out[i] * 7) / 8);
        }
        memcpy(out, s_out, SPEC_BINS);
        return false;
    }

    /* 取最近 1024 个样本（只读快照，不动写指针） */
    int start = s_rb_w - SPEC_FFT_N;
    if (start < 0) {
        start += RB_LEN;
    }
    for (int i = 0; i < SPEC_FFT_N; i++) {
        const int idx = (start + i) % RB_LEN;
        const float x = (float)s_rb[idx] / 32768.0f;
        s_re[i] = x * s_hann[i];
        s_im[i] = 0.0f;
    }
    s_rb_count = 0;

    fft_radix2();

    /* 每带取**区间平均幅度**（峰值会把"低频长高频短"抹平成均匀一圈），
     * 并按 FFT 长度归一化：Hann 窗下 A 幅正弦的峰值 bin ≈ A·N/4。 */
    float db[SPEC_BINS];
    float db_max = -140.0f;
    for (int i = 0; i < SPEC_BINS; i++) {
        float sum = 0.0f;
        int n = 0;
        for (int b = s_band_lo[i]; b < s_band_hi[i]; b++) {
            sum += sqrtf(s_re[b] * s_re[b] + s_im[b] * s_im[b]);
            n++;
        }
        const float mag = (n > 0) ? (sum / (float)n) : 0.0f;
        const float amp = mag * 4.0f / (float)SPEC_FFT_N;
        db[i] = 20.0f * log10f(amp + 1e-9f);
        if (db[i] > db_max) {
            db_max = db[i];
        }
    }

    /* 自动增益：以本帧最强频带为参考，向下 50 dB 铺满 0..255。
     * ★ 曲线用 gamma 2.0（**压向短柱**），不是 0.75：
     *   0.75 会把中间值抬到 200+，整圈变成"全是蓝长柱"；
     *   出厂那种观感是"多数柱只有 20% 长（淡紫），少数顶到 100%（蓝）"，
     *   也就是分布严重偏斜 —— gamma > 1 才有这个效果。 */
    const float floor_db = db_max - 50.0f;
    for (int i = 0; i < SPEC_BINS; i++) {
        float t = (db[i] - floor_db) / 50.0f;
        if (t < 0.0f) {
            t = 0.0f;
        }
        if (t > 1.0f) {
            t = 1.0f;
        }
        int v = (int)(255.0f * powf(t, 2.0f));
        if (v < 22) {
            v = 0;      /* 低于 9% 直接灭掉：否则每根只露几个像素，看着像"细毛边" */
        }
        if (v > s_out[i]) {
            s_out[i] = (uint8_t)v;                      /* 上升快 */
        } else {
            s_out[i] = (uint8_t)((s_out[i] * 3 + v) / 4); /* 下降慢 */
        }
    }

    memcpy(out, s_out, SPEC_BINS);
    return true;
}

void spectrum_gen_reset(void)
{
    memset(s_out, 0, sizeof(s_out));
    s_rb_count = 0;
}

/* 4 个频带的分界（Hz） */
static const double s_band4_edges[5] = {50.0, 250.0, 1000.0, 4000.0, 16000.0};

bool spectrum_gen_step_bands4(uint8_t bands[4])
{
    if (bands == NULL || s_rb_count < SPEC_FFT_N) {
        for (int i = 0; i < 4; i++) {
            bands[i] = 0;
        }
        return false;
    }

    int start = s_rb_w - SPEC_FFT_N;
    if (start < 0) {
        start += RB_LEN;
    }
    for (int i = 0; i < SPEC_FFT_N; i++) {
        const int idx = (start + i) % RB_LEN;
        const float x = (float)s_rb[idx] / 32768.0f;
        s_re[i] = x * s_hann[i];
        s_im[i] = 0.0f;
    }
    s_rb_count = 0;
    fft_radix2();

    const double bin_hz = (double)s_sample_rate / (double)SPEC_FFT_N;
    float db[4];
    float db_max = -140.0f;
    for (int b = 0; b < 4; b++) {
        int lo = (int)(s_band4_edges[b] / bin_hz);
        int hi = (int)(s_band4_edges[b + 1] / bin_hz);
        if (lo < 1) {
            lo = 1;
        }
        if (hi <= lo) {
            hi = lo + 1;
        }
        if (hi > SPEC_FFT_N / 2 - 1) {
            hi = SPEC_FFT_N / 2 - 1;
        }
        float sum = 0.0f;
        for (int k = lo; k < hi; k++) {
            sum += sqrtf(s_re[k] * s_re[k] + s_im[k] * s_im[k]);
        }
        const float amp = (sum / (float)(hi - lo)) * 4.0f / (float)SPEC_FFT_N;
        db[b] = 20.0f * log10f(amp + 1e-9f);
        if (db[b] > db_max) {
            db_max = db[b];
        }
    }

    /* ★ 每带各自归一化（各自跟踪峰值），而不是共用本帧最大值。
     *   共用时：低频在真实音乐里永远最强 ⇒ band0 恒为 255 ⇒ 而 band0 在 demo 的排布里
     *   作用于**全部 20 根柱子** ⇒ 整圈被填平，看起来像个竖棱的垃圾桶。
     *   各自归一化后，4 个频带各有各的起伏，才是 dembe 那种"4 组、组内有长短"的样子。 */
    static float s_peak_db[4] = {-140.0f, -140.0f, -140.0f, -140.0f};
    const float frame_floor = db_max - 45.0f;      /* 太弱的带直接判静音，别把底噪放大 */

    for (int b = 0; b < 4; b++) {
        if (db[b] > s_peak_db[b]) {
            s_peak_db[b] = db[b];
        } else {
            s_peak_db[b] -= 0.35f;                 /* 峰值缓慢回落（约 1.5 dB/s） */
            if (s_peak_db[b] < -100.0f) {
                s_peak_db[b] = -100.0f;
            }
        }

        if (db[b] < frame_floor || s_peak_db[b] < -95.0f) {
            bands[b] = 0;
            continue;
        }

        float t = (db[b] - (s_peak_db[b] - 35.0f)) / 35.0f;   /* 相对自己的峰值，向下 35dB */
        if (t < 0.0f) {
            t = 0.0f;
        }
        if (t > 1.0f) {
            t = 1.0f;
        }
        int v = (int)(255.0f * powf(t, 1.4f));
        if (v < 22) {
            v = 0;
        }
        bands[b] = (uint8_t)v;
    }
    return true;
}
