"""
零依赖截屏工具（Python 标准库 ctypes → Win32 GDI，输出 PNG）

背景：本机 PowerShell 的 Add-Type 被安全策略拦截，python 也没有 Pillow，
所以这里直接用 ctypes 调 GDI 抓屏幕/窗口，自己写 PNG（zlib 是标准库）。

用法：
    python sim/shot.py --list                     列出所有可见窗口标题
    python sim/shot.py                            截全屏 → sim/shot.png
    python sim/shot.py --window p4_desktop        截标题含该子串的窗口 → sim/shot.png
    python sim/shot.py --window p4_desktop -o x.png
"""

import ctypes
import ctypes.wintypes as wt
import struct
import sys
import time
import zlib

user32 = ctypes.windll.user32
gdi32 = ctypes.windll.gdi32

SRCCOPY = 0x00CC0020
BI_RGB = 0

# 64 位下句柄是 8 字节，必须声明 argtypes，否则特殊值（HWND_TOPMOST=-1）会被截断
user32.GetWindowRect.argtypes = [wt.HWND, ctypes.POINTER(wt.RECT)]
user32.SetWindowPos.argtypes = [wt.HWND, wt.HWND, ctypes.c_int, ctypes.c_int,
                                ctypes.c_int, ctypes.c_int, ctypes.c_uint]
user32.SetWindowPos.restype = wt.BOOL
user32.ShowWindow.argtypes = [wt.HWND, ctypes.c_int]
user32.BringWindowToTop.argtypes = [wt.HWND]
user32.SetForegroundWindow.argtypes = [wt.HWND]
user32.GetWindowTextW.argtypes = [wt.HWND, ctypes.c_wchar_p, ctypes.c_int]
user32.GetWindowTextLengthW.argtypes = [wt.HWND]
user32.IsWindowVisible.argtypes = [wt.HWND]
gdi32.BitBlt.argtypes = [wt.HDC, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int,
                         wt.HDC, ctypes.c_int, ctypes.c_int, wt.DWORD]
gdi32.GetDIBits.argtypes = [wt.HDC, wt.HBITMAP, wt.UINT, wt.UINT, ctypes.c_void_p,
                            ctypes.c_void_p, wt.UINT]

HWND_TOPMOST = wt.HWND(-1)
HWND_NOTOPMOST = wt.HWND(-2)
SWP_NOSIZE = 0x0001
SWP_NOMOVE = 0x0002
SWP_SHOWWINDOW = 0x0040
SW_RESTORE = 9

# 让 GetWindowRect / GetSystemMetrics 返回物理像素（避免 DPI 缩放下裁剪错位）
try:
    ctypes.windll.shcore.SetProcessDpiAwareness(2)   # PER_MONITOR_DPI_AWARE
except Exception:
    pass


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [
        ("biSize", wt.DWORD), ("biWidth", wt.LONG), ("biHeight", wt.LONG),
        ("biPlanes", wt.WORD), ("biBitCount", wt.WORD),
        ("biCompression", wt.DWORD), ("biSizeImage", wt.DWORD),
        ("biXPelsPerMeter", wt.LONG), ("biYPelsPerMeter", wt.LONG),
        ("biClrUsed", wt.DWORD), ("biClrImportant", wt.DWORD),
    ]


def list_windows():
    found = []

    @ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    def cb(hwnd, _):
        if user32.IsWindowVisible(hwnd):
            n = user32.GetWindowTextLengthW(hwnd)
            if n > 0:
                buf = ctypes.create_unicode_buffer(n + 1)
                user32.GetWindowTextW(hwnd, buf, n + 1)
                found.append((hwnd, buf.value))
        return True

    user32.EnumWindows(cb, 0)
    for hwnd, title in found:
        print(f"{hwnd:>10}  {title}")


def find_window(substr):
    hits = []

    @ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    def cb(hwnd, _):
        if user32.IsWindowVisible(hwnd):
            n = user32.GetWindowTextLengthW(hwnd)
            if n > 0:
                buf = ctypes.create_unicode_buffer(n + 1)
                user32.GetWindowTextW(hwnd, buf, n + 1)
                if substr.lower() in buf.value.lower():
                    hits.append((hwnd, buf.value))
        return True

    user32.EnumWindows(cb, 0)
    return hits


