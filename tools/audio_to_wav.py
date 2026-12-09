# -*- coding: utf-8 -*-
"""MP3 → WAV，按本板固件的音频规格输出。

规格依据（代码为准，不是猜的）：
  * `components/board/include/board.h:63`  BOARD_AUDIO_SAMPLE_RATE = **48000**
  * `components/board/board_audio.c:54`     I2S_SLOT_MODE_**MONO**（板子只有一个喇叭）
  * `components/board/board_audio.c:138`   bits_per_sample = **16**
⇒ 默认输出 **48000 Hz / 16 bit / 单声道 PCM**。

用法：
  python tools/mp3_to_wav.py 歌.mp3                → 同目录同名 .wav
  python tools/mp3_to_wav.py 目录                 → 目录里所有 mp3 批量转
  python tools/mp3_to_wav.py 歌.mp3 -o D:/wav      → 指定输出目录
  python tools/mp3_to_wav.py 歌.mp3 --stereo       → 保留立体声（本板不需要）
  python tools/mp3_to_wav.py 歌.mp3 --rate 44100   → 改采样率（不推荐，见下）

★ 为什么固定 48k：板子 I2S/DAC 按 48k 固定跑，喂 44.1k 会被 codec 重采样（音质略损）；
  若固件按文件采样率重开 codec，则 44.1k 也能放但会多一次开关机的爆音。
★ 空间提醒：48k/16bit/单声道 = **96 KB/s**。FAT32 分区 11.8 MB ⇒ 只能放 ~2 分钟。
  整首歌请考虑 22.05k/单声道（44 KB/s，~4.5 分钟）——但板子会重采样，音质会降。
"""
import argparse
import os
import sys
import wave

try:
    import miniaudio
except ImportError:
    sys.exit("缺少依赖：python -m pip install miniaudio")


def convert(src, dst, rate, channels):
    # ★ 先读进内存再解码：miniaudio 的 decode_file 在 Windows 上**打不开中文路径**
    #   （实测返回 -7 failed to decode file），Python 自己读就没这个问题。
    with open(src, "rb") as f:
        raw = f.read()
    dec = miniaudio.decode(
        raw,
        output_format=miniaudio.SampleFormat.SIGNED16,
        nchannels=channels,
        sample_rate=rate,
    )
    with wave.open(dst, "wb") as w:
        w.setnchannels(channels)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(dec.samples.tobytes() if hasattr(dec.samples, "tobytes") else dec.samples)
    secs = dec.num_frames / float(rate)
    size = os.path.getsize(dst)
    print("  %s\n    → %s\n    %.1f s / %.1f KB (%.0f KB/s)"
          % (os.path.basename(src), os.path.basename(dst),
             secs, size / 1024.0, size / 1024.0 / max(secs, 0.1)))


def main():
    ap = argparse.ArgumentParser(description="MP3 → WAV（48k/16bit/单声道，匹配本板）")
    ap.add_argument("src", help="mp3 文件或目录")
    ap.add_argument("-o", "--out", help="输出目录（默认与源文件同目录）")
    ap.add_argument("--rate", type=int, default=48000, help="采样率，默认 48000")
    ap.add_argument("--stereo", action="store_true", help="保留立体声（本板为单声道，默认不保留）")
    a = ap.parse_args()

    channels = 2 if a.stereo else 1
    outdir = a.out or None
    if outdir and not os.path.isdir(outdir):
        os.makedirs(outdir, exist_ok=True)

    if os.path.isdir(a.src):
        files = [os.path.join(a.src, f) for f in sorted(os.listdir(a.src))
                 if f.lower().endswith((".mp3", ".m4a", ".flac", ".ogg", ".wav"))]
    else:
        files = [a.src]

    if not files:
        sys.exit("没找到可转换的音频文件")

    print("规格：%d Hz / 16 bit / %s" % (a.rate, "立体声" if channels == 2 else "单声道"))
    for f in files:
        dst = os.path.join(outdir or os.path.dirname(os.path.abspath(f)),
                           os.path.splitext(os.path.basename(f))[0] + ".wav")
        try:
            convert(f, dst, a.rate, channels)
        except Exception as e:
            print("  失败 %s: %s" % (os.path.basename(f), e))


main()
