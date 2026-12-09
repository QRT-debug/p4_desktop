@echo off
chcp 65001 >nul
rem 用**系统 Python**（托管那个没有 tkinter），双击即可打开图形工具
start "" "C:\Users\Admin\AppData\Local\Programs\Python\Python313\pythonw.exe" "%~dp0audio_to_wav_gui.py"
