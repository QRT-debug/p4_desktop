#!/bin/bash
set -e
cd /c/Users/Admin/Desktop/p4_desktop
GCC=/c/msys64/mingw64/bin/gcc.exe
INC="-IC:/Users/Admin/Desktop/p4_desktop/sim/shim \
-IC:/Users/Admin/Desktop/p4_desktop/components/player/include \
-IC:/Users/Admin/Desktop/p4_desktop/components/spectrum/include \
-isystem C:/Users/Admin/Desktop/p4_desktop/managed_components/lvgl__lvgl \
-isystem C:/Users/Admin/Desktop/p4_desktop/managed_components/lvgl__lvgl/include"
DEFS='-DP4_SIM=1 -DLV_KCONFIG_IGNORE -DLV_CONF_PATH="C:/Users/Admin/Desktop/p4_desktop/sim/lv_conf.h"'

$GCC -O2 $DEFS $INC -c sim/main_spectrum.c -o /tmp/ms.o
$GCC -O2 $DEFS $INC -c components/player/spectrum_page.c -o /tmp/sp.o
$GCC -O2 $DEFS $INC -c components/spectrum/spectrum_gen.c -o /tmp/sg.o
$GCC /tmp/ms.o /tmp/sp.o /tmp/sg.o -o sim/build/spec_sim.exe \
     -Lsim/build/lvgl -llvgl -LC:/msys64/mingw64/lib -lmingw32 -lSDL2main -lSDL2 -lm
echo BUILD_OK
