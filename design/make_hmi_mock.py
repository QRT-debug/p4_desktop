# -*- coding: utf-8 -*-
"""首页稿 v3：照 dsh-design-studio 的 embedded.md 规范做「量产硬件屏」。

遵守的硬规则（原文摘要）：
  · 层次靠三档纯色（底/表面/抬起，差 4-8% 亮度）+ 1px 描边，**不用阴影**
  · 圆角 0-4（工控）/ 12-20（家居）；同一屏只用一到两档
  · 字号最多 4 档；最重要的读数全屏最大；单位小一档、次要色
  · 读数等宽（tabular-nums），右对齐
  · 图标**裸放**，不套浅染圆角底（我在 v2 里套了，属于被点名的 AI 味）
  · 折线 2px、无面积渐变（要填充只用同色 20% 纯色）；网格 1px 暗色
  · 状态用 8px 实心圆点 + 文字，不只靠颜色
  · 版式骨架取 ③ 监护仪：顶部信息条 40 + 左 2/3 主数据 + 右 1/3 参数块 + 底部软键栏 60

★ 屏上中文只有 18px → 中文一律 18，档位靠数字（64 / 28 / 18）拉开。
"""
from PIL import Image, ImageDraw, ImageFont
import os

W, H = 1024, 600
OUT = os.path.dirname(os.path.abspath(__file__))
F_CN   = "C:/Windows/Fonts/simhei.ttf"
F_NUM  = "C:/Windows/Fonts/consolab.ttf"
F_ICON = "C:/Windows/Fonts/segmdl2.ttf"

I_HOME, I_MEDIA, I_CLOCK, I_SET = 0xE80F, 0xE768, 0xE81C, 0xE713
I_WIFI, I_NET, I_MEM, I_SD = 0xE701, 0xE774, 0xE950, 0xE7B8


def fcn(sz=18): return ImageFont.truetype(F_CN, sz)
def fnum(sz):   return ImageFont.truetype(F_NUM, sz)
def fico(sz):   return ImageFont.truetype(F_ICON, sz)


