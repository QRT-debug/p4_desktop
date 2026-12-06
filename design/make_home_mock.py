# -*- coding: utf-8 -*-
"""首页高保真稿（深色 / 浅色），1024x600 与屏幕同尺寸。

★ 落地约束（画稿严格体现）：
  - 中文字库只有 18px（simhei GB2312）⇒ 中文一律 18px，层级靠颜色与位置
  - 数字可用大字：时间 96px、气温 44px
  - 符号只用字库里确定有的：- / · / ℃ / %；★ 不要用 −(U+2212)、× 、→
  - 无图标字库 ⇒ 导航只用文字
"""
from PIL import Image, ImageDraw, ImageFont
import os

W, H = 1024, 600
OUT = os.path.dirname(os.path.abspath(__file__))
FONT_CN    = "C:/Windows/Fonts/simhei.ttf"
FONT_NUM_B = "C:/Windows/Fonts/consolab.ttf"
FONT_NUM_R = "C:/Windows/Fonts/consola.ttf"

def f_cn(sz=18):
    return ImageFont.truetype(FONT_CN, sz)

def f_num(sz):
    for p in (FONT_NUM_B, FONT_NUM_R, "C:/Windows/Fonts/msyhbd.ttc"):
        if os.path.exists(p):
            try:
                return ImageFont.truetype(p, sz)
            except Exception:
                continue
    return ImageFont.load_default()

def rr(d, box, r, fill=None, outline=None):
    d.rounded_rectangle(box, radius=r, fill=fill, outline=outline, width=1)

def build(name, c):
    img = Image.new("RGB", (W, H), c["bg"])
    d = ImageDraw.Draw(img)

    # ---- 顶栏 48 ----
    d.rectangle([0, 0, W, 47], fill=c["top"])
    d.line([0, 47, W, 47], fill=c["line"])
    d.text((26, 14), "P4 桌面屏", font=f_cn(), fill=c["muted"])
    d.text((W - 26, 14), "周三 12月6日", font=f_cn(), fill=c["muted"], anchor="ra")
    d.ellipse([W - 218, 21, W - 210, 29], fill=c["ok"])
    d.text((W - 200, 14), "已连接", font=f_cn(), fill=c["ok"])

    # ---- 时间块 ----
    d.text((28, 64), "22:53", font=f_num(96), fill=c["text"])
    d.text((30, 202), "晴", font=f_cn(), fill=c["body"])
    d.text((72, 202), "东南风 3 级  ·  湿度 45%", font=f_cn(), fill=c["muted"])

    # ---- 右上天气 ----
    rx = W - 30
    d.text((rx, 62), "26°", font=f_num(44), fill=c["text"], anchor="ra")
    d.text((rx, 128), "北京", font=f_cn(), fill=c["muted"], anchor="ra")
    d.text((rx, 164), "空气 良", font=f_cn(), fill=c["ok"], anchor="ra")

    # ---- 三张卡 ----
    cy, ch, gap = 260, 250, 16
    cw = (W - 30 * 2 - gap * 2) // 3
    cards = [
        ("网络", "已连接", ["192.168.1.12", "-39 dBm", "5.2 MB/s"]),
        ("媒体", "未播放", ["TF 卡 6 首", "总时长 32 分钟", "来源 本地"]),
        ("设备", "运行 2 天", ["内存 3.2 / 32 MB", "芯片 42℃", "背光 80%"]),
    ]
    for i, (t, v, rows) in enumerate(cards):
        x = 30 + i * (cw + gap)
        rr(d, [x, cy, x + cw, cy + ch], 16, fill=c["card"], outline=c["line"])
        d.text((x + 20, cy + 20), t, font=f_cn(), fill=c["muted"])
        d.text((x + 20, cy + 56), v, font=f_cn(), fill=c["text"])
        d.line([x + 20, cy + 98, x + cw - 20, cy + 98], fill=c["line"])
        for j, row in enumerate(rows):
            col = c["muted"] if j == 0 else c["dim"]
            d.text((x + 20, cy + 116 + j * 36), row, font=f_cn(), fill=col)

    # ---- 底部导航 72 ----
    ny = H - 72
    d.rectangle([0, ny, W, H], fill=c["nav"])
    d.line([0, ny, W, ny], fill=c["line"])
    item_w = W // 4
    for i, n in enumerate(["首页", "媒体", "时钟", "设置"]):
        cx = i * item_w + item_w // 2
        if i == 0:
            rr(d, [cx - 42, ny + 17, cx + 42, ny + 55], 19, fill=c["pill"])
            d.text((cx, ny + 27), n, font=f_cn(), fill=c["accent"], anchor="ma")
        else:
            d.text((cx, ny + 27), n, font=f_cn(), fill=c["muted"], anchor="ma")

    p = os.path.join(OUT, name)
    img.save(p)
    print("saved", p, img.size)

DARK = dict(bg="#0E1218", top="#131A23", nav="#131A23", card="#161E29",
            line="#253143", text="#E9EEF6", body="#C3CDDB", muted="#8492A6",
            dim="#5E6B7C", accent="#4C9AFF", pill="#1C3657", ok="#34D399")

LIGHT = dict(bg="#F4F6F9", top="#FFFFFF", nav="#FFFFFF", card="#FFFFFF",
             line="#DCE3EC", text="#111827", body="#374151", muted="#6B7280",
             dim="#9AA3AF", accent="#2563EB", pill="#DBEAFE", ok="#10A97A")

build("home_dark.png", DARK)
build("home_light.png", LIGHT)
