"""
零依赖截屏工具（Python 标准库 ctypes → Win32 GDI，输出 PNG）

背景：本机 PowerShell 的 Add-Type 被安全策略拦截，python 也没有 Pillow，
所以这里直接用 ctypes 调 GDI 抓窗口/屏幕，自己写 PNG（zlib 是标准库）。

★ 不打扰用户：优先用 PrintWindow 直接取窗口内容（不抢焦点、不置顶）；
  只有在 PrintWindow 失败（全黑）时才临时置顶 + BitBlt，
  并且**截完把前台还给原来那个窗口**。

用法：
    python sim/shot.py --list                      列出所有可见窗口标题
    python sim/shot.py                             截全屏 → sim/shot.png
    python sim/shot.py --window p4_desktop         截标题含该子串的窗口
    python sim/shot.py --window p4_desktop -o x.png
    python sim/shot.py --window p4_desktop --minimize   截完把该窗口最小化（默认只还原前台）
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
PW_RENDERFULLCONTENT = 2

# 64 位下句柄是 8 字节，必须声明 argtypes，否则特殊值（HWND_TOPMOST=-1）会被截断
user32.GetWindowRect.argtypes = [wt.HWND, ctypes.POINTER(wt.RECT)]
user32.SetWindowPos.argtypes = [wt.HWND, wt.HWND, ctypes.c_int, ctypes.c_int,
                                ctypes.c_int, ctypes.c_int, ctypes.c_uint]
user32.SetWindowPos.restype = wt.BOOL
user32.ShowWindow.argtypes = [wt.HWND, ctypes.c_int]
user32.BringWindowToTop.argtypes = [wt.HWND]
user32.SetForegroundWindow.argtypes = [wt.HWND]
user32.SetForegroundWindow.restype = wt.BOOL
user32.GetForegroundWindow.restype = wt.HWND
user32.GetWindowTextW.argtypes = [wt.HWND, ctypes.c_wchar_p, ctypes.c_int]
user32.GetWindowTextLengthW.argtypes = [wt.HWND]
user32.IsWindowVisible.argtypes = [wt.HWND]
user32.PrintWindow.argtypes = [wt.HWND, wt.HDC, ctypes.c_uint]
user32.PrintWindow.restype = wt.BOOL
user32.GetWindowDC.argtypes = [wt.HWND]
user32.GetWindowDC.restype = wt.HDC
user32.ReleaseDC.argtypes = [wt.HWND, wt.HDC]
gdi32.BitBlt.argtypes = [wt.HDC, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int,
                         wt.HDC, ctypes.c_int, ctypes.c_int, wt.DWORD]
gdi32.GetDIBits.argtypes = [wt.HDC, wt.HBITMAP, wt.UINT, wt.UINT, ctypes.c_void_p,
                            ctypes.c_void_p, wt.UINT]

# ★ 这几个 GDI 函数必须声明 argtypes：64 位下 HDC/HBITMAP 是 8 字节，
#   不声明会把 Python int 截断/溢出（报 "int too long to convert"）。
gdi32.CreateCompatibleDC.argtypes = [wt.HDC]
gdi32.CreateCompatibleDC.restype = wt.HDC
gdi32.CreateCompatibleBitmap.argtypes = [wt.HDC, ctypes.c_int, ctypes.c_int]
gdi32.CreateCompatibleBitmap.restype = wt.HBITMAP
gdi32.SelectObject.argtypes = [wt.HDC, wt.HGDIOBJ]
gdi32.SelectObject.restype = wt.HGDIOBJ
gdi32.DeleteObject.argtypes = [wt.HGDIOBJ]
gdi32.DeleteDC.argtypes = [wt.HDC]

HWND_TOPMOST = wt.HWND(-1)
HWND_NOTOPMOST = wt.HWND(-2)
HWND_BOTTOM = wt.HWND(1)
SWP_NOSIZE = 0x0001
SWP_NOMOVE = 0x0002
SWP_SHOWWINDOW = 0x0040
SW_RESTORE = 9
SW_MINIMIZE = 6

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


def _enum_visible(substr=None):
    found = []

    @ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    def cb(hwnd, _):
        if user32.IsWindowVisible(hwnd):
            n = user32.GetWindowTextLengthW(hwnd)
            if n > 0:
                buf = ctypes.create_unicode_buffer(n + 1)
                user32.GetWindowTextW(hwnd, buf, n + 1)
                title = buf.value
                if substr is None or substr.lower() in title.lower():
                    found.append((hwnd, title))
        return True

    user32.EnumWindows(cb, 0)
    return found


def list_windows():
    for hwnd, title in _enum_visible():
        print(f"{hwnd:>10}  {title}")


def find_window(substr):
    return _enum_visible(substr)


def write_png(path, w, h, bgra, src_w):
    """把 32bpp BGRA（top-down）写成 8bit RGB PNG。"""
    stride = src_w * 4
    rows = []
    for y in range(h):
        row = bgra[y * stride: y * stride + w * 4]
        rgb = bytearray(w * 3)
        rgb[0::3] = row[2::4]
        rgb[1::3] = row[1::4]
        rgb[2::3] = row[0::4]
        rows.append(b"\x00" + bytes(rgb))          # filter type 0
    raw = b"".join(rows)

    def chunk(typ, data):
        return (struct.pack(">I", len(data)) + typ + data +
                struct.pack(">I", zlib.crc32(typ + data) & 0xFFFFFFFF))

    ihdr = struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)   # 8bit truecolor RGB
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", ihdr))
        f.write(chunk(b"IDAT", zlib.compress(raw, 6)))
        f.write(chunk(b"IEND", b""))


def _dib_bits(memdc, bmp, w, h):
    bi = BITMAPINFOHEADER()
    bi.biSize = ctypes.sizeof(BITMAPINFOHEADER)
    bi.biWidth = w
    bi.biHeight = -h
    bi.biPlanes = 1
    bi.biBitCount = 32
    bi.biCompression = BI_RGB

    buf = ctypes.create_string_buffer(w * h * 4)
    got = gdi32.GetDIBits(memdc, bmp, 0, h, buf, ctypes.byref(bi), 0)
    return buf.raw if got == h else None


def grab_screen(x, y, w, h):
    """从屏幕可见内容抓（被遮挡就会串味）"""
    hdc = user32.GetDC(0)
    memdc = gdi32.CreateCompatibleDC(hdc)
    bmp = gdi32.CreateCompatibleBitmap(hdc, w, h)
    old = gdi32.SelectObject(memdc, bmp)

    ok = gdi32.BitBlt(memdc, 0, 0, w, h, hdc, x, y, SRCCOPY)
    pixels = _dib_bits(memdc, bmp, w, h) if ok else None

    gdi32.SelectObject(memdc, old)
    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(memdc)
    user32.ReleaseDC(0, hdc)
    return pixels


def grab_window(hwnd, w, h):
    """用 PrintWindow 直接取窗口内容 —— 不置顶、不抢焦点"""
    hdc = user32.GetWindowDC(hwnd)
    memdc = gdi32.CreateCompatibleDC(hdc)
    bmp = gdi32.CreateCompatibleBitmap(hdc, w, h)
    old = gdi32.SelectObject(memdc, bmp)

    ok = user32.PrintWindow(hwnd, memdc, PW_RENDERFULLCONTENT)
    pixels = _dib_bits(memdc, bmp, w, h) if ok else None

    gdi32.SelectObject(memdc, old)
    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(memdc)
    user32.ReleaseDC(hwnd, hdc)
    return pixels


def looks_blank(pixels, step=61):
    """PrintWindow 对某些窗口会返回全黑 —— 抽样判断非零字节比例"""
    if not pixels:
        return True
    sample = pixels[::step]
    nz = sum(1 for b in sample if b)
    return (nz / max(len(sample), 1)) < 0.02


def main(argv):
    out = "sim/shot.png"
    title_sub = None
    listing = False
    do_minimize = False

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
        elif a == "--minimize":
            do_minimize = True
        else:
            raise SystemExit(f"unknown arg: {a}")
        i += 1

    if listing:
        list_windows()
        return 0

    hwnd = None
    fg = user32.GetForegroundWindow()

    if title_sub:
        hits = find_window(title_sub)
        if not hits:
            print(f"no visible window matching '{title_sub}'")
            print("--- candidates ---")
            list_windows()
            return 2
        hwnd, title = hits[0]

        rect = wt.RECT()
        user32.GetWindowRect(hwnd, ctypes.byref(rect))
        x, y = rect.left, rect.top
        w, h = rect.right - rect.left, rect.bottom - rect.top
        print(f"window '{title}' @ ({x},{y}) size {w}x{h}")
    else:
        x = y = 0
        w = user32.GetSystemMetrics(0)
        h = user32.GetSystemMetrics(1)
        print(f"fullscreen {w}x{h}")

    pixels = None
    how = "screen"

    # ① 先试不打扰的方式
    if hwnd is not None:
        pixels = grab_window(hwnd, w, h)
        if pixels and not looks_blank(pixels):
            how = "PrintWindow"
        else:
            pixels = None

    # ② 回退：临时置顶 + BitBlt（会闪一下，但截完立刻还原）
    if pixels is None:
        raised = False
        if hwnd is not None:
            user32.ShowWindow(hwnd, SW_RESTORE)
            user32.SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                                SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW)
            user32.BringWindowToTop(hwnd)
            user32.SetForegroundWindow(hwnd)
            raised = True
            time.sleep(0.45)

        pixels = grab_screen(x, y, w, h)

        if raised:
            user32.SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0,
                                SWP_NOMOVE | SWP_NOSIZE)
            if do_minimize:
                user32.ShowWindow(hwnd, SW_MINIMIZE)
            elif fg and fg != hwnd:
                # 把前台还给截图前那个窗口（通常是用户的聊天/编辑器）
                user32.SetForegroundWindow(fg)
                time.sleep(0.15)
                if user32.GetForegroundWindow() != fg:
                    # 被前台锁挡住时兜底：把目标窗口压到最底下
                    user32.SetWindowPos(hwnd, HWND_BOTTOM, 0, 0, 0, 0,
                                        SWP_NOMOVE | SWP_NOSIZE)

        how = "BitBlt(raised)"

    if pixels is None:
        print("grab failed")
        return 1

    write_png(out, w, h, pixels, w)
    import os
    print(f"saved {out} ({w}x{h}, {os.path.getsize(out)//1024} KB) via {how}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
