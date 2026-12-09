#!/usr/bin/env python3
"""
mcp_aidogui.py — 直连 AiDoGUI 的 MCP（绕过 WorkBuddy 的 MCP 客户端）

为什么要这个脚本：
  WorkBuddy 的 sandbox 会把 HTTPS_PROXY 和 https_proxy 各注入一份，
  Node/Electron 启动 MCP 时因大小写重复键抛异常 ⇒ MCP 起不来。
  这里启动前把**小写副本删掉**，其余环境原样继承，MCP 就能正常拉起。

用法：
  python tools/mcp_aidogui.py <tool_name> [json_args]
  python tools/mcp_aidogui.py get_editor_state
  python tools/mcp_aidogui.py screenshot '{"screenId":"abc"}'
  python tools/mcp_aidogui.py --list            # 只列工具
"""
import json
import os
import queue
import subprocess
import sys
import threading
import time

EXE = r"D:\Tools\AiDoGUIDesigner\AiDoGUIDesigner.exe"
CJS = r"D:\Tools\AiDoGUIDesigner\resources\mcp\aidogui-designer-mcp.cjs"


def build_env():
    # ★ 关键：删掉小写的代理变量，只保留大写（否则 Electron 字典冲突）
    env = {k: v for k, v in os.environ.items()
           if k not in ("http_proxy", "https_proxy", "all_proxy")}
    env["ELECTRON_RUN_AS_NODE"] = "1"
    env["AIDOGUI_WORKSPACE"] = r"D:\p4\ui\.ai-workspace"
    env["AIDOGUI_DESIGNER_BRIDGE"] = "http://127.0.0.1:20001"
    env["AIDOGUI_DESIGNER_APP_VERSION"] = "2.1.3"
    return env


class Mcp:
    def __init__(self, timeout=30):
        self.timeout = timeout
        self.proc = subprocess.Popen(
            [EXE, CJS], env=build_env(),
            stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.PIPE, bufsize=0)
        self.q = queue.Queue()
        threading.Thread(target=self._reader, daemon=True).start()
        self._id = 0
        self._call("initialize", {
            "protocolVersion": "2024-11-05", "capabilities": {},
            "clientInfo": {"name": "aidogui-cli", "version": "0.1"}})
        self._send({"jsonrpc": "2.0", "method": "notifications/initialized", "params": {}})
        time.sleep(0.3)

    def _reader(self):
        for line in iter(self.proc.stdout.readline, b""):
            self.q.put(line)

    def _send(self, obj):
        self.proc.stdin.write((json.dumps(obj) + "\n").encode())
        self.proc.stdin.flush()

    def _recv(self, timeout=None):
        try:
            line = self.q.get(timeout=timeout or self.timeout)
            return json.loads(line.decode("utf-8", "replace"))
        except queue.Empty:
            return None
        except Exception as e:
            return {"_err": str(e)}

    def _call(self, method, params):
        self._id += 1
        self._send({"jsonrpc": "2.0", "id": self._id, "method": method, "params": params})
        while True:
            r = self._recv()
            if r is None:
                return None
            if r.get("id") == self._id:
                return r

    def list_tools(self):
        r = self._call("tools/list", {})
        return (r or {}).get("result", {}).get("tools", [])

    def call_tool(self, name, args=None):
        return self._call("tools/call", {"name": name, "arguments": args or {}})

    def close(self):
        try:
            self.proc.terminate()
        except Exception:
            pass


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 1
    if sys.argv[1] == "--list":
        m = Mcp()
        for t in m.list_tools():
            print(f"{t.get('name'):<32} {(t.get('description') or '')[:70]}")
        m.close()
        return 0

    name = sys.argv[1]
    args = json.loads(sys.argv[2]) if len(sys.argv) > 2 else {}
    m = Mcp()
    r = m.call_tool(name, args)
    m.close()
    if r is None:
        print("无响应（超时）")
        return 2
    if "error" in r:
        print("ERROR:", json.dumps(r["error"], ensure_ascii=False, indent=2))
        return 3
    print(json.dumps(r.get("result", r), ensure_ascii=False, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
