# -*- coding: utf-8 -*-
"""画右上角状态图标：96×96 RGBA，白色图形 + 透明背景。

做法：在 SS 倍大的画布上按极坐标逐像素判定圆环（形状绝对精确），
再用 LANCZOS 缩小 ⇒ 边缘平滑、线宽可控。
PIL 的 ImageDraw.arc 线宽是从椭圆边界向内加粗，多段会累加成实心扇形，不能用。

产物：wifi_l1/2/3.png（点 + 1/2/3 段弧 = 信号三档）、sd.png
"""
import math
import os

from PIL import Image

SS = 3
OUT_SIZE = 96
S = OUT_SIZE * SS
OUT = r"D:\p4\ui\.ai-workspace\generated-assets"
os.makedirs(OUT, exist_ok=True)


def paint_wifi(levels):
    img = Image.new("L", (S, S), 0)
    px = img.load()
    cx, cy = 48 * SS, 78 * SS
    point_r = 4.2 * SS
    rings = ((12.0, 15.5), (23.5, 27.0), (35.0, 38.5))   # 内/中/外（96 画布单位）
    for y in range(S):
        for x in range(S):
            dx, dy = x - cx + 0.5, cy - y - 0.5
            r = math.hypot(dx, dy)
            if r <= point_r:
                px[x, y] = 255
                continue
            for rin, rout in rings[:levels]:
                if rin * SS <= r <= rout * SS:
                    a = math.degrees(math.atan2(dy, dx))
                    if 45 <= a <= 135:                   # 朝上 ±45°
                        px[x, y] = 255
    return img.resize((OUT_SIZE, OUT_SIZE), Image.LANCZOS)


def paint_sd():
    img = Image.new("L", (S, S), 0)
    px = img.load()
    x0, y0, x1, y1, rad = 26 * SS, 14 * SS, 70 * SS, 82 * SS, 7 * SS
    holes = [(cx - 4 * SS, cx + 4 * SS) for cx in (36 * SS, 48 * SS, 60 * SS)]
    for y in range(S):
        for x in range(S):
            inside = x0 <= x <= x1 and y0 <= y <= y1
            for cxr, cyr, left, top in ((x0 + rad, y0 + rad, True, True),
                                        (x1 - rad, y0 + rad, False, True),
                                        (x0 + rad, y1 - rad, True, False),
                                        (x1 - rad, y1 - rad, False, False)):
                near_x = (x < x0 + rad) if left else (x > x1 - rad)
                near_y = (y < y0 + rad) if top else (y > y1 - rad)
                if near_x and near_y and (x - cxr) ** 2 + (y - cyr) ** 2 > rad * rad:
                    inside = False
            if (x - x0) + (y - y0) < 15 * SS:            # 左上斜口
                inside = False
            for hx0, hx1 in holes:                       # 三个触点孔
                if hx0 <= x <= hx1 and 22 * SS <= y <= 31 * SS:
                    inside = False
            if inside:
                px[x, y] = 255
    return img.resize((OUT_SIZE, OUT_SIZE), Image.LANCZOS)


def save(gray, name):
    white = Image.new("RGBA", gray.size, (255, 255, 255, 255))
    out = Image.new("RGBA", gray.size, (255, 255, 255, 0))
    out = Image.composite(white, out, gray)
    p = os.path.join(OUT, name)
    out.save(p)
    print(p)


for lv in (1, 2, 3):
    save(paint_wifi(lv), "wifi_l%d.png" % lv)
save(paint_sd(), "sd.png")
