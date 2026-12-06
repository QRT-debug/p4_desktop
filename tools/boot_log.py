"""一次性：复位开发板并抓 12s 启动日志（验证烧进去的确实是新固件）。
用法：python tools/boot_log.py [COM7]
判据：
  - 出现 "board.i2c: I2C1 up"  -> 新的 I2C 单所有者生效
  - 出现 "board.touch: GT911 found" -> 触摸仍正常
  - 出现 "aidogui_init done"      -> 界面仍正常
  - **不**出现 "fps: avg=" / "touch probe ready" -> 诊断已默认关闭（新固件指纹）
"""
import sys
import time
import serial

PORT = sys.argv[1] if len(sys.argv) > 1 else "COM7"
BAUD = 115200
DUR = 12.0

p = serial.Serial()
p.port = PORT
p.baudrate = BAUD
p.timeout = 0.2

# 标准 ESP 复位序列：RTS->EN 拉低，再放开
p.dtr = False
p.rts = True
p.open()
time.sleep(0.15)
p.rts = False
time.sleep(0.05)

t0 = time.time()
lines = []
while time.time() - t0 < DUR:
    raw = p.readline()
    if not raw:
        continue
    line = raw.decode("utf-8", "replace").rstrip()
    if line:
        lines.append(line)
p.close()

text = "\n".join(lines)
print(text)

print("\n--- 判据 ---")
checks = [
    ("board.i2c: I2C1 up", "I2C 单所有者生效"),
    ("board.init: ek79007", "显示驱动进来了（注册表第 1 项）"),
    ("board.init: es8311", "音频 codec 进了注册表"),
    ("ES8311 ready", "ES8311 初始化成功"),
    ("tone done", "测试音写完了（喇叭应该响过）"),
    ("board init done:", "启动汇总（看末尾 ok/failed 数）"),
    ("GT911 found", "触摸正常"),
    ("aidogui_init done", "界面正常"),
]
for needle, why in checks:
    print(("PASS  " if needle in text else "MISS  ") + needle + "  <- " + why)

for bad, why in [("fps: avg=", "FPS 诊断（应关闭）"), ("touch probe ready", "触摸探针（应关闭）")]:
    print(("FAIL  " if bad in text else "PASS  ") + "!" + bad + "  <- " + why + " (不出现才对)")
