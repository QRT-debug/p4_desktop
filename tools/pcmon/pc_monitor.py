#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""pc_monitor.py — PC 端遥测采集 + HTTP 服务（给 P4 桌面屏「PC VITALS」拉数据）

数据流：
  CPU 占用%   psutil.cpu_percent（整机平均，1s 窗口）
  CPU 温度    LibreHardwareMonitor（pythonnet 加载 lhm/LibreHardwareMonitorLib.dll）
              ※ Windows 没有免驱动的 CPU 温度接口；需管理员 + PawnIO 驱动，
                未就绪时返回 null（不拿 ACPI TZ00 的假读数冒充）
  GPU 占用%   NVML（nvml.dll）：nvmlDeviceGetUtilizationRates.gpu；退路 nvidia-smi
  GPU 显存    NVML nvmlDeviceGetMemoryInfo（used / total bytes）
  GPU 温度    NVML nvmlDeviceGetTemperature(GPU)；退路 nvidia-smi
  内存        psutil.virtual_memory：used = total - available（同任务管理器「使用中」）
  磁盘        所有 fixed 卷（psutil.disk_partitions(all=False) + fixed 过滤）：
              used / total / free（GiB）、percent、卷标（GetVolumeInformationW）
  host/os/uptime：socket.gethostname / winreg+platform / time - psutil.boot_time

输出（HTTP GET /metrics，每秒刷新一次）：JSON，字段见 build_snapshot()。

用法（建议管理员终端）：
  python pc_monitor.py                # 监听 0.0.0.0:8765，每 1s 刷新
  python pc_monitor.py --port 8765 --interval 1.0
  python pc_monitor.py --once         # 打印一次 JSON 后退出（自检用）
  python pc_monitor.py --no-http      # 只采集打印，不开 HTTP
