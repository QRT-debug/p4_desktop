# -*- coding: utf-8 -*-
"""首页高保真稿 v2：日间 / 夜间双主题，1024x600。

相比 v1 升级（对应"太简陋"的批评）：
  - 背景改为垂直微渐变（不是一块死色）
  - 卡片有投影（日间）/ 顶部高光 + 边框（夜间），不再是平贴的白块
  - 每张卡有图标徽章（Segoe MDL2），信息分组更清楚
  - 字号分层：116 / 56 / 18 / 18（原本只有 18 和 96）
  - 底部导航改成图标 + 文字，选中项带指示条
"""
from PIL import Image, ImageDraw, ImageFont, ImageFilter
import os

W, H = 1024, 600
OUT = os.path.dirname(os.path.abspath(__file__))
F_CN   = "C:/Windows/Fonts/simhei.ttf"
F_NUM  = "C:/Windows/Fonts/consolab.ttf"
F_ICON = "C:/Windows/Fonts/segmdl2.ttf"

I_HOME, I_MEDIA, I_CLOCK, I_SET = 0xE80F, 0xE768, 0xE81C, 0xE713
I_WIFI, I_SUN, I_CAL, I_TEMP, I_DEV, I_CHECK = 0xE701, 0xE706, 0xE787, 0xE9CA, 0xE7C4, 0xE930


def f_cn(sz=18):
    return ImageFont.truetype(F_CN, sz)


def f_num(sz):
    return ImageFont.truetype(F_NUM, sz)


def f_icon(sz):
    return ImageFont.truetype(F_ICON, sz)


def hex2rgb(h):
    h = h.lstrip("#")
    return tuple(int(h[i:i + 2], 16) for i in (0, 2, 4))


def vgrad(img, top, bot):
    t, b = hex2rgb(top), hex2rgb(bot)
    d = ImageDraw.Draw(img)
    for y in range(H):
        k = y / (H - 1)
        d.line([0, y, W, y], fill=tuple(int(t[i] + (b[i] - t[i]) * k) for i in range(3)))


def shadow(img, box, r, blur=14, dy=5, alpha=46):
    lay = Image.new("RGBA", img.size, (0, 0, 0, 0))
    ImageDraw.Draw(lay).rounded_rectangle(
        [box[0], box[1] + dy, box[2], box[3] + dy], radius=r, fill=(15, 23, 42, alpha))
    lay = lay.filter(ImageFilter.GaussianBlur(blur))
    img.paste(lay, (0, 0), lay)


def card(img, d, c, box, r=18):
    if c["shadow"]:
        shadow(img, box, r)
    d.rounded_rectangle(box, radius=r, fill=c["card"], outline=c["card_border"], width=1)
    if c["top_hi"]:
        d.line([box[0] + r, box[1] + 1, box[2] - r, box[1] + 1], fill=c["top_hi"])


def badge(d, c, x, y, cp, size=44, icon_sz=22):
    d.rounded_rectangle([x, y, x + size, y + size], radius=12, fill=c["badge_bg"])
    d.text((x + size / 2, y + size / 2), chr(cp), font=f_icon(icon_sz),
           fill=c["accent"], anchor="mm")


