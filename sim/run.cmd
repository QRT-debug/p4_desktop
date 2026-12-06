@echo off
REM Run the LVGL PC simulator
setlocal
set PATH=C:\msys64\mingw64\bin;%PATH%
set SIMDIR=%~dp0
if not exist "%SIMDIR%build\p4_sim.exe" (
  echo [ERROR] p4_sim.exe not found, run build.cmd first
  exit /b 1
)
"%SIMDIR%build\p4_sim.exe"
