import subprocess, os, sys

TOOL = [r"C:\Users\Admin\.workbuddy\binaries\node\versions\22.23.4-6\node.exe", r"C:\Users\Admin\.workbuddy\binaries\node\versions\22.23.4-6\node_modules\lv_font_conv\lv_font_conv.js"]
OUT = r"C:/Users/Admin/Desktop/p4_desktop/components/ui_player/fonts/web"
os.makedirs(OUT, exist_ok=True)

ASCII = "".join(chr(c) for c in range(0x20, 0x7F))
TRACKS = [
    "2Someone - Star Unkind (Lanfranchi & Farina Remix)",
    "Benjamin、mpi、澤野弘之 - Inferno",
    "KoruSe、mzmff - Two Different Worlds",
    "Clarinda - Creation",
    "MitiS - Endeavors",
    "RJ Pasin - Heroes 2.0",
    "Sawada Kaori - Everything's Alright",
    "Valentin - One Sweetest",
    "泽田かおり - Everything's Alright",
    "澤野弘之 - The Dogs",
    "澤野弘之、R!N#Gemie - Call your name (Gv)",
    "ヨルシカ - 老人と海 (老人与海)",
]
EXTRA_CN = "本地文件播放暂停切歌静音封面、"
chars = set()
for t in TRACKS:
    chars.update(t)
chars.update(EXTRA_CN)
chars.update(["·", "↗", "↔", "→", "←"])
cjk_syms = "".join(sorted(c for c in chars if ord(c) >= 0x20))

def gen(font, size, name, syms=None, ranges=None, bpp=4, fallback=None):
    out = os.path.join(OUT, name + ".c")
    cmd = TOOL + ["--font", font, "--size", str(size), "--bpp", str(bpp), "--format", "lvgl",
           "--no-compress", "--lv-include", "lvgl.h", "--lv-font-name", name, "-o", out]
    if fallback:
        cmd += ["--lv-fallback", fallback]
    if ranges:
        cmd += ["-r", ranges]
    else:
        cmd += ["--symbols", syms]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        print("FAIL", name, r.stdout[-500:], r.stderr[-500:])
    else:
        print("ok", name, os.path.getsize(out), "bytes")

BAHN = r"C:\Windows\Fonts\bahnschrift.ttf"
CONS = r"C:\Windows\Fonts\consola.ttf"
ARI = r"C:\Windows\Fonts\ARIALUNI.ttf"

gen(BAHN, 10, "ui_pl_disp_10", syms=ASCII + "·×")
gen(BAHN, 11, "ui_pl_disp_11", syms=ASCII + "·×")
gen(BAHN, 15, "ui_pl_disp_15", syms=ASCII + "·×")
gen(BAHN, 21, "ui_pl_disp_21", syms=ASCII + "·×")
gen(BAHN, 28, "ui_pl_disp_28", syms=ASCII + "·×")
gen(BAHN, 84, "ui_pl_disp_84", syms="0123456789/- ")

gen(CONS, 9, "ui_pl_mono_9", syms=ASCII + "·")
gen(CONS, 10, "ui_pl_mono_10", syms=ASCII + "·")
gen(CONS, 11, "ui_pl_mono_11", syms=ASCII + "·")
gen(CONS, 12, "ui_pl_mono_12", syms=ASCII + "·")
gen(CONS, 13, "ui_pl_mono_13", syms=ASCII + "·")

gen(ARI, 11, "ui_pl_cn_11", syms=ASCII + cjk_syms, fallback="ui_font_cn18")
gen(ARI, 13, "ui_pl_cn_13", syms=ASCII + cjk_syms, fallback="ui_font_cn18")
gen(ARI, 15, "ui_pl_cn_15", syms=ASCII + cjk_syms, fallback="ui_font_cn18")
