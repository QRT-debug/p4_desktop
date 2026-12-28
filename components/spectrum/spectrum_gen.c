/**
 * @file spectrum_gen.c
 * @brief PCM → 48 频带值的实现（环形缓冲 + Hann 窗 + radix-2 FFT + 对数分带 + 平滑）
 */
#include "spectrum_gen.h"
#include "esp_attr.h"

#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* 环形缓冲：留 8 帧余量，防止 UI 卡一下就把数据冲掉 */
#define RB_LEN  (SPEC_FFT_N * 8)

static EXT_RAM_BSS_ATTR int16_t s_rb[RB_LEN];   /* 32KB：仅做线性环形拷贝/读取 → 放 PSRAM，省内部 DMA RAM */
static volatile int s_rb_w;          /* 写入位置（只由音频线程推进） */
static volatile int s_rb_count;      /* 已写入但未被消费的样本数 */
static volatile uint32_t s_rb_total; /* 累计写入总量（用于判断"缓冲动里够不够一帧"） */

static EXT_RAM_BSS_ATTR float s_hann[SPEC_FFT_N];
static float    s_re[SPEC_FFT_N];
static float    s_im[SPEC_FFT_N];
static float    s_tw_re[SPEC_FFT_N / 2];
static float    s_tw_im[SPEC_FFT_N / 2];
static EXT_RAM_BSS_ATTR int s_bitrev[SPEC_FFT_N];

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

    /* 对数分带：50 Hz .. **8 kHz**，48 段，**严格递进不重叠**。
     * ★ 2026-12-08 实测：上限 16kHz 时后 1/4 频带的原始值恒为 0（音乐到 8kHz 以上没能量），
     *   48 根柱右半边永远贴地 = 看起来像"水位线"。收到 8kHz 让柱子落在有内容的地方。
     * 之前相邻频带会落进同一个 FFT bin ⇒ 出现 237,237,237 这种重复值，
     * 画出来像一根特别粗的柱子（低频段尤其明显）。 */
    const double nyq = (double)s_sample_rate / 2.0;
    double f_lo = 50.0;
    double f_hi = (nyq < 8000.0) ? nyq : 8000.0;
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
    s_rb_total += (uint32_t)n;
}

bool spectrum_gen_ready(void)
{
    return s_rb_count >= SPEC_FFT_N;
}

/* 静音判据：累计写入量长时间不变 ⇒ 没有新样本（播放已停） */
static bool data_idle(void)
{
    static uint32_t s_last;
    static int s_idle;
    if (s_rb_total == s_last) {
        if (s_idle < 1000) {
            s_idle++;
        }
    } else {
        s_idle = 0;
        s_last = s_rb_total;
    }
    return s_idle > 8;                 /* ≈260ms */
}


/* ★ 同一批样本只算一次 FFT：
 *   4 带和 48 bin 两个出口以前各算一遍（每 16ms 两次 2048 点 FFT），
 *   数据完全相同 ⇒ 白白多一倍算力。这里按"累计写入量"做缓存。 */
static uint32_t s_fft_stamp = 0xFFFFFFFFu;

