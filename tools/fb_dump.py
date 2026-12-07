"""从串口接收板子的 framebuffer 转储并保存 PNG

协议：FBBEGIN <w> <h> <idx>\n + 原始 RGB565(小端) + \nFBEND\n
用法： python tools/fb_dump.py COM7 design/panel_0.png [超时秒]
"""
import serial, sys, struct, zlib, time

port, out = sys.argv[1], sys.argv[2]
count = int(sys.argv[4]) if len(sys.argv) > 4 else 1
limit = float(sys.argv[3]) if len(sys.argv) > 3 else 60.0

def write_png(path, w, h, rgb):
    raw = b''.join(b'\x00' + rgb[y*w*3:(y+1)*w*3] for y in range(h))
    def chunk(t, d):
        return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t+d) & 0xFFFFFFFF)
    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n' +
        chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
        chunk(b'IDAT', zlib.compress(raw, 6)) + chunk(b'IEND', b''))

s = serial.Serial(port, 1500000, timeout=1)
buf = bytearray()
t0 = time.time()
w = h = idx = None
n = 0
while time.time() - t0 < limit:
    data = s.read(65536)
    if not data:
        continue
    buf += data
    if w is None:
        i = buf.find(b'FBBEGIN')
        if i >= 0:
            j = buf.find(b'\n', i)
            if j > 0:
                parts = buf[i:j].split()
                w, h, idx = int(parts[1]), int(parts[2]), int(parts[3])
                if len(parts) > 7:
                    rx, ry, rw, rh = (int(parts[4]), int(parts[5]), int(parts[6]), int(parts[7]))
                    w, h = rw, rh
                print('区域 x%d y%d %dx%d' % (rx, ry, w, h))
                buf = bytearray(buf[j+1:])
                print('收到 FBBEGIN %dx%d idx=%d' % (w, h, idx))
    else:
        need = w * h * 2
        if len(buf) >= need:
            raw = bytes(buf[:need])
            rgb = bytearray(w * h * 3)
            # ★ 面板扫描方向与内存顺序差 180°：行倒序 + 行内像素倒序
            for i in range(w * h):
                src = (h - 1 - i // w) * w + (w - 1 - (i % w))
                v = raw[2*src] | (raw[2*src+1] << 8)      # 小端 RGB565
                r = ((v >> 11) & 0x1F) * 255 // 31
                g = ((v >> 5) & 0x3F) * 255 // 63
                b = (v & 0x1F) * 255 // 31
                rgb[3*i:3*i+3] = bytes((r, g, b))
            path = out if count == 1 else out.replace('.png', '_%d.png' % n)
            write_png(path, w, h, bytes(rgb))
            print('saved', path)
            n += 1
            if n >= count:
                sys.exit(0)
            # ★ 跳过 payload 后的 "\nFBEND\n"，否则下一帧会整体错位 8 字节（实测花屏）
            k = buf.find(b'FBEND', need)
            buf = bytearray(buf[k+5:] if k > 0 else buf[need:])
            w = None
print('超时，没收到完整帧')
sys.exit(1)
