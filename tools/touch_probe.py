# -*- coding: utf-8 -*-
"""零扰动抓串口，只留下触摸探针与触摸相关日志。用法: python tools/touch_probe.py [秒数]"""
import sys, time, re
import serial

PORT, BAUD = "COM7", 115200
DUR = int(sys.argv[1]) if len(sys.argv) > 1 else 60

p = serial.Serial()
p.port, p.baudrate, p.timeout = PORT, BAUD, 0.3
p.dtr = False          # ★ 必须在 open() 之前，否则打开串口就等于复位板子
p.rts = False
p.open()

print(f"# listening {PORT} for {DUR}s (zero-disturb)", flush=True)
t0 = time.time()
buf = []
while time.time() - t0 < DUR:
    raw = p.readline()
    if not raw:
        continue
    line = raw.decode("utf-8", "replace").rstrip()
    if re.search(r"touchprobe|touch|indev|gt911", line, re.I):
        buf.append(line)
        print(line, flush=True)
p.close()
open("design/touch_log.txt", "w", encoding="utf-8").write("\n".join(buf))
print(f"# done, {len(buf)} lines -> design/touch_log.txt", flush=True)