def write_png(path, w, h, bgra, src_w):
    """把 32bpp BGRA（top-down）写成 8bit RGB PNG。"""
    stride = src_w * 4
    rows = []
    for y in range(h):
        row = bgra[y * stride: y * stride + w * 4]
        # BGRA -> RGB
        rgb = bytearray(w * 3)
        rgb[0::3] = row[2::4]
        rgb[1::3] = row[1::4]
        rgb[2::3] = row[0::4]
        rows.append(b"\x00" + bytes(rgb))          # filter type 0
    raw = b"".join(rows)

    def chunk(typ, data):
        return (struct.pack(">I", len(data)) + typ + data +
                struct.pack(">I", zlib.crc32(typ + data) & 0xFFFFFFFF))

    ihdr = struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)   # 8bit, truecolor RGB
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", ihdr))
        f.write(chunk(b"IDAT", zlib.compress(raw, 6)))
        f.write(chunk(b"IEND", b""))


def grab(x, y, w, h):
    hdc = user32.GetDC(0)
    memdc = gdi32.CreateCompatibleDC(hdc)
    bmp = gdi32.CreateCompatibleBitmap(hdc, w, h)
    old = gdi32.SelectObject(memdc, bmp)

    ok = gdi32.BitBlt(memdc, 0, 0, w, h, hdc, x, y, SRCCOPY)

    bi = BITMAPINFOHEADER()
    bi.biSize = ctypes.sizeof(BITMAPINFOHEADER)
    bi.biWidth = w
    bi.biHeight = -h
    bi.biPlanes = 1
    bi.biBitCount = 32
    bi.biCompression = BI_RGB

    buf = ctypes.create_string_buffer(w * h * 4)
    got = gdi32.GetDIBits(memdc, bmp, 0, h, buf, ctypes.byref(bi), 0)

    gdi32.SelectObject(memdc, old)
    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(memdc)
    user32.ReleaseDC(0, hdc)

    if not ok or got != h:
        return None
    return buf.raw


def main(argv):
    out = "sim/shot.png"
    title_sub = None
    listing = False
    i = 1
    while i < len(argv):
        a = argv[i]
        if a == "--list":
            listing = True
        elif a == "--window":
            i += 1
            title_sub = argv[i]
        elif a in ("-o", "--out"):
            i += 1
            out = argv[i]
        else:
            raise SystemExit(f"unknown arg: {a}")
        i += 1

    if listing:
        list_windows()
        return 0

    if title_sub:
        hits = find_window(title_sub)
        if not hits:
            print(f"no visible window matching '{title_sub}'")
            print("--- candidates ---")
            list_windows()
            return 2
        hwnd, title = hits[0]

        # 置顶并前台化：BitBlt 抓的是"屏幕上看得见的内容"，被遮挡就串味
        user32.ShowWindow(hwnd, SW_RESTORE)
        user32.SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                            SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW)
        user32.BringWindowToTop(hwnd)
        user32.SetForegroundWindow(hwnd)
        time.sleep(0.45)

        rect = wt.RECT()
        user32.GetWindowRect(hwnd, ctypes.byref(rect))
        x, y = rect.left, rect.top
        w, h = rect.right - rect.left, rect.bottom - rect.top
        print(f"window '{title}' @ ({x},{y}) size {w}x{h}")
    else:
        hwnd = None
        x = y = 0
        w = user32.GetSystemMetrics(0)
        h = user32.GetSystemMetrics(1)
        print(f"fullscreen {w}x{h}")

    pixels = grab(x, y, w, h)

    if hwnd is not None:
        user32.SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0,
                            SWP_NOMOVE | SWP_NOSIZE)

    if pixels is None:
        print("grab failed")
        return 1

    write_png(out, w, h, pixels, w)
    import os
    print(f"saved {out} ({w}x{h}, {os.path.getsize(out)//1024} KB)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
