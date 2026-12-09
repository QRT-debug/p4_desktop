# -*- coding: utf-8 -*-
"""接收板子 framebuffer dump（可能连续多帧：idx=0/1/2 三个缓冲），各自存 PNG。

协议：`FBBEGIN <w> <h> <idx> <rx0> <ry0> <rw> <rh>\\n` + RGB565(小端) + `\\nFBEND\\n`
"""
import struct
import time
import zlib

import serial

PORT = "COM7"
OUTDIR = r"C:\Users\Admin\Desktop\p4_desktop\design"


def write_png(path, w, h, rgb):
    raw = b"".join(b"\x00" + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n"
                + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 6))
                + chunk(b"IEND", b""))


def to_rgb(data, rw, rh):
    rgb = bytearray(rw * rh * 3)
    for k in range(rw * rh):
        v = data[k * 2] | (data[k * 2 + 1] << 8)
        rgb[k * 3 + 0] = (((v >> 11) & 0x1F) * 255) // 31
        rgb[k * 3 + 1] = (((v >> 5) & 0x3F) * 255) // 63
        rgb[k * 3 + 2] = ((v & 0x1F) * 255) // 31
    return bytes(rgb)


def main():
    p = serial.Serial(PORT, 115200, timeout=0.5)
    buf = b""
    t0 = time.time()
    got = set()
    while time.time() - t0 < 60:
        c = p.read(65536)
        if c:
            buf += c
        while True:
            i = buf.find(b"FBBEGIN")
            if i < 0:
                break
            nl = buf.find(b"\n", i)
            if nl < 0:
                break
            try:
                w, h, idx, rx0, ry0, rw, rh = (int(x) for x in buf[i:nl].decode().split()[1:8])
            except Exception:
                buf = buf[nl + 1:]
                continue
            need = rw * rh * 2
            if len(buf) - (nl + 1) < need + 7:
                break                      # 还没收全
            data = buf[nl + 1: nl + 1 + need]
            buf = buf[nl + 1 + need:]
            path = "%s\\board_fb%d.png" % (OUTDIR, idx)
            write_png(path, rw, rh, to_rgb(data, rw, rh))
            got.add(idx)
            print("saved", path, rw, "x", rh, "size KB", len(data) // 1024)
            if len(got) >= 3:
                return
    print("got idx", sorted(got))
    p.close()


main()
