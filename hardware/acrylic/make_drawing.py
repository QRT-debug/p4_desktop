# -*- coding: utf-8 -*-
"""生成亚克力底板加工图 (PNG)。尺寸 mm，比例 6 px/mm，DXF 原点在左下角。"""
import math
from PIL import Image, ImageDraw, ImageFont

S = 6.0                        # px / mm
W, H = 175.0, 110.0            # 外形 mm
OX, OY = 140, 140              # 板左上角在画布上的像素位置
CW, CH = 1450, 990

BG, INK, DIM, GREY, FILL = (255,255,255), (24,24,28), (52,96,190), (150,150,158), (238,242,248)

def f(size, bold=False):
    try:
        return ImageFont.truetype("C:/Windows/Fonts/msyhbd.ttc" if bold else "C:/Windows/Fonts/msyh.ttc", size)
    except Exception:
        return ImageFont.load_default()

img = Image.new("RGB", (CW, CH), BG)
d = ImageDraw.Draw(img)

def mx(xmm): return OX + xmm * S
def my(ymm): return OY + (H - ymm) * S

def dash(p, q, n=8, color=GREY, w=1):
    L = math.hypot(q[0]-p[0], q[1]-p[1])
    if L == 0: return
    ux, uy = (q[0]-p[0])/L, (q[1]-p[1])/L
    t = 0.0
    while t < L:
        t2 = min(t + n, L)
        d.line([p[0]+ux*t, p[1]+uy*t, p[0]+ux*t2, p[1]+uy*t2], fill=color, width=w)
        t = t2 + n

def arrow(p, q, color=DIM, w=2):
    d.line([p[0], p[1], q[0], q[1]], fill=color, width=w)
    ang = math.atan2(q[1]-p[1], q[0]-p[0])
    a = 10
    for tip, base in ((q, ang), (p, ang + math.pi)):
        d.polygon([(tip[0], tip[1]),
                   (tip[0]-a*math.cos(base-0.28), tip[1]-a*math.sin(base-0.28)),
                   (tip[0]-a*math.cos(base+0.28), tip[1]-a*math.sin(base+0.28))], fill=color)

def text(xy, s, size=24, color=INK, anchor="la", bold=False):
    d.text(xy, s, font=f(size, bold), fill=color, anchor=anchor)

# ---- 板体 ----
d.rounded_rectangle([mx(0), my(H), mx(W), my(0)], radius=3*S, fill=FILL, outline=INK, width=3)

# ---- 四孔（真正位置：孔阵中心 = 外形中心） ----
DX, DY = 78.0, 44.5            # 半孔距 156/2, 89/2
DIA = 3.0
HX = [mx(87.5-DX), mx(87.5+DX)]        # 左、右孔列
HY = [my(55.0+DY), my(55.0-DY)]        # 上、下孔行
holes = [(hx, hy) for hx in HX for hy in HY]
for hx, hy in holes:
    r = DIA/2*S
    d.ellipse([hx-r, hy-r, hx+r, hy+r], fill=BG, outline=INK, width=2)
    d.line([hx-r-8, hy, hx+r+8, hy], fill=INK, width=1)
    d.line([hx, hy-r-8, hx, hy+r+8], fill=INK, width=1)

# ---- 孔阵中心线 ----
dash((HX[0], HY[0]), (HX[1], HY[0])); dash((HX[0], HY[1]), (HX[1], HY[1]))   # 水平
dash((HX[0], HY[0]), (HX[0], HY[1])); dash((HX[1], HY[0]), (HX[1], HY[1]))   # 垂直

# ---- 156.00：上孔行下方 ----
y156 = HY[0] + 48
arrow((HX[0], y156), (HX[1], y156))
for hx in HX:
    d.line([hx, HY[0]+10, hx, y156+9], fill=DIM, width=1)
text(((HX[0]+HX[1])/2, y156+16), "156.00  （孔距）", 25, DIM, "ma", True)

# ---- 89.00：左孔列右侧 ----
x89 = HX[0] + 48
arrow((x89, HY[0]), (x89, HY[1]))
for hy in HY:
    d.line([HX[0]+10, hy, x89+9, hy], fill=DIM, width=1)
text((x89+14, (HY[0]+HY[1])/2), "89.00", 25, DIM, "lm", True)

# ---- 总宽 175.00：板下 ----
yb = my(0) + 58
arrow((mx(0), yb), (mx(W), yb))
for x in (0.0, W):
    d.line([mx(x), my(0)+8, mx(x), yb+9], fill=DIM, width=1)
text((mx(W/2), yb+14), "175.00", 27, DIM, "ma", True)

# ---- 总高 110.00：板右 ----
xr = mx(W) + 62
arrow((xr, my(H)), (xr, my(0)))
for y in (0.0, H):
    d.line([mx(W)+8, my(y), xr+9, my(y)], fill=DIM, width=1)
text((xr+13, my(H/2)), "110.00", 27, DIM, "lm", True)

# ---- 文字标注 ----
text((OX, 30), "亚克力底板  ESP32-P4-WIFI6-Touch-LCD-7B", 33, INK, "la", True)
text((OX, 78), "黑色 5 mm 亚克力 · 激光切割 · 单位 mm · 孔位公差 ±0.2 · 四角 R3", 20, GREY)

text((mx(W)-14, my(H)+22), "四角 R3", 19, GREY, "ra")
text((mx(96), my(38)), "φ3.0 通孔 ×4（不攻丝）", 21, INK, "la")
text((mx(96), my(31)), "M2.5×20 双头螺柱穿过", 19, GREY, "la")

text((OX, yb+56), "孔中心（以左下角为原点）：X = 9.50 / 165.50    Y = 10.50 / 99.50", 21, INK)
text((OX, yb+84), "孔距 156.00 × 89.00 mm ｜ 四孔关于外形中心对称 ｜ 外形 175.00 × 110.00", 19, GREY)

import os
img.save(os.path.join(os.path.dirname(os.path.abspath(__file__)), "acrylic_base_175x110.png"))
print("PNG saved", img.size)
