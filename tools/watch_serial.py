"""临时：零扰动读 COM6（7B 的 CH343P）。逻辑同 tools/watch_log.py，只改端口。"""
import time
import serial

PORT = "COM7"
BAUD = 115200

p = serial.Serial()
p.port = PORT
p.baudrate = BAUD
p.timeout = 0.3
# 必须在 open() 之前
p.dtr = False
p.rts = False
p.open()

DUR = 20
print(f"# listening {PORT} @ {BAUD} for {DUR}s", flush=True)
t0 = time.time()
n = 0
while time.time() - t0 < DUR:
    raw = p.readline()
    if not raw:
        continue
    line = raw.decode("utf-8", "replace").rstrip()
    if line:
        print(f"[{time.time() - t0:6.2f}] {line}", flush=True)
        n += 1
p.close()
print(f"# done, {n} lines", flush=True)