"""
from __future__ import annotations

import argparse
import ctypes
import json
import math
import os
import platform
import re
import socket
import subprocess
import sys
import threading
import time
import traceback
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import psutil

HERE = os.path.dirname(os.path.abspath(__file__))
LHM_DLL = os.path.join(HERE, "lhm", "LibreHardwareMonitorLib.dll")
GIB = float(1 << 30)

# ------------------------------------------------------------------ helpers


def _short_cpu(name: str) -> str:
    s = name or ""
    s = re.sub(r"\((R|TM|C)\)", "", s, flags=re.I)
    s = re.sub(r"\s+", " ", s).strip()
    for pre in ("Intel Core ", "Intel ", "AMD ", "Processor "):
        if s.startswith(pre):
            s = s[len(pre):]
    return s.strip()


def _short_gpu(name: str) -> str:
    s = (name or "").strip()
    for pre in ("NVIDIA GeForce ", "NVIDIA ", "AMD Radeon ", "AMD ", "Intel(R) ", "Intel "):
        if s.startswith(pre):
            s = s[len(pre):]
    return s.strip()


def _win_os_name() -> str:
    try:
        import winreg
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE,
                            r"SOFTWARE\Microsoft\Windows NT\CurrentVersion") as k:
            ed = str(winreg.QueryValueEx(k, "EditionID")[0])
        ed_map = {"Professional": "Pro", "ProfessionalN": "Pro", "Core": "Home",
                  "CoreN": "Home", "Enterprise": "Enterprise", "Education": "Education"}
        ed = ed_map.get(ed, ed)
        ver = platform.win32_ver()[0] or platform.release()
        return f"Windows {ver} {ed}".strip()
    except Exception:
        return platform.platform()


def _cpu_name() -> str:
    try:
        import winreg
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE,
                            r"HARDWARE\DESCRIPTION\System\CentralProcessor\0") as k:
            return _short_cpu(str(winreg.QueryValueEx(k, "ProcessorNameString")[0]))
    except Exception:
        return _short_cpu(platform.processor())


_SMBIOS_MEM_TYPE = {
    20: "DDR", 21: "DDR2", 22: "DDR2", 24: "DDR3", 26: "DDR4", 27: "LPDDR",
    28: "LPDDR2", 29: "LPDDR3", 30: "LPDDR4", 34: "DDR5", 35: "LPDDR5",
}


def _mem_hw() -> dict:
    """内存条硬件信息：DDR 代数 / 频率 / 条数 / 插槽数 / 单条容量（Win32_PhysicalMemory，CIM 一次查询）。"""
    out = {"type": None, "speed_mhz": None, "sticks": None, "slots": None, "stick_gb": None}
    ps = (
        "$m = @(Get-CimInstance Win32_PhysicalMemory | Select-Object SMBIOSMemoryType,Capacity,Speed); "
        "$s = (Get-CimInstance Win32_PhysicalMemoryArray | Select-Object -First 1).MemoryDevices; "
        "ConvertTo-Json -Compress -InputObject @{dimms=$m; slots=$s}"
    )
    try:
        r = subprocess.run(["powershell", "-NoProfile", "-Command", ps],
                           capture_output=True, text=True, timeout=15)
        d = json.loads(r.stdout or "{}")
        dimms = d.get("dimms") or []
        if isinstance(dimms, dict):
            dimms = [dimms]
        if dimms:
            tcs = [int(x.get("SMBIOSMemoryType") or 0) for x in dimms]
            tcode = max(set(tcs), key=tcs.count)
            out["type"] = _SMBIOS_MEM_TYPE.get(tcode)
            speeds = [int(x.get("Speed") or 0) for x in dimms if x.get("Speed")]
            if speeds:
                out["speed_mhz"] = max(speeds)
            caps = [int(x.get("Capacity") or 0) for x in dimms if x.get("Capacity")]
            out["sticks"] = len(dimms)
            if caps:
                out["stick_gb"] = round(max(caps) / GIB, 1)
        if d.get("slots"):
            out["slots"] = int(d["slots"])
    except Exception:
        pass
    return out


def _volume_label(root: str) -> str:
    try:
        buf = ctypes.create_unicode_buffer(261)
        ok = ctypes.windll.kernel32.GetVolumeInformationW(
            ctypes.c_wchar_p(root), buf, 261, None, None, None, None, 0)
        return buf.value if ok else ""
    except Exception:
        return ""


def _lan_ip() -> str:
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect(("8.8.8.8", 80))
        ip = s.getsockname()[0]
        s.close()
        return ip
    except Exception:
        return "127.0.0.1"


# ------------------------------------------------------------------ GPU: NVML


class _NvmlUtil(ctypes.Structure):
    _fields_ = [("gpu", ctypes.c_uint), ("memory", ctypes.c_uint)]


class _NvmlMem(ctypes.Structure):
    _fields_ = [("total", ctypes.c_ulonglong),
                ("free", ctypes.c_ulonglong),
                ("used", ctypes.c_ulonglong)]


class GpuSource:
    """NVML（nvml.dll）优先；任何一步失败退到 nvidia-smi 子进程。"""

    def __init__(self):
        self.mode = "none"
        self.name = ""
        self._nv = None
        self._handle = None
        try:
            lib = ctypes.WinDLL("nvml.dll")
            if lib.nvmlInit_v2() != 0:
                raise RuntimeError("nvmlInit_v2 failed")
            h = ctypes.c_void_p()
            if lib.nvmlDeviceGetHandleByIndex_v2(0, ctypes.byref(h)) != 0:
                raise RuntimeError("nvmlDeviceGetHandleByIndex_v2 failed")
            buf = ctypes.create_string_buffer(96)
            lib.nvmlDeviceGetName(h, buf, 96)
            self._nv = lib
            self._handle = h
            self.name = buf.value.decode("utf-8", "ignore")
            self.mode = "nvml"
        except Exception:
            self._nv = None
            self._handle = None
            self.mode = self._init_smi()

    def _init_smi(self) -> str:
        try:
            exe = self._smi_exe()
            out = subprocess.run(
                [exe, "--query-gpu=name", "--format=csv,noheader"],
                capture_output=True, text=True, timeout=5)
            if out.returncode == 0 and out.stdout.strip():
                self.name = out.stdout.strip().splitlines()[0].strip()
                return "nvidia-smi"
        except Exception:
            pass
        return "none"

    @staticmethod
    def _smi_exe() -> str:
        cand = os.path.join(os.environ.get("SystemRoot", r"C:\Windows"), "System32", "nvidia-smi.exe")
        return cand if os.path.exists(cand) else "nvidia-smi"

    def read(self):
        """→ dict(usage, temp_c, vram_used_gb, vram_total_gb) 或 None"""
        if self.mode == "nvml":
            try:
                util = _NvmlUtil()
                mem = _NvmlMem()
                temp = ctypes.c_uint(0)
                lib, h = self._nv, self._handle
                lib.nvmlDeviceGetUtilizationRates(h, ctypes.byref(util))
                lib.nvmlDeviceGetMemoryInfo(h, ctypes.byref(mem))
                lib.nvmlDeviceGetTemperature(h, 0, ctypes.byref(temp))
                return {
                    "usage_pct": int(util.gpu),
                    "temp_c": int(temp.value),
                    "vram_used_gb": round(mem.used / GIB, 1),
                    "vram_total_gb": round(mem.total / GIB, 1),
                }
            except Exception:
                self.mode = self._init_smi()
        if self.mode == "nvidia-smi":
            try:
                out = subprocess.run(
                    [self._smi_exe(), "--query-gpu=utilization.gpu,memory.used,memory.total,temperature.gpu",
                     "--format=csv,noheader,nounits"],
                    capture_output=True, text=True, timeout=5)
                if out.returncode == 0 and out.stdout.strip():
                    parts = [p.strip() for p in out.stdout.strip().splitlines()[0].split(",")]
                    u, mu, mt, t = parts[0], float(parts[1]), float(parts[2]), parts[3]
                    return {
                        "usage_pct": int(float(u)),
                        "temp_c": int(round(float(t))) if t not in ("", "[N/A]") else None,
                        "vram_used_gb": round(mu / 1024.0, 1),
                        "vram_total_gb": round(mt / 1024.0, 1),
                    }
            except Exception:
                pass
        return None


# ------------------------------------------------------------------ CPU 温度: LHM


class CpuTempSource:
    """LibreHardwareMonitor（需要 pythonnet + LHM dll；管理员 + PawnIO 驱动才有真实读数）。"""

    def __init__(self):
        self.mode = "none"
        self._cpu = None
        self._computer = None
        self.p_cores = None
        self.e_cores = None
        if not os.path.exists(LHM_DLL):
            return
        try:
            import clr  # pythonnet
            clr.AddReference(LHM_DLL)
            from LibreHardwareMonitor.Hardware import Computer
            c = Computer()
            c.IsCpuEnabled = True
            c.IsGpuEnabled = False
            c.IsMemoryEnabled = False
            c.IsMotherboardEnabled = False
            c.IsControllerEnabled = False
            c.Open()
            for hw in c.Hardware:
                if str(hw.HardwareType) == "Cpu":
                    self._cpu = hw
                    self._computer = c
                    break
            if self._cpu is not None:
                names = {str(s.Name) for s in self._cpu.Sensors if str(s.SensorType) == "Temperature"}
                self.p_cores = sum(1 for n in names if re.match(r"^P-Core #\d+$", n))
                self.e_cores = sum(1 for n in names if re.match(r"^E-Core #\d+$", n))
        except Exception:
            self._cpu = None
            self._computer = None

    def read(self):
        if self._cpu is None:
            return None
        try:
            self._cpu.Update()
            best = {}
            for s in self._cpu.Sensors:
                if str(s.SensorType) != "Temperature":
                    continue
                v = s.Value
                if v is None:
                    continue
                best[str(s.Name)] = float(v)
            for key in ("CPU Package", "Core Max", "Core Average"):
                if key in best:
                    self.mode = "lhm"
                    return round(best[key], 1)
            if best:
                self.mode = "lhm"
                return round(sum(best.values()) / len(best), 1)
        except Exception:
            pass
        return None

    def close(self):
        try:
            if self._computer is not None:
                self._computer.Close()
        except Exception:
            pass


# ------------------------------------------------------------------ collector


class Collector:
    def __init__(self):
        self.hostname = socket.gethostname()
        self.os_name = _win_os_name()
        self.cpu_name = _cpu_name()
        self.cpu_logical = psutil.cpu_count(logical=True) or 0
        self.cpu_physical = psutil.cpu_count(logical=False) or 0
        self.mem_hw = _mem_hw()
        self.gpu = GpuSource()
        self.cpu_temp = CpuTempSource()
        self._primed = False

    def _disks(self):
        out = []
        for p in psutil.disk_partitions(all=False):
            if "fixed" not in p.opts:
                continue
            try:
                u = psutil.disk_usage(p.mountpoint)
            except Exception:
                continue
            letter = p.device.rstrip("\\").rstrip(":")
            label = _volume_label(p.mountpoint)
            out.append({
                "letter": letter,
                "mount": p.mountpoint,
                "label": label,
                "fs": p.fstype,
                "pct": int(round(u.used / u.total * 100.0)) if u.total else 0,
                "used_gb": round(u.used / GIB, 1),
                "free_gb": round(u.free / GIB, 1),
                "total_gb": round(u.total / GIB, 1),
            })
        out.sort(key=lambda d: d["letter"])
        return out

    def sample(self):
        t0 = time.time()
        if not self._primed:
            psutil.cpu_percent(interval=None)
            time.sleep(0.15)
            self._primed = True
        cpu_pct = int(round(psutil.cpu_percent(interval=None)))
        cpu_temp = self.cpu_temp.read()
        g = self.gpu.read()
        vm = psutil.virtual_memory()
        used = vm.total - vm.available
        mem = {
            "pct": int(round(used / vm.total * 100.0)) if vm.total else 0,
            "used_gb": round(used / GIB, 1),
            "free_gb": round(vm.available / GIB, 1),
            "total_gb": round(vm.total / GIB, 1),
            "type": self.mem_hw.get("type"),
            "speed_mhz": self.mem_hw.get("speed_mhz"),
            "sticks": self.mem_hw.get("sticks"),
            "slots": self.mem_hw.get("slots"),
            "stick_gb": self.mem_hw.get("stick_gb"),
        }
        snap = {
            "ts": round(time.time(), 3),
            "host": self.hostname,
            "os": self.os_name,
            "uptime_s": int(time.time() - psutil.boot_time()),
            "cpu": {
                "pct": max(0, min(100, cpu_pct)),
                "temp_c": int(round(cpu_temp)) if cpu_temp is not None else None,
                "name": self.cpu_name,
                "threads": self.cpu_logical,
                "cores": self.cpu_physical,
                "p_cores": self.cpu_temp.p_cores,
                "e_cores": self.cpu_temp.e_cores,
            },
            "gpu": ({
                "name": _short_gpu(self.gpu.name),
                "name_full": self.gpu.name,
                "pct": g["usage_pct"],
                "temp_c": g["temp_c"],
                "vram_used_gb": g["vram_used_gb"],
                "vram_total_gb": g["vram_total_gb"],
            } if g else None),
            "mem": mem,
            "disks": self._disks(),
            "sources": {
                "cpu_temp": "lhm" if cpu_temp is not None else "none",
                "gpu": self.gpu.mode,
            },
            "sample_ms": int(round((time.time() - t0) * 1000)),
        }
        return snap

    def close(self):
        self.cpu_temp.close()


# ------------------------------------------------------------------ HTTP


class _State:
    lock = threading.Lock()
    body = b"{}"
    snap = None


class Handler(BaseHTTPRequestHandler):
    server_version = "pcmon/1.0"
    protocol_version = "HTTP/1.1"   # 支持 keep-alive：板端每秒一次 GET 不再每次握手

    def log_message(self, fmt, *args):  # 静默访问日志
        pass

    def _send(self, code, body: bytes, ctype: str):
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("Access-Control-Allow-Origin", "*")
        self.end_headers()
        try:
            self.wfile.write(body)
        except Exception:
            pass

    def do_GET(self):
        path = self.path.split("?", 1)[0]
        if path in ("/metrics", "/metrics.json", "/api/metrics"):
            with _State.lock:
                body = _State.body
            self._send(200, body, "application/json; charset=utf-8")
        elif path == "/health":
            self._send(200, b"ok\n", "text/plain; charset=utf-8")
        elif path == "/":
            txt = (b"PC VITALS telemetry\n"
                   b"  GET /metrics  -> JSON snapshot (1 Hz)\n"
                   b"  GET /health   -> ok\n")
            self._send(200, txt, "text/plain; charset=utf-8")
        else:
            self._send(404, b"not found\n", "text/plain; charset=utf-8")


# ------------------------------------------------------------------ beacon

BEACON_PORT = 8766   # 板端 net_pcmon 监听 UDP 广播，用来发现 PC 的当前 IP（DHCP 变了也能连上）


def _beacon_loop(http_port: int) -> None:
    payload = json.dumps({"pcmon": 1, "port": http_port}, separators=(",", ":")).encode("utf-8")
    import ipaddress
    while True:
        targets = set()
        try:
            for _, addrs in psutil.net_if_addrs().items():
                for a in addrs:
                    if a.family != socket.AF_INET or not a.address or not a.netmask:
                        continue
                    ip = a.address
                    if ip.startswith(("127.", "169.254.", "198.18.", "198.19.")) or ip == "0.0.0.0":
                        continue
                    try:
                        bc = ipaddress.IPv4Interface(f"{ip}/{a.netmask}").network.broadcast_address
                        targets.add(str(bc))
                    except Exception:
                        pass
            targets.add("255.255.255.255")
            sk = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            sk.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
            for t in targets:
                try:
                    sk.sendto(payload, (t, BEACON_PORT))
                except Exception:
                    pass
            sk.close()
        except Exception:
            pass
        time.sleep(2.0)


# ------------------------------------------------------------------ main


def main():
    ap = argparse.ArgumentParser(description="PC telemetry collector for P4 desktop screen")
    ap.add_argument("--host", default="0.0.0.0", help="HTTP bind address (default 0.0.0.0)")
    ap.add_argument("--port", type=int, default=8765, help="HTTP port (default 8765)")
    ap.add_argument("--interval", type=float, default=1.0, help="sample interval seconds (default 1.0)")
    ap.add_argument("--once", action="store_true", help="print one JSON sample and exit")
    ap.add_argument("--no-http", action="store_true", help="collect and print only, no HTTP server")
    ap.add_argument("--quiet", action="store_true", help="do not print each sample")
    args = ap.parse_args()
    try:
        sys.stdout.reconfigure(line_buffering=True)
    except Exception:
        pass

    col = Collector()

    if args.once:
        print(json.dumps(col.sample(), ensure_ascii=False, indent=2))
        col.close()
        return 0

    httpd = None
    if not args.no_http:
        try:
            httpd = ThreadingHTTPServer((args.host, args.port), Handler)
            httpd.daemon_threads = True
        except OSError as e:
            print(f"[pcmon] cannot bind {args.host}:{args.port}: {e}", file=sys.stderr)
            return 2
        th = threading.Thread(target=httpd.serve_forever, name="http", daemon=True)
        th.start()
        threading.Thread(target=_beacon_loop, args=(args.port,), name="beacon", daemon=True).start()

    print(f"[pcmon] host={col.hostname} os={col.os_name}")
    try:
        is_admin = bool(ctypes.windll.shell32.IsUserAnAdmin())
    except Exception:
        is_admin = False
    print(f"[pcmon] cpu={col.cpu_name} {col.cpu_logical}T/{col.cpu_physical}C  gpu={col.gpu.name or '-'} ({col.gpu.mode})  admin={is_admin}")
    mh = col.mem_hw
    print(f"[pcmon] mem={mh.get('type') or '?'} {mh.get('speed_mhz') or '?'}MHz  {mh.get('sticks') or '?'} stick(s) x {mh.get('stick_gb') or '?'}GB / {mh.get('slots') or '?'} slots")
    print(f"[pcmon] cpu_temp source: {col.cpu_temp.mode if col.cpu_temp.read() is not None else 'none (need admin + PawnIO driver for LHM)'}")
    if httpd is not None:
        ip = _lan_ip()
        print(f"[pcmon] metrics: http://{ip}:{args.port}/metrics  (also 127.0.0.1:{args.port})")
        print(f"[pcmon] beacon: UDP {BEACON_PORT} broadcast every 2s (board auto-discovers this IP; DHCP may change)")
    print(f"[pcmon] interval {args.interval}s, Ctrl+C to stop")

    nxt = time.time()
    try:
        while True:
            nxt += args.interval
            snap = col.sample()
            body = json.dumps(snap, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
            with _State.lock:
                _State.snap = snap
                _State.body = body
            if not args.quiet:
                c, g, m = snap["cpu"], snap["gpu"], snap["mem"]
                gt = f"{g['pct']}%/{g['temp_c']}C" if g else "-"
                ct = f"{c['pct']}%/{c['temp_c'] if c['temp_c'] is not None else '--'}C"
                dk = " ".join(f"{d['letter']}:{d['pct']}%" for d in snap["disks"])
                print(f"[pcmon] cpu {ct}  gpu {gt}  mem {m['pct']}% ({m['used_gb']}/{m['total_gb']}GB)  disk {dk}  ({snap['sample_ms']}ms)")
            wait = nxt - time.time()
            if wait > 0:
                time.sleep(wait)
            else:
                nxt = time.time()
    except KeyboardInterrupt:
        print("\n[pcmon] bye")
    finally:
        if httpd is not None:
            httpd.shutdown()
        col.close()
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception:
        traceback.print_exc()
        sys.exit(1)
