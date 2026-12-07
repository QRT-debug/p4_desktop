/**
 * @file spectrum_gen.h
 * @brief 真频谱引擎：PCM → 48 个归一化频带值
 *
 * 为什么自己写 FFT 而不用 gmf_fft：
 *   1) gmf_fft 是 ESP-IDF 组件（依赖 heap / PIE 汇编），**PC 模拟器编不了**；
 *      两边用不同实现 ⇒ 必然分叉，模拟器上看到的和板子上不一样。
 *   2) 1024 点浮点 radix-2 在这里约几百 µs，30fps 下只占 ~1% 一核，够用。
 *   以后要提速可以只换 `fft_radix2()` 的内部实现（接口不变）。
 *
 * 线程模型：
 *   - `spectrum_gen_push()` 由**音频写入线程**调用：只做 memcpy 进环形缓冲，不做计算
 *   - `spectrum_gen_step()` 由 **30fps 的 UI 定时器**调用：取 1024 点做 FFT
 *   ⇒ 音频线程永远不会被 FFT 阻塞
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SPEC_BINS 48
/* 2048 而不是 1024：48kHz 下 1024 点的 bin 宽 46.9Hz，
 * 40~60Hz 那一带不足一个 bin，最低 4 个频带会全落在同一个 bin 上（实测 f0..f5 相同）。
 * 2048 点 bin 宽 23.4Hz，低频才分得开；2048 点 FFT 成本约为 1024 的 2 倍，仍可接受。 */
#define SPEC_FFT_N 2048

/** 初始化（采样率用于频率→bin 的换算；可重复调用以换采样率） */
void spectrum_gen_init(int sample_rate);

/** 音频线程调用：把 PCM（单声道 int16）推进环形缓冲 */
void spectrum_gen_push(const int16_t *pcm, int n);

/**
 * @brief 算一帧：做 FFT、分频带、时域平滑，输出 48 个 0..255 的值
 * @param out 至少 SPEC_BINS 字节
 * @return true 表示本次有足够样本、值有效
 */
bool spectrum_gen_step(uint8_t *out);

/**
 * @brief 只算出厂 demo 用的 4 个频带（0..255），供"照 demo 排布"的环使用
 *        分界：50-250Hz / 250-1000Hz / 1k-4kHz / 4k-16kHz
 */
bool spectrum_gen_step_bands4(uint8_t bands[4]);

/** 当前缓冲里够不够算一帧（供调用方判断要不要 step） */
bool spectrum_gen_ready(void);

/** 静音：衰减到 0（暂停/停止时用） */
void spectrum_gen_reset(void);

#ifdef __cplusplus
}
#endif
