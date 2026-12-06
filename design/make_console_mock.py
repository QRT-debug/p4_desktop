# -*- coding: utf-8 -*-
"""首页「控制台风」稿：Grafana / Linear / Vercel 那一套视觉语言，1024x600。

参数取自 2026 年主流后台设计规范（搜索结果原话）：
  · 卡片圆角 8-12px（不是 18px），按钮/pill 6-8px
  · 层次用 1px hairline 边框（深色 = 7~8% 白），**不用投影**
  · 密度优先：padding 16-20，行高紧凑
  · 数字用等宽（tabular），字号 28-32
  · 品牌色 < 5% 像素，只标交互与状态
  · 明确不用渐变 / 模糊 / 玻璃拟态

★ 落地约束：屏上中文只有 18px，所以中文一律 18px；
   数字可以更小（ASCII）——密度靠间距与分割线，不靠缩小文字。
"""
from PIL import Image, ImageDraw, ImageFont
import os

W, H = 1024, 600
OUT = os.path.dirname(os.path.abspath(__file__))
F_CN   = "C:/Windows/Fonts/simhei.ttf"
F_NUM  = "C:/Windows/Fonts/consolab.ttf"
F_ICON = "C:/Windows/Fonts/segmdl2.ttf"

I_HOME, I_MEDIA, I_CLOCK, I_SET = 0xE80F, 0xE768, 0xE81C, 0xE713
I_WIFI, I_SUN, I_CPU, I_TEMP, I_NET, I_MOON = 0xE701, 0xE706, 0xE950, 0xE9CA, 0xE774, 0xE708


def fcn(sz=18):  return ImageFont.truetype(F_CN, sz)
def fnum(sz):    return ImageFont.truetype(F_NUM, sz)
def fico(sz):    return ImageFont.truetype(F_ICON, sz)


def px(c, x):
    return c[x]


def panel(d, c, box, r=10, fill_key="panel"):
    d.rounded_rectangle(box, radius=r, fill=c[fill_key], outline=c["border"], width=1)


def spark(d, c, x, y, w, h, data, color):
    lo, hi = min(data), max(data)
    rng = (hi - lo) or 1
    pts = []
    for i, v in enumerate(data):
        px_ = x + i * w / (len(data) - 1)
        py_ = y + h - (v - lo) / rng * h
        pts.append((px_, py_))
    d.line(pts, fill=color, width=2, joint="curve")


def bigchart(d, c, box, data):
    x0, y0, x1, y1 = box
    for i in range(1, 4):
        gy = y0 + (y1 - y0) * i / 4
        d.line([x0, gy, x1, gy], fill=c["grid"], width=1)
    hi = max(data) * 1.15
    pts = [(x0 + i * (x1 - x0) / (len(data) - 1),
            y1 - (v / hi) * (y1 - y0)) for i, v in enumerate(data)]
    d.polygon(pts + [(x1, y1), (x0, y1)], fill=c["accent_fill"])
    d.line(pts, fill=c["accent"], width=2, joint="curve")
    d.ellipse([pts[-1][0] - 3, pts[-1][1] - 3, pts[-1][0] + 3, pts[-1][1] + 3], fill=c["accent"])


