# -*- coding: utf-8 -*-
"""aidogui.py — 通过 AiDoGUI Designer 的 MCP 桥接操作 LVGL 画布

★ 直连 HTTP (port 20001) 会被拒（PROJECT_SESSION_MISMATCH），因为缺 MCP 初始化握手；
  必须走 resources/mcp/aidogui-designer-mcp.cjs 这个 stdio 桥。

用法：
  python tools/aidogui.py list                      # 列出工具名
  python tools/aidogui.py schema <tool>             # 打印某工具的 inputSchema
  python tools/aidogui.py call <tool> '<json>'      # 调一个工具
  python tools/aidogui.py batch <file.json>         # 按顺序调多个：[{"tool":..,"input":..}, ...]

每次调用都会起一个 bridge 进程（约 2 秒），batch 模式只起一次。
"""
import json
import os
import subprocess
import sys
import time

EXE = r"D:\Tools\AiDoGUIDesigner\AiDoGUIDesigner.exe"
CJS = r"D:\Tools\AiDoGUIDesigner\resources\mcp\aidogui-designer-mcp.cjs"


def _detect_ws():
    """★ 2026-12-09：旧工程 D:\\Tools\\...\\Projects\\p4 已被删（recent_projects 里 is_missing=1），
    画布现在在 D:\\p4\\ui。写死路径会一直 SESSION_UNAVAILABLE ⇒ 从设计器自己的
    recent_projects 里取**最近打开且没丢**的那个工程，用它旁边的 .ai-workspace。
    可用环境变量 AIDOGUI_WS 强制指定。"""
    forced = os.environ.get("AIDOGUI_WS")
    if forced and os.path.isdir(forced):
        return forced
    try:
        import sqlite3
        db = os.path.join(os.environ.get("APPDATA", ""), "AiDoGUIDesigner", "data", "aidogui-designer.db")
        if os.path.isfile(db):
            con = sqlite3.connect("file:%s?mode=ro" % db.replace("\\", "/"), uri=True)
            rows = con.execute(
                "select file_path from recent_projects where is_missing=0 "
                "order by last_opened_at desc").fetchall()
            con.close()
            for (p,) in rows:
                ws = os.path.join(os.path.dirname(p), ".ai-workspace")
                if os.path.isdir(ws):
                    return ws
    except Exception:
        pass
    return r"D:\p4\ui\.ai-workspace"


WS = _detect_ws()


def _env():
    e = dict(os.environ)
    e["ELECTRON_RUN_AS_NODE"] = "1"
    e["AIDOGUI_WORKSPACE"] = WS
    e["AIDOGUI_DESIGNER_BRIDGE"] = "http://127.0.0.1:20001"
    e["AIDOGUI_DESIGNER_APP_VERSION"] = "2.1.2"
    return e


class Bridge:
    def __init__(self):
        self.p = subprocess.Popen(
            [EXE, CJS], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.PIPE, env=_env(), text=True, bufsize=1)
        self._id = 0
        self._call("initialize", {
            "protocolVersion": "2025-03-26",
            "capabilities": {},
            "clientInfo": {"name": "workbuddy-p4", "version": "1.0"},
        }, timeout=15)

    def _next_id(self):
        self._id += 1
        return self._id

    def _read_until(self, want_id, timeout):
        deadline = time.time() + timeout
        while time.time() < deadline:
            line = self.p.stdout.readline()
            if not line:
                break
            try:
                msg = json.loads(line)
            except Exception:
                continue
            if msg.get("id") == want_id:
                return msg
        return None

    def _call(self, method, params, timeout=30):
        mid = self._next_id()
        self.p.stdin.write(json.dumps({"jsonrpc": "2.0", "id": mid,
                                       "method": method, "params": params}) + "\n")
        self.p.stdin.flush()
        return self._read_until(mid, timeout)

    def tools(self):
        r = self._call("tools/list", {})
        return (r or {}).get("result", {}).get("tools", [])

    def call(self, tool, args, timeout=120):
        r = self._call("tools/call", {"name": tool, "arguments": args or {}}, timeout=timeout)
        if r is None:
            return {"error": "NO_RESPONSE"}
        if "error" in r:
            return {"rpc_error": r["error"]}
        res = r.get("result") or {}
        out = {}
        texts = []
        for c in (res.get("content") or []):
            if c.get("type") == "text":
                texts.append(c.get("text", ""))
            elif c.get("type") == "image":
                # 把 MCP 图像存成本地 PNG，便于直接看
                import base64
                b64 = c.get("data") or ""
                ext = {"image/png": "png", "image/jpeg": "jpg"}.get(c.get("mimeType"), "png")
                fn = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                  "..", "design", f"aidogui_shot.{ext}")
                fn = os.path.abspath(fn)
                with open(fn, "wb") as f:
                    f.write(base64.b64decode(b64))
                out["image_saved"] = fn
                out["image_bytes"] = len(b64) * 3 // 4
        if texts:
            out["raw_texts"] = texts
        for t in texts:
            try:
                out["json"] = json.loads(t)
                break
            except Exception:
                continue
        if "json" not in out and texts:
            out["text"] = "\n".join(texts)
        return out

    def close(self):
        try:
            self.p.stdin.close()
        except Exception:
            pass
        self.p.kill()


def _print(obj):
    print(json.dumps(obj, ensure_ascii=False, indent=2))


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 1
    cmd = sys.argv[1]
    b = Bridge()
    try:
        if cmd == "list":
            ts = b.tools()
            print(f"{len(ts)} 个工具：")
            for t in ts:
                print(f"  {t['name']:<24} {(t.get('description') or '')[:70]}")
        elif cmd == "schema":
            ts = b.tools()
            name = sys.argv[2]
            for t in ts:
                if t["name"] == name:
                    _print(t.get("inputSchema"))
                    break
        elif cmd == "call":
            tool = sys.argv[2]
            args = json.loads(sys.argv[3]) if len(sys.argv) > 3 else {}
            _print(b.call(tool, args))
        elif cmd == "batch":
            steps = json.load(open(sys.argv[2], encoding="utf-8"))
            for i, s in enumerate(steps):
                print(f"\n--- [{i}] {s['tool']} ---")
                _print(b.call(s["tool"], s.get("input") or {}))
        else:
            print("未知命令")
            return 1
    finally:
        b.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
