# -*- coding: utf-8 -*-
"""把 3 张 WiFi 图标 PNG 转成 LVGL 资源 C 文件（components/ui_icons）。

为什么要自己转：AiDoGUI 导出只包含"画布上实际引用到"的图片资源，
另外两张（1 弧 / 2 弧）不会被导出，代码里就无法切 src。
自己生成 C 数组，三档都握在手里，运行时按 RSSI 直接 lv_image_set_src。

格式与 LVGL v9 / AiDoGUI 导出保持一致：LV_COLOR_FORMAT_ARGB8888，
每像素 4 字节，内存顺序 **B,G,R,A**（对应 lv_color32_t {blue,green,red,alpha}）。
"""
import os

from PIL import Image

SRC = r"D:\p4\ui\.ai-workspace\generated-assets"
DST = r"C:\Users\Admin\Desktop\p4_desktop\components\ui_icons"
NAMES = [(0, "wifi_l0"), (1, "wifi_l1"), (2, "wifi_l2"), (3, "wifi_l3")]
os.makedirs(DST, exist_ok=True)

header = []
body = []

header.append('#pragma once\n\n#include "lvgl.h"\n\n'
              '/* WiFi 三档图标（26×26，ARGB8888）。由 tools/make_wifi_icon.py + '
              'tools/png_to_lvgl.py 生成，别手改。 */\n')
for _, name in NAMES:
    header.append("extern const lv_image_dsc_t ui_icon_%s;\n" % name)

body.append('#include "lvgl.h"\n#include "ui_icons.h"\n\n')

for _, name in NAMES:
    img = Image.open(os.path.join(SRC, name + ".png")).convert("RGBA")
    w, h = img.size
    px = img.load()
    rows = []
    for y in range(h):
        row = []
        for x in range(w):
            r, g, b, a = px[x, y]
            row.append("0x%02x,0x%02x,0x%02x,0x%02x" % (b, g, r, a))
        rows.append(",".join(row))
    body.append("static const uint8_t %s_map[] = {\n    %s,\n};\n\n"
                % (name, ",\n    ".join(rows)))
    body.append(
        "const lv_image_dsc_t ui_icon_%s = {\n"
        "  .header = {\n"
        "    .magic = LV_IMAGE_HEADER_MAGIC,\n"
        "    .cf = LV_COLOR_FORMAT_ARGB8888,\n"
        "    .flags = 0,\n"
        "    .w = %d,\n"
        "    .h = %d,\n"
        "    .stride = %d,\n"
        "    .reserved_2 = 0,\n"
        "  },\n"
        "  .data_size = sizeof(%s_map),\n"
        "  .data = %s_map,\n"
        "  .reserved = NULL,\n"
        "};\n\n" % (name, w, h, w * 4, name, name))

with open(os.path.join(DST, "ui_icons.h"), "w", encoding="utf-8") as f:
    f.write("".join(header))
with open(os.path.join(DST, "ui_icons.c"), "w", encoding="utf-8") as f:
    f.write("".join(body))
with open(os.path.join(DST, "CMakeLists.txt"), "w", encoding="utf-8") as f:
    f.write("# WiFi 三档图标资源（自己转的，不依赖导出是否引用）\n"
            'idf_component_register(SRCS "ui_icons.c"\n'
            '                       INCLUDE_DIRS "."\n'
            '                       REQUIRES lvgl)\n')
print("generated", DST)
