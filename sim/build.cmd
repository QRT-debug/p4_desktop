@echo off
REM Build the LVGL PC simulator (MinGW-w64 from MSYS2)
setlocal
set PATH=C:\msys64\mingw64\bin;%PATH%
set SIMDIR=%~dp0
cmake -S "%SIMDIR%." -B "%SIMDIR%build" -G Ninja -DCMAKE_BUILD_TYPE=Release ^
  -DCMAKE_C_COMPILER=C:/msys64/mingw64/bin/gcc.exe ^
  -DCMAKE_CXX_COMPILER=C:/msys64/mingw64/bin/g++.exe
if errorlevel 1 goto :fail
cmake --build "%SIMDIR%build" -j 8
if errorlevel 1 goto :fail
echo.
echo [OK] %SIMDIR%build\p4_sim.exe
goto :eof
:fail
echo.
echo [FAILED] build error
exit /b 1