static bool fft_ensure(void)
{
    if (s_rb_total < SPEC_FFT_N) {
        return false;
    }
    if (s_fft_stamp == s_rb_total) {
        return true;                    /* 这批样本已经算过，直接复用 */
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
    s_fft_stamp = s_rb_total;
    return true;
}

bool spectrum_gen_step(uint8_t *out)
{
    if (out == NULL) {
        return false;
    }
    if (data_idle()) {                 /* 播放已停 ⇒ 直接归零，别拿旧样本反复重算 */
        for (int i = 0; i < SPEC_BINS; i++) {
            s_out[i] = 0;
        }
        memcpy(out, s_out, SPEC_BINS);
        return true;
    }

    if (!fft_ensure()) {              /* 数据不够：让值缓慢回落，而不是突然归零 */
        for (int i = 0; i < SPEC_BINS; i++) {
            s_out[i] = (uint8_t)((s_out[i] * 7) / 8);
        }
        memcpy(out, s_out, SPEC_BINS);
        return false;
    }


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
    /* ★ 2026-12-08 调：原参数（50dB + gamma2 + 低于 22 灭零）是给"圆形环那种稀疏长柱"调的，
     *   用在**全屏密频谱**上会把大部分 bin 压成 0 ⇒ 只剩底部一条"水位线"（照片已证）。
     *   密频谱要的是**连续起伏**：范围收窄到 30dB、gamma 1.0、不灭零。 */
    const float floor_db = db_max - 30.0f;
    for (int i = 0; i < SPEC_BINS; i++) {
        /* ★ 高频补偿：音乐能量天然集中在中低频，48 个 bin 铺到 16kHz 时右半边基本是 0
         *   （实测 raw 末段 37/0）⇒ 不补偿就只剩左边有柱子。每 bin 约 +0.45dB。 */
        const float tilt = (float)i * 0.45f;
        float t = (db[i] + tilt - floor_db) / 30.0f;
        if (t < 0.0f) {
            t = 0.0f;
        }
        if (t > 1.0f) {
            t = 1.0f;
        }
        int v = (int)(255.0f * t);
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
/* ★ 分界照例程的"角色"来定，不是按频谱习惯等分：
 *   例程里 band0 铺满整圈（当底色）且**最弱**，band1 才是主干。
 *   所以 band0 取 sub-bass（40-90Hz，通常能量小），让 band1（90-400）承担主贝斯。
 *   之前把 50-250 放在 band0 ⇒ 整圈永远满格，看起来像"面具轮廓"。 */
static const double s_band4_edges[5] = {40.0, 90.0, 300.0, 1200.0, 8000.0};

bool spectrum_gen_step_bands4(uint8_t bands[4])
{
    /* ★ 静音检测：没有任何新样本进来时，不能继续用最后那 2048 个样本"重算"——
     *   那样柱子会停在原值，而环的旋转逻辑照转，看起来就是"没放歌也在跳"（实测）。
     *   判据用"累计写入量有没有变化"，不依赖定时器（模拟器也能用）。 */
    {
        static uint32_t s_last_total;
        static int s_idle;
        if (s_rb_total == s_last_total) {
            if (s_idle < 1000) {
                s_idle++;
            }
        } else {
            s_idle = 0;
            s_last_total = s_rb_total;
        }
        if (s_idle > 8) {                      /* ≈260ms 没新样本 ⇒ 判静音 */
            for (int b = 0; b < 4; b++) {
                bands[b] = 0;
            }
            return true;
        }
    }

    if (bands == NULL || !fft_ensure()) {
        for (int i = 0; i < 4; i++) {
            bands[i] = 0;
        }
        return false;
    }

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

    /* ★★ 包络跟随（快起快落）——"弹跳感"的来源。
     *   之前用"慢速峰值跟踪"（0.5 dB/帧回落）⇒ 每帧数值几乎不变 ⇒ 柱子像静止的面具。
     *   现在：
     *     target = 本帧 dB 在 [峰值-40dB, 峰值] 里的位置（0..1）
     *     上升：立刻跟到 85%（鼓点一到就弹起来）
     *     下降：每帧只回 35%（约 3~4 帧落回去，30fps 下 ≈ 120ms，有"回落"的手感）
     */
    static float s_env[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    /* ★ 鼓点脉冲：低频能量"突增"时打一记再衰减。
     *   例程的环能塌到 21 是假数据里有空拍；真实音乐能量平稳，光靠包络永远"不跳"。
     *   所有可视化器都靠 onset 检测制造这个"弹"。 */
    static float s_avg_db0 = -80.0f;      /* 低频慢平均（约 200ms），用来判断"突增" */
    static float s_punch = 0.0f;          /* 0..1，脉冲强度 */

    /* ★★ 固定参考电平，**不追峰值**。
     *   之前用自适应峰值：它一直追着最响处 ⇒ 每个频带长期贴着自己的顶 ⇒ 环不动（实测恒 240+）。
     *   例程能"塌回 21"是它的假数据里有真空拍；真实音乐没空拍，但有真实强弱 ——
     *   用固定参考就能照实反映，鼓点来了就弹、走了就落。 */
    const float FLOOR_DB = -52.0f;             /* 低于它 = 静音 */
    const float RANGE_DB = 40.0f;              /* -52..-12 dB 铺满 0..255 */
    static const float tilt_db[4] = {0.0f, -3.0f, -7.0f, -11.0f};
    /* ★ 视觉权重：照例程的振幅比例（band0 只有 0..17，是整圈的"底色"）。
     *   band0 铺满 20 根柱 ⇒ 权重低一点，环才有"底色短、主柱长"的层次；
     *   不这样做四个带数值接近，整圈会一样长、颜色也一色（板上实测 138/125/40/0）。 */
    static const float weight[4] = {0.50f, 1.00f, 0.78f, 0.58f};

    for (int b = 0; b < 4; b++) {
        float target = (db[b] + tilt_db[b] - FLOOR_DB) / RANGE_DB;
        if (target < 0.0f) {
            target = 0.0f;
        }
        if (target > 1.0f) {
            target = 1.0f;
        }
        target = powf(target, 1.2f) * weight[b];

        /* 快起快落：鼓点 1 帧弹起，3~4 帧落回（30fps ≈ 100ms） */
        /* ★ 2026-12-08 定稿：回到 0.92 / 0.41 —— 这是用户认可的打点手感（"起得快、落得快"）。
         *   更早试过 0.50 / 0.32（更平滑），结果弹跳感几乎消失，用户不接受。
         *   ⇒ 打点手感优先，抖动靠"灵敏的 onset 检测 + 短促脉冲"来表现，而不是靠平滑。 */
        const float k = (target > s_env[b]) ? 0.92f : 0.41f;
        s_env[b] += (target - s_env[b]) * k;
        if (s_env[b] < 0.0f) {
            s_env[b] = 0.0f;
        }

        int v = (int)(255.0f * s_env[b]);

        /* 脉冲只加在低频带（b=0，铺满整圈 ⇒ 整环"呼吸"）与 band1（主干）上 */
        if (b <= 1) {
            v += (int)(s_punch * ((b == 0) ? 120.0f : 68.0f));
            if (v > 255) {
                v = 255;
            }
        }
        /* ★ "落低"用这个实现，不是放慢回落（回落放慢会让柱停在高位、打点对比变小）。
         *   门槛 30 实测"空得太干净"（用户反馈）⇒ 收到 20：安静时留一点点微光。 */
        if (v < 20) {
            v = 0;
        }
        bands[b] = (uint8_t)v;
    }

    /* onset：低频 dB 比慢平均高 4dB 以上 = 一次鼓点；脉冲每帧衰减 12%（≈150ms） */
    {
        const float ba = db[0];
        s_avg_db0 += (ba - s_avg_db0) * 0.15f;
        const float onset = ba - s_avg_db0;
        /* ★ 2026-12-08：阈值 4dB 太高 ⇒ 弱鼓点（2~3dB 突起）完全不触发，
         *   表现就是"弹跳感有时候有有时候没有"。2.5dB 触发、9dB 到满，
         *   让中等强度的鼓点也能弹出可见的一下。 */
        if (onset > 2.5f) {
            float p = (onset - 2.5f) / 9.0f;
            if (p > 1.0f) {
                p = 1.0f;
            }
            if (p > s_punch) {
                s_punch = p;
            }
        }
        s_punch *= 0.88f;
        if (s_punch < 0.03f) {
            s_punch = 0.0f;
        }
    }

    return true;
}