def build(name, c):
    img = Image.new("RGB", (W, H), c["bg"])
    d = ImageDraw.Draw(img)

    # ---------- 顶栏 40 ----------
    d.text((20, 11), "P4 桌面屏", font=fcn(), fill=c["muted"])
    d.text((116, 11), "控制台", font=fcn(), fill=c["dim"])
    # 右侧：主题 + 状态 + 日期
    d.text((W - 20, 13), "12-06 周三", font=fcn(), fill=c["muted"], anchor="ra")
    d.text((W - 150, 9), chr(I_WIFI), font=fico(20), fill=c["good"], anchor="ra")
    d.text((W - 170, 13), "已连接", font=fcn(), fill=c["good"], anchor="ra")
    d.text((W - 268, 9), chr(I_MOON), font=fico(20), fill=c["muted"], anchor="ra")
    d.line([0, 39, W, 39], fill=c["border"])

    # ---------- 时间条 ----------
    d.text((20, 50), "22:53", font=fnum(52), fill=c["text"])
    d.text((204, 78), "周三 12月6日", font=fcn(), fill=c["muted"])
    d.text((346, 78), "北京", font=fcn(), fill=c["muted"])
    # 右侧天气
    d.text((W - 20, 52), "26°", font=fnum(32), fill=c["text"], anchor="ra")
    d.text((W - 20, 96), "晴  ·  空气 良", font=fcn(), fill=c["muted"], anchor="ra")

    # ---------- KPI 四卡 ----------
    ky, kh, gap, m = 132, 116, 12, 20
    kw = (W - m * 2 - gap * 3) // 4
    kpis = [
        ("网络吞吐", "12.3", "MB/s", [3, 5, 4, 7, 6, 9, 8, 11, 9, 12], c["good"]),
        ("芯片温度", "42", "℃", [38, 40, 41, 43, 41, 44, 42, 45, 43, 42], c["warn"]),
        ("内存占用", "3.2", "GB", [2.8, 3.0, 2.9, 3.1, 3.2, 3.0, 3.3, 3.2, 3.1, 3.2], c["accent"]),
        ("WiFi 信号", "-39", "dBm", [48, 44, 46, 40, 42, 38, 41, 39, 40, 39], c["accent"]),
    ]
    for i, (t, v, u, data, col) in enumerate(kpis):
        x = m + i * (kw + gap)
        panel(d, c, [x, ky, x + kw, ky + kh], r=10)
        d.text((x + 16, ky + 14), t, font=fcn(), fill=c["muted"])
        d.text((x + 16, ky + 42), v, font=fnum(30), fill=c["text"])
        d.text((x + 16 + d.textlength(v, font=fnum(30)) + 4, ky + 56), u, font=fcn(), fill=c["dim"])
        spark(d, c, x + 16, ky + 80, kw - 32, 22, data, col)

    # ---------- 主图 + 状态列表 ----------
    gy = ky + kh + 16
    gh = H - 64 - 12 - gy
    lw = int((W - m * 2 - gap) * 0.63)
    panel(d, c, [m, gy, m + lw, gy + gh], r=10)
    d.text((m + 16, gy + 14), "近 12 小时网络吞吐", font=fcn(), fill=c["muted"])
    d.text((m + 16 + d.textlength("近 12 小时网络吞吐", font=fcn()) + 10, gy + 14),
           "MB/s", font=fcn(), fill=c["dim"])
    bigchart(d, c, (m + 16, gy + 48, m + lw - 16, gy + gh - 16),
             [2, 4, 3, 6, 5, 9, 7, 12, 10, 8, 11, 12])

    rx = m + lw + gap
    rw = W - m - rx
    panel(d, c, [rx, gy, rx + rw, gy + gh], r=10)
    d.text((rx + 16, gy + 14), "系统状态", font=fcn(), fill=c["muted"])
    rows = [("音频", "未接入", c["dim"]), ("存储", "SD 6 首", c["text"]),
            ("网络", "已连接", c["good"]), ("时钟", "已同步", c["good"]),
            ("背光", "80%", c["text"])]
    for j, (k, v, col) in enumerate(rows):
        yy = gy + 50 + j * 34
        d.text((rx + 16, yy), k, font=fcn(), fill=c["muted"])
        d.text((rx + rw - 16, yy), v, font=fcn(), fill=col, anchor="ra")
        if j < len(rows) - 1:
            d.line([rx + 16, yy + 26, rx + rw - 16, yy + 26], fill=c["grid"])

    # ---------- 导航 64 ----------
    ny = H - 64
    d.rectangle([0, ny, W, H], fill=c["nav"])
    d.line([0, ny, W, ny], fill=c["border"])
    nav = [(I_HOME, "首页"), (I_MEDIA, "媒体"), (I_CLOCK, "时钟"), (I_SET, "设置")]
    iw = W // 4
    for i, (cp, nm) in enumerate(nav):
        cx = i * iw + iw // 2
        on = (i == 0)
        col = c["accent"] if on else c["dim"]
        if on:
            d.rounded_rectangle([cx - 46, ny + 10, cx + 46, ny + 54], radius=8, fill=c["accent_bg"])
        d.text((cx - 10, ny + 18), chr(cp), font=fico(20), fill=col, anchor="ra")
        d.text((cx - 2, ny + 20), nm, font=fcn(), fill=col, anchor="la")

    p = os.path.join(OUT, name)
    img.save(p)
    print("saved", p)


NIGHT = dict(bg="#0A0C10", nav="#0E1116", panel="#14171C", border="#262C36",
             grid="#1C222B", text="#E7EAF0", muted="#98A2B3", dim="#6B7484",
             accent="#5E6AD2", accent_bg="#242A45", accent_fill="#1A2036",
             good="#57C785", warn="#F2B84B", bad="#F26D6D")

DAY = dict(bg="#F8FAFC", nav="#FFFFFF", panel="#FFFFFF", border="#E2E8F0",
           grid="#EEF2F7", text="#0F172A", muted="#64748B", dim="#94A3B8",
           accent="#4F46E5", accent_bg="#E8E9FE", accent_fill="#EEF0FE",
           good="#15803D", warn="#B45309", bad="#B91C1C")

build("console_night.png", NIGHT)
build("console_day.png", DAY)
