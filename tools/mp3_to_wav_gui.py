# -*- coding: utf-8 -*-
"""MP3 → WAV 图形工具（Tkinter，无需安装额外界面库）。

输出规格按本板固件写死（代码为准）：
  board.h:63  BOARD_AUDIO_SAMPLE_RATE = 48000
  board_audio.c:54  I2S_SLOT_MODE_MONO
  board_audio.c:138 bits_per_sample = 16
⇒ 默认 48000 Hz / 16 bit / 单声道。

用法：双击 tools/转换工具.bat，或
      C:\\Users\\Admin\\AppData\\Local\\Programs\\Python\\Python313\\python.exe tools/mp3_to_wav_gui.py
"""
import os
import queue
import threading
import traceback
import wave
import tkinter as tk
from tkinter import filedialog, messagebox, ttk

import miniaudio

AUDIO_EXT = (".mp3", ".m4a", ".flac", ".ogg", ".wav", ".aac", ".wma")
BG = "#15161c"
FG = "#e6e8ee"
SUB = "#8b93a7"
ACCENT = "#3ecf8e"
CARD = "#1e2028"


class App:
    def __init__(self, root):
        self.root = root
        root.title("MP3 → WAV · 适配 P4 桌面屏（48k / 16bit / 单声道）")
        root.geometry("820x560")
        root.configure(bg=BG)
        root.minsize(700, 480)

        self.files = []
        self.outdir = ""
        self.q = queue.Queue()
        self.running = False

        self._build()
        self.root.after(100, self._poll)

    # ---------------- 界面 ----------------
    def _label(self, parent, text, size=10, color=FG, bold=False):
        return tk.Label(parent, text=text, bg=parent["bg"], fg=color,
                        font=("Microsoft YaHei UI", size, "bold" if bold else "normal"))

    def _build(self):
        top = tk.Frame(self.root, bg=BG)
        top.pack(fill="x", padx=16, pady=(14, 6))
        self._label(top, "音频文件", 11, FG, True).pack(side="left")
        self._label(top, "（支持多选；输出 48k/16bit/单声道，可直接拷进 SD 卡 music 文件夹）",
                    9, SUB).pack(side="left", padx=(8, 0))

        btns = tk.Frame(top, bg=BG)
        btns.pack(side="right")
        for txt, cmd in (("添加文件", self.add_files), ("添加文件夹", self.add_dir),
                         ("清空", self.clear)):
            tk.Button(btns, text=txt, command=cmd, bg=CARD, fg=FG, relief="flat",
                      activebackground="#2a2d38", activeforeground=FG,
                      padx=12, pady=4).pack(side="left", padx=4)

        # 列表
        body = tk.Frame(self.root, bg=CARD)
        body.pack(fill="both", expand=True, padx=16, pady=6)
        style = ttk.Style()
        style.theme_use("clam")
        style.configure("T.Treeview", background=CARD, fieldbackground=CARD,
                        foreground=FG, rowheight=26, borderwidth=0)
        style.configure("T.Treeview.Heading", background="#262936", foreground=SUB,
                        relief="flat")
        style.map("T.Treeview", background=[("selected", "#2f5f4b")],
                  foreground=[("selected", "#ffffff")])
        self.tree = ttk.Treeview(body, columns=("name", "size", "out"),
                                 show="headings", style="T.Treeview")
        for col, txt, w in (("name", "文件", 380), ("size", "大小", 110), ("out", "预计 WAV", 140)):
            self.tree.heading(col, text=txt)
            self.tree.column(col, width=w, anchor="w")
        self.tree.pack(fill="both", expand=True, padx=6, pady=6)

        # 选项
        opt = tk.Frame(self.root, bg=BG)
        opt.pack(fill="x", padx=16, pady=4)
        self._label(opt, "采样率").pack(side="left")
        self.rate = tk.StringVar(value="48000")
        cb = ttk.Combobox(opt, textvariable=self.rate, width=8, state="readonly",
                          values=("48000", "44100", "32000", "22050"))
        cb.pack(side="left", padx=(6, 16))
        self._label(opt, "声道").pack(side="left")
        self.ch = tk.StringVar(value="单声道")
        ttk.Combobox(opt, textvariable=self.ch, width=8, state="readonly",
                     values=("单声道", "立体声")).pack(side="left", padx=(6, 16))
        self._label(opt, "输出目录").pack(side="left")
        tk.Button(opt, text="选择…", command=self.pick_out, bg=CARD, fg=FG, relief="flat",
                  padx=10).pack(side="left", padx=(6, 6))
        self.out_lbl = self._label(opt, "与源文件同目录", 9, SUB)
        self.out_lbl.pack(side="left")

        # 进度 + 开始
        run = tk.Frame(self.root, bg=BG)
        run.pack(fill="x", padx=16, pady=(4, 4))
        self.pb = ttk.Progressbar(run, mode="determinate", maximum=100)
        self.pb.pack(side="left", fill="x", expand=True)
        self.go = tk.Button(run, text="开始转换", command=self.start, bg=ACCENT,
                            fg="#08130d", relief="flat", font=("Microsoft YaHei UI", 10, "bold"),
                            padx=22, pady=6, activebackground="#54e0a1")
        self.go.pack(side="left", padx=(12, 0))

        # 日志
        self.log = tk.Text(self.root, height=7, bg="#0f1014", fg=SUB, relief="flat",
                           font=("Consolas", 9), insertbackground=FG)
        self.log.pack(fill="x", padx=16, pady=(4, 12))
        self._say("就绪。选文件 → 点『开始转换』。")

    # ---------------- 逻辑 ----------------
    def _say(self, msg):
        self.log.insert("end", msg + "\n")
        self.log.see("end")

    def add_files(self):
        paths = filedialog.askopenfilenames(
            title="选择音频文件",
            filetypes=[("音频", " ".join("*" + e for e in AUDIO_EXT)), ("全部", "*.*")])
        for p in paths:
            self.files.append(p)
            self._row(p)

    def add_dir(self):
        d = filedialog.askdirectory(title="选择包含音频的文件夹")
        if not d:
            return
        n = 0
        for f in sorted(os.listdir(d)):
            if f.lower().endswith(AUDIO_EXT):
                p = os.path.join(d, f)
                self.files.append(p)
                self._row(p)
                n += 1
        self._say("从 %s 添加了 %d 个文件" % (d, n))

    def _row(self, path):
        size = os.path.getsize(path) / 1024.0 / 1024.0
        self.tree.insert("", "end", values=(os.path.basename(path),
                                           "%.1f MB" % size, "转换后计算"))

    def clear(self):
        self.files.clear()
        for i in self.tree.get_children():
            self.tree.delete(i)
        self.pb["value"] = 0

    def pick_out(self):
        d = filedialog.askdirectory(title="输出目录")
        if d:
            self.outdir = d
            self.out_lbl.config(text=d)

    def start(self):
        if self.running:
            return
        if not self.files:
            messagebox.showinfo("提示", "先添加音频文件")
            return
        self.running = True
        self.go.config(state="disabled", text="转换中…")
        self.pb["value"] = 0
        rate = int(self.rate.get())
        ch = 2 if self.ch.get() == "立体声" else 1
        t = threading.Thread(target=self._work, args=(rate, ch), daemon=True)
        t.start()

    def _work(self, rate, ch):
        total = len(self.files)
        ok = 0
        for i, src in enumerate(self.files, 1):
            try:
                dst = os.path.join(self.outdir or os.path.dirname(src),
                                   os.path.splitext(os.path.basename(src))[0] + ".wav")
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                with open(src, "rb") as f:
                    raw = f.read()
                dec = miniaudio.decode(raw, output_format=miniaudio.SampleFormat.SIGNED16,
                                       nchannels=ch, sample_rate=rate)
                with wave.open(dst, "wb") as w:
                    w.setnchannels(ch)
                    w.setsampwidth(2)
                    w.setframerate(rate)
                    w.writeframes(dec.samples.tobytes() if hasattr(dec.samples, "tobytes")
                                  else bytes(dec.samples))
                secs = dec.num_frames / float(rate)
                kb = os.path.getsize(dst) / 1024.0
                self.q.put(("log", "✓ %s → %.1fs / %.0f KB" %
                            (os.path.basename(dst), secs, kb)))
                ok += 1
            except Exception as e:
                self.q.put(("log", "✗ %s：%s" % (os.path.basename(src), e)))
                traceback.print_exc()
            self.q.put(("progress", int(i * 100 / total)))
        self.q.put(("done", (ok, total)))

    def _poll(self):
        try:
            while True:
                kind, val = self.q.get_nowait()
                if kind == "log":
                    self._say(val)
                elif kind == "progress":
                    self.pb["value"] = val
                elif kind == "done":
                    ok, total = val
                    self.running = False
                    self.go.config(state="normal", text="开始转换")
                    self._say("完成：%d/%d 成功。拷到 SD 卡的 music 文件夹即可。" % (ok, total))
        except queue.Empty:
            pass
        self.root.after(100, self._poll)


if __name__ == "__main__":
    import sys
    root = tk.Tk()
    app = App(root)
    # 自测：`--selftest 文件.mp3` 自动添加并转换，8 秒后退出（用于验证链路，不影响正常使用）
    if len(sys.argv) > 2 and sys.argv[1] == "--selftest":
        app.files.append(sys.argv[2])
        app._row(sys.argv[2])
        app.outdir = os.path.dirname(sys.argv[2])
        app.after_test = True
        root.after(300, app.start)
        root.after(8000, root.destroy)
    root.mainloop()