def build(name, c):
    img = Image.new("RGB", (W, H), c["base"])
    d = ImageDraw.Draw(img)

    # ================= 顶部信息条 40 =================
    d.rectangle([0, 0, W, 40], fill=c["surface"])
    d.line([0, 39, W, 39], fill=c["line"])
    d.text((16, 10), "桌面屏", font=fcn(), fill=c["text"])
    # 运行模式：反色块（工控惯例）
    d.rectangle([84, 8, 176, 32], fill=c["primary"])
    d.text((130, 10), "时钟模式", font=fcn(), fill=c["on_primary"], anchor="ma")
    d.text((190, 10), "周三 12-06", font=fcn(), fill=c["muted"])
    # 右侧状态灯 + 时间
    d.text((W - 16, 10), "22:53", font=fnum(18), fill=c["text"], anchor="ra")
    for i, (col, txt) in enumerate([(c["ok"], "网络正常"), (c["warn"], "")]):
        pass
    d.ellipse([W - 170, 15, W - 162, 23], fill=c["ok"])
    d.text((W - 118, 10), "正常", font=fcn(), fill=c["ok"], anchor="ra")

    # ================= 主体：左 2/3 =================
    lw = 660
    d.rectangle([0, 40, lw, H - 60], fill=c["base"])

    # 主读数（全屏最大的字）
    d.text((28, 66), "22:53", font=fnum(64), fill=c["text"])
    d.text((30, 152), "周三 12月6日", font=fcn(), fill=c["muted"])
    d.text((176, 152), "北京", font=fcn(), fill=c["muted"])
    # 右：天气
    d.text((lw - 44, 66), "26", font=fnum(40), fill=c["text"], anchor="ra")
    d.text((lw - 40, 92), "℃", font=fcn(), fill=c["muted"])
    d.text((lw - 44, 118), "晴", font=fcn(), fill=c["muted"], anchor="ra")

    # 温度趋势面板（1px 描边分区，不用阴影）
    py0, py1 = 200, H - 60 - 16
    d.rectangle([16, py0, lw - 16, py1], fill=c["surface"], outline=c["line"])
    d.text((32, py0 + 10), "温度趋势", font=fcn(), fill=c["muted"])
    d.text((136, py0 + 10), "近 12 小时", font=fcn(), fill=c["dim"])

    gx0, gx1 = 32, lw - 32
    gy0, gy1 = py0 + 48, py1 - 8
    for i in range(1, 4):
        gy = gy0 + (gy1 - gy0) * i / 4
        d.line([gx0, gy, gx1, gy], fill=c["line"])
    data = [18, 19, 22, 25, 26, 25, 23, 21, 20, 19, 18, 18]
    lo, hi = 14, 30
    pts = [(gx0 + i * (gx1 - gx0) / (len(data) - 1),
            gy1 - (v - lo) / (hi - lo) * (gy1 - gy0)) for i, v in enumerate(data)]
    d.polygon(pts + [(gx1, gy1), (gx0, gy1)], fill=c["fill20"])
    d.line(pts, fill=c["primary"], width=2, joint="curve")
    d.ellipse([pts[-1][0] - 3, pts[-1][1] - 3, pts[-1][0] + 3, pts[-1][1] + 3], fill=c["primary"])

    # ================= 主体：右 1/3 参数块 =================
    rx0, rx1 = lw, W
    d.rectangle([rx0, 40, rx1 - 1, H - 60], fill=c["base"])
    d.line([rx0, 40, rx0, H - 60], fill=c["line"])

    blocks = [
        (I_NET, "网络", "12.3", "MB/s", c["ok"], "已连接  -39 dBm"),
        (I_MEM, "内存", "3.2", "GB", None, "共 32 GB  ·  10%"),
        (I_SD,  "存储", "6", "首", None, "TF 卡  ·  未播放"),
        (I_CLOCK, "同步", "10.8", "秒", None, "NTP 网络校时"),
    ]
    bh = (H - 60 - 40) // 4
    for i, (cp, t, v, u, dot, sub) in enumerate(blocks):
        y0 = 40 + i * bh
        d.line([rx0, y0, rx1, y0], fill=c["line"])
        d.text((rx0 + 16, y0 + 12), chr(cp), font=fico(16), fill=c["muted"])
        d.text((rx0 + 40, y0 + 12), t, font=fcn(), fill=c["muted"])
        if dot:
            d.ellipse([rx1 - 34, y0 + 18, rx1 - 26, y0 + 26], fill=dot)
        # 数值 + 单位（单位小一档）
        vw = d.textlength(v, font=fnum(28))
        d.text((rx0 + 16, y0 + 40), v, font=fnum(28), fill=c["text"])
        d.text((rx0 + 16 + vw + 6, y0 + 52), u, font=fcn(), fill=c["muted"])
        d.text((rx0 + 16, y0 + 80), sub, font=fcn(), fill=c["dim"])

    # ================= 底部软键栏 60 =================
    ny = H - 60
    d.rectangle([0, ny, W, H], fill=c["surface"])
    d.line([0, ny, W, ny], fill=c["line"])
    nav = [(I_HOME, "首页"), (I_MEDIA, "媒体"), (I_CLOCK, "时钟"), (I_SET, "设置")]
    iw = W // 4
    for i, (cp, nm) in enumerate(nav):
        cx = i * iw
        on = (i == 0)
        if on:
            d.rectangle([cx, ny, cx + iw, ny + 3], fill=c["primary"])   # 当前页顶部 3px 主色条
        col = c["text"] if on else c["dim"]
        d.text((cx + iw // 2 - 26, ny + 18), chr(cp), font=fico(20), fill=col, anchor="ma")
        d.text((cx + iw // 2 + 4, ny + 20), nm, font=fcn(), fill=col, anchor="ma")
        if i < 3:
            d.line([cx + iw, ny + 12, cx + iw, H - 12], fill=c["line"])

    p = os.path.join(OUT, name)
    img.save(p)
    print("saved", p)


NIGHT = dict(base="#14161A", surface="#1C1F24", line="#2C3138",
             text="#E8EAED", muted="#9BA1A8", dim="#6B7178",
             primary="#4A9EFF", on_primary="#0B1016", fill20="#1B2C42",
             ok="#3FBF6F", warn="#E8A33D", bad="#E5484D")

DAY = dict(base="#F4F5F7", surface="#FFFFFF", line="#D8DCE2",
           text="#1A1D21", muted="#5F6670", dim="#9AA1AA",
           primary="#1B6FD6", on_primary="#FFFFFF", fill20="#DCE9F9",
           ok="#1B8A4B", warn="#B8791A", bad="#C22B2E")

build("hmi_night.png", NIGHT)
build("hmi_day.png", DAY)
