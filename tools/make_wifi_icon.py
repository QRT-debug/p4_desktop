# -*- coding: utf-8 -*-
"""画 WiFi 三档图标（96×96 RGBA，白色图形 + 透明背景），风格接近 Tabler/Material。

要点（之前那版糊就是缺这两条）：
  1) **圆头端点**——弧的两端各补一个半径 = 线宽/2 的圆，否则端点发方、视觉发糙；
  2) **4 倍超采样**——384 上画完再 LANCZOS 缩到 96，边缘才平滑。
弧用极坐标逐像素判定（PIL 的 arc+width 会向内加粗、多段累加成实心扇形，不能用）。
"""
import math
import os

from PIL import Image, ImageDraw

OUT = r"D:\p4\ui\.ai-workspace\generated-assets"
os.makedirs(OUT, exist_ok=True)
SS = 8                     # 超采样（放大 8 倍再缩，26px 也能平滑）
W = 26                     # ★ 输出尺寸必须等于画布控件尺寸：LVGL 图片不做自动缩放
S = W * SS

CX, CY = 13.0, 21.0        # 圆心（26 坐标系）
A0, A1 = 52.0, 128.0       # 弧的角度范围（朝上）
LW = 1.5                   # 线宽（26 坐标系）
POINT_R = 1.2              # 中心点半径
RINGS = (4.6, 8.6, 12.6)   # 三段弧的半径


def render(levels):
    img = Image.new("L", (S, S), 0)
    px = img.load()
    half = LW / 2.0

    def fill_disc(cx, cy, r):
        r2 = (r * SS) ** 2
        for y in range(int((cy - r) * SS) - 1, int((cy + r) * SS) + 2):
            for x in range(int((cx - r) * SS) - 1, int((cx + r) * SS) + 2):
                if 0 <= x < S and 0 <= y < S:
                    if (x / SS - cx) ** 2 + (y / SS - cy) ** 2 <= r2:
                        px[x, y] = 255

    # 中心点
    fill_disc(CX, CY, POINT_R)

    for rad in RINGS[:levels]:
        r_in, r_out = rad - half, rad + half
        for y in range(S):
            yy = (y + 0.5) / SS
            for x in range(S):
                xx = (x + 0.5) / SS
                dx, dy = xx - CX, CY - yy
                r = math.hypot(dx, dy)
                if r_in <= r <= r_out:
                    a = math.degrees(math.atan2(dy, dx))
                    if A0 <= a <= A1:
                        px[x, y] = 255
        # ★ 圆头端点
        for ang in (A0, A1):
            ex = CX + rad * math.cos(math.radians(ang))
            ey = CY - rad * math.sin(math.radians(ang))
            fill_disc(ex, ey, half)

    # ★ 裁掉留白再居中：否则图形在画布里只占一半，缩到 28px 后显得比别人小
    # ★★ 但 **0 档（只有中心点）绝对不能裁**：裁完只剩几个像素，拉回 26×26 会变成
    #    一个实心方块（模拟器实测：没信号时显示成灰方块）。
    if levels > 0:
        img = img.crop(img.getbbox())
        side = max(img.size)
        pad = Image.new("L", (side, side), 0)
        pad.paste(img, ((side - img.width) // 2, (side - img.height) // 2))
        img = pad.resize((W, W), Image.LANCZOS)
    else:
        img = img.resize((W, W), Image.LANCZOS)
    white = Image.new("RGBA", (W, W), (255, 255, 255, 255))
    out = Image.new("RGBA", (W, W), (255, 255, 255, 0))
    return Image.composite(white, out, img)


for lv in (0, 1, 2, 3):
    p = os.path.join(OUT, "wifi_l%d.png" % lv)
    render(lv).save(p)
    print(p)
