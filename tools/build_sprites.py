# -*- coding: utf-8 -*-
"""打包 6 套 Q 版爱弥斯精灵 -> assets/aemeath_pack.bin（烧到 assets 分区 @0xC20000）

需要 Pillow + lz4（用 tools/pcmon/.venv/Scripts/python.exe 运行）：
    tools/pcmon/.venv/Scripts/python.exe tools/build_sprites.py

格式 PCM2（小端）：
    'PCM2'            4B
    u16 ngroups       组数（=6）
    u16 total_frames  总帧数
    组表 ngroups×4B:   u16 frame_ms, u16 nframes
    帧表 total×8B+data: u32 clen, u32 raw(=200*200*3: 565+A8), clen 字节 LZ4 block
组顺序（与 ui_pc_page.c 的 enum 一致）：
    0 DEFAULT(6cc4 睁眼静看) 1 HAPPY(c4a8 举手开心/告警) 2 EXCITED(7aabba 兴奋举臂/满载)
    3 BUSY(bc49ef 活力/高载)  4 RELAX(35d2 眯眼开心/轻松) 5 SLEEPY(da80 张望打盹/离线)
像素：每帧 = RGB565 小端(W*H*2) + A8 透明遮罩(W*H)，即 LVGL LV_COLOR_FORMAT_RGB565A8；透明处 RGB 填左栏底色 C_RAIL #0c142b。
"""
import os, struct, sys
from PIL import Image
import lz4.block

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "assets", "aemeath")
OUT = os.path.join(ROOT, "assets", "aemeath_pack.bin")
W = H = 200
RAIL = (0x0c, 0x14, 0x2b)

GROUPS = [
    ("DEFAULT", "default_6cc4.gif", 110),
    ("HAPPY",   "happy_c4a8.gif",   110),
    ("EXCITED", "excited_7aabba.gif", 110),
    ("BUSY",    "busy_bc49ef.gif",  110),
    ("RELAX",   "relax_35d2.gif",   110),
    ("SLEEPY",  "sleepy_da80.gif",  110),
]

def rgb565(r, g, b):
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)

def frame_to_565(im):
    """一帧 → LVGL RGB565A8：先 RGB565 像素（W*H*2，小端），再 A8 透明遮罩（W*H）。"""
    im = im.convert("RGBA")
    if im.size != (W, H):
        raise SystemExit("bad size %r" % (im.size,))
    px = im.load()
    out = bytearray(W * H * 3)
    k = 0
    m = W * H * 2
    for y in range(H):
        for x in range(W):
            r, g, b, a = px[x, y]
            if a < 8:
                r, g, b = RAIL
            v = rgb565(r, g, b)
            out[k] = v & 0xFF
            out[k + 1] = (v >> 8) & 0xFF
            out[m + y * W + x] = a
            k += 2
    return bytes(out)

def main():
    group_hdr = []
    frames = []
    print("group        frames  raw/frame  compressed total")
    for name, fn, ms in GROUPS:
        path = os.path.join(SRC, fn)
        im = Image.open(path)
        n = getattr(im, "n_frames", 1)
        gs = 0
        for i in range(n):
            im.seek(i)
            raw = frame_to_565(im)
            comp = lz4.block.compress(raw, store_size=False)
            assert lz4.block.decompress(comp, uncompressed_size=len(raw)) == raw
            frames.append((comp, len(raw)))
            gs += len(comp)
        group_hdr.append((ms, n))
        print(f"{name:10s} {n:6d}  {W*H*2:9d}  {gs:10d}  ({gs/n:6.0f} B/frame)")
    with open(OUT, "wb") as f:
        f.write(b"PCM2")
        f.write(struct.pack("<HH", len(GROUPS), len(frames)))
        for ms, n in group_hdr:
            f.write(struct.pack("<HH", ms, n))
        for comp, rawlen in frames:
            f.write(struct.pack("<II", len(comp), rawlen))
            f.write(comp)
    print(f"\nwrote {OUT}: {os.path.getsize(OUT)} bytes, {len(GROUPS)} groups, {len(frames)} frames")

if __name__ == "__main__":
    main()