def build(name, c):
    img = Image.new("RGB", (W, H), c["bg_top"])
    vgrad(img, c["bg_top"], c["bg_bot"])
    d = ImageDraw.Draw(img)

    # ---------- 顶栏 48 ----------
    d.text((28, 15), "P4 桌面屏", font=f_cn(), fill=c["muted"])
    d.text((44 - 12 + 12, 15), "", font=f_cn(), fill=c["muted"])
    rx = W - 28
    d.text((rx, 13), "周三 12月6日", font=f_cn(), fill=c["muted"], anchor="ra")
    d.text((rx - 128, 9), chr(I_CAL), font=f_icon(20), fill=c["muted"], anchor="ra")
    d.text((rx - 268, 13), "已连接", font=f_cn(), fill=c["green"], anchor="ra")
    d.text((rx - 338, 8), chr(I_WIFI), font=f_icon(22), fill=c["green"], anchor="ra")
    d.line([0, 47, W, 47], fill=c["line"])

    # ---------- 时间 + 天气 ----------
    d.text((30, 66), "22:53", font=f_num(116), fill=c["text"])
    d.text((32, 208), "北京", font=f_cn(), fill=c["body"])
    d.text((90, 208), "·", font=f_cn(), fill=c["dim"])
    d.text((112, 208), "体感 24°", font=f_cn(), fill=c["muted"])
    d.text((154, 208), "·", font=f_cn(), fill=c["dim"])
    d.text((212, 208), "湿度 45%", font=f_cn(), fill=c["muted"])

    d.text((W - 34, 70), chr(I_SUN), font=f_icon(52), fill=c["amber"], anchor="ra")
    d.text((W - 34, 128), "26°", font=f_num(56), fill=c["text"], anchor="ra")
    d.text((W - 34, 200), "晴  ·  空气 良", font=f_cn(), fill=c["muted"], anchor="ra")

    # ---------- 三张卡 ----------
    cy, ch, gap, m = 244, 256, 16, 30
    cw = (W - m * 2 - gap * 2) // 3
    cards = [
        (I_WIFI, "网络", "已连接", ["IP  192.168.1.12", "信号  -39 dBm", "速率  5.2 MB/s"]),
        (I_MEDIA, "媒体", "未播放", ["TF 卡  6 首", "总时长  32 分钟", "来源  本地"]),
        (I_DEV, "设备", "运行 2 天", ["内存  3.2 / 32 MB", "背光  80%", "帧率  60 fps"]),
    ]
    for i, (cp, t, v, rows) in enumerate(cards):
        x = m + i * (cw + gap)
        box = [x, cy, x + cw, cy + ch]
        card(img, d, c, box)
        badge(d, c, x + 20, cy + 20, cp)
        d.text((x + 78, cy + 30), t, font=f_cn(), fill=c["muted"])
        d.text((x + 20, cy + 86), v, font=f_cn(), fill=c["text"])
        d.line([x + 20, cy + 128, x + cw - 20, cy + 128], fill=c["line"])
        for j, row in enumerate(rows):
            d.text((x + 20, cy + 146 + j * 34), row, font=f_cn(), fill=c["muted"])

    # ---------- 底部导航 84 ----------
    ny = H - 84
    d.rectangle([0, ny, W, H], fill=c["nav"])
    d.line([0, ny, W, ny], fill=c["line"])
    nav = [(I_HOME, "首页"), (I_MEDIA, "媒体"), (I_CLOCK, "时钟"), (I_SET, "设置")]
    iw = W // 4
    for i, (cp, nm) in enumerate(nav):
        cx = i * iw + iw // 2
        on = (i == 0)
        col = c["accent"] if on else c["dim"]
        if on:
            d.rounded_rectangle([cx - 34, ny + 6, cx + 34, ny + 58], radius=14, fill=c["accent_bg"])
            d.rounded_rectangle([cx - 16, ny + 2, cx + 16, ny + 5], radius=2, fill=c["accent"])
        d.text((cx, ny + 14), chr(cp), font=f_icon(28), fill=col, anchor="ma")
        d.text((cx, ny + 50), nm, font=f_cn(), fill=col, anchor="ma")

    p = os.path.join(OUT, name)
    img.save(p)
    print("saved", p)


NIGHT = dict(bg_top="#111827", bg_bot="#0A0E14", card="#161E2A", card_border="#2A3545",
             top_hi=None, line="#20293A", nav="#121A26",
             text="#F1F5FB", body="#CBD5E1", muted="#8B9AAD", dim="#5B6A7D",
             accent="#5AA2FF", accent_bg="#1C3050", badge_bg="#1E2A3A",
             green="#34D399", amber="#F6A623", shadow=False)

DAY = dict(bg_top="#FCFDFE", bg_bot="#EDF1F6", card="#FFFFFF", card_border="#E6EBF2",
           top_hi="#FFFFFF", line="#EBEFF5", nav="#FFFFFF",
           text="#0F172A", body="#334155", muted="#64748B", dim="#9BA8B8",
           accent="#2563EB", accent_bg="#E3EDFF", badge_bg="#EFF4FB",
           green="#0E9F6E", amber="#E08A00", shadow=True)

build("home_night.png", NIGHT)
build("home_day.png", DAY)
