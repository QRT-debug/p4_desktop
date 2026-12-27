@echo off
cd /d "%~dp0"
if exist ".venv\Scripts\python.exe" (
    ".venv\Scripts\python.exe" pc_monitor.py %*
) else (
    python pc_monitor.py %*
)
