# -*- coding: utf-8 -*-
"""兼容旧文件名：真正实现在 audio_to_wav.py（支持 mp3 / flac / m4a / ogg / wav / aac / wma）。

保留这个文件只是为了让以前写下的 `python tools/mp3_to_wav.py ...` 还能跑。
"""
import os
import runpy

runpy.run_path(os.path.join(os.path.dirname(os.path.abspath(__file__)), "audio_to_wav.py"),
               run_name="__main__")
