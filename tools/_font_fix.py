# -*- coding: utf-8 -*-
"""临时脚本：把"字库银行"换成**显式字符集**，并删掉那两个隐形标签。

为什么换：`textOpa=0` 的文字**不会被导出器收进字库**（实测 96px 字体 list_length 只有 5，
就是 "09:41" 那 5 个字形）⇒ 运行时时钟写 23:25 时，只有 9 有字形，其余回落成小字。
改成 prepare_font_assets 直接给字符集，就不依赖画布上有没有这段文字。
"""
import sys
import time

sys.path.insert(0, "tools")
from aidogui import Bridge, WS  # noqa: E402

SCREEN = "Screen1"
SRC_TIME = "b5f79121cc40c6a7c3b0af4e"   # ai_font_3e8abe...ttf（64/96px 时钟）
SRC_DATE = "23f0637c66199c51f75ba0df"   # ai_font_1df61d...otf（16/24px 正文/日期）
b = Bridge()


def write(tool, args, tag):
    d = b.call("get_editor_state", {})["json"]["data"]
    a = dict(args)
    a.update({"aiWorkspacePath": WS, "expectedRevision": d["revision"],
              "idempotencyKey": "%s-%d" % (tag, int(time.time() * 1000))})
    if d.get("transaction"):
        a["expectedTransactionId"] = d["transaction"]["id"]
    if tool != "prepare_font_assets":
        a["screenId"] = SCREEN
    out = b.call(tool, a)
    j = out.get("json") or {}
    print(tag, "ok=", j.get("ok"), (j.get("error") or {}).get("message", ""))
    if j.get("data") and "missingGlyphs" in (j.get("data") or {}):
        print("   missing:", j["data"]["missingGlyphs"])


write("prepare_font_assets", {"sourceId": SRC_TIME, "sizes": [96],
                              "characters": "0123456789:"}, "font96")
write("prepare_font_assets", {"sourceId": SRC_DATE, "sizes": [24],
                              "characters": "0123456789月日星期一二三四五六日"}, "font24")
write("delete_component", {"componentId": "Screen1_glyphBank96"}, "del bank96")
write("delete_component", {"componentId": "Screen1_glyphBank24"}, "del bank24")
