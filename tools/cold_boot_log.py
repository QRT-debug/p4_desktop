# -*- coding: utf-8 -*-
"""冷启动日志：等你拔掉 USB → 等端口消失 → 等你插回 → 从第一行开始抓。

为什么不能直接开着串口抓：**拔掉 USB 时板子断电、COM7 也随之消失**，
原来的串口句柄直接失效 → 抓不到断电之后的重启过程。
所以流程必须是：等端口消失 → 等端口回来 → 再打开抓。

用法：
    python tools/cold_boot_log.py            # 默认 COM7，抓到 25 秒
    python tools/cold_boot_log.py COM7 40    # 指定端口和抓取秒数
"""
import sys
import time

import serial
from serial.tools import list_ports

PORT_HINT = sys.argv[1] if len(sys.argv) > 1 else "COM7"
CAPTURE_SEC = float(sys.argv[2]) if len(sys.argv) > 2 else 25.0
KEYS = ("board.sd", "board.init", "sd_hot", "mount busy", "attempt", "mounted",
        "card", "status icons", "alive", "rst:", "Guru", "assert", "Backtrace")


def find_port():
    """按 VID/PID 找 USB-Serial-JTAG（不硬绑 COM 号，插回可能换号）"""
    for p in list_ports.comports():
        hwid = (p.hwid or "").upper()
        if "VID_303A" in hwid or "PID_1001" in hwid:
            return p.device
    for p in list_ports.comports():
        if p.device == PORT_HINT:
            return p.device
    return None


def wait_gone(timeout=90):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if find_port() is None:
            return True
        time.sleep(0.25)
    return False


def wait_back(timeout=90):
    t0 = time.time()
    while time.time() - t0 < timeout:
        p = find_port()
        if p:
            return p
        time.sleep(0.2)
    return None


print("[1/3] 请现在拔掉 USB（板子断电）…", flush=True)
if not wait_gone():
    print("      90 秒内没等到断电，退出", flush=True)
    sys.exit(1)
print("[2/3] 已断电。请插回 USB（板子上电）…", flush=True)
port = wait_back()
if not port:
    print("      90 秒内没等到上电，退出", flush=True)
    sys.exit(1)
print("[3/3] 端口 %s 回来了，开始抓 %.0f 秒…\n" % (port, CAPTURE_SEC), flush=True)

try:
    sp = serial.Serial(port, 115200, timeout=0.2)
except Exception:
    time.sleep(0.4)
    sp = serial.Serial(port, 115200, timeout=0.2)

t0 = time.time()
lines = []
while time.time() - t0 < CAPTURE_SEC:
    try:
        raw = sp.readline()
    except Exception:
        break
    if not raw:
        continue
    s = raw.decode("utf-8", "replace").rstrip()
    if s and any(k in s for k in KEYS):
        lines.append("%5.2fs  %s" % (time.time() - t0, s[:126]))
        print(lines[-1], flush=True)
sp.close()

print("\n---- 判据 ----")
joined = "\n".join(lines)
if "rst:" in joined and "0x17" not in joined:
    print("reset reason 不是 CHIP_USB_UART_RESET ⇒ 这次是真冷启动 ✓")
if "mounted on attempt 1" in joined:
    print("第一次挂载就成功 ⇒ 冷启动没踩到'半初始化'坑")
elif "attempt" in joined and "failed" in joined:
    print("有 attempt failed ⇒ 走了重试，看最后是否挂上")
if "retry " in joined:
    print("出现了 sd_retry ⇒ 走的是后台重试路径（10×2s）")
if "mount busy" in joined:
    print("出现 mount busy ⇒ 有任务争用，锁起了作用")
if "mounted at /sdcard" not in joined:
    print("⚠ 没看到 mounted ⇒ 卡没挂上，需要排查")
