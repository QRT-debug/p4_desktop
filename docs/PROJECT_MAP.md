# Project Map

> 本文件描述**现状**。**目标分层架构（设计稿，未落地）**见 `docs/ARCHITECTURE.md`。

## Project Identity

- repository type: 嵌入式固件单仓（ESP-IDF 工程）+ PC 模拟器 + 可视化设计器产物
- primary language(s): C（固件）、Python（工具/截图）、CMake
- main runtime/platform: ESP32-P4（`target esp32p4`），1024×600 MIPI DSI 屏（EK79007），LVGL 9.6.0
- build system or IDE: ESP-IDF 6.1（`idf.py`）+ CMake/Ninja；PC 端 MSYS2 mingw64 + SDL2

## Startup Chain

1. `main/main.c` → `app_main()`
2. `components/board/board_display.c` → `board_display_init()`（DSI 总线 → DBI → DPI 面板 → 3 个 fb）
3. `components/board/board_touch.c` → `board_touch_init()`（GT911）
4. `board_lvgl_start()`（esp_lv_adapter 起 LVGL 任务与渲染）
5. `board_backlight_on()`
6. **`aidogui_init()`** ← AiDoGUI 导出的界面（`generated/ui_p4/ui.c`）
7. `net_wifi_start()` + 三个后台任务：`net_status_task` / `clock_task` / `touch_probe_task`(+`fps_task`)

## Active Communication Chains

- **界面生成链**：AiDoGUI 工程 `D:\Tools\AiDoGUIDesigner\Projects\p4\p4.aid`
  → `project_export(format="c")` → `D:\Tools\AiDoGUIDesigner\Projects\p4\export\` (35 文件)
  → 同步到 `generated/ui_p4/`（改 `ui.h`→`aidogui_ui.h`）→ 组件 `components/ui_gen`（GLOB 源码）→ 固件
- **显示链**：LVGL 渲染 → PSRAM framebuffer（3 个）→ DSI 2 lane @1000Mbps → EK79007
- **触摸链**：GT911 (I2C) → `esp_lv_adapter` 注册 → LVGL indev → `main.c` 的 `touch_probe_task` 打印坐标
- **网络链**：`net_wifi_start`（IDF 6.1 内置 remote，P4+C6）→ `net_wifi_state()` → 顶栏；首次拿到 IP 启 SNTP

## Core Business Objects

- `aidogui_ui`（`generated/ui_p4/aidogui_objects.h`）：生成的控件句柄总表，通过 `aidogui_ui.screen1.xxx` 访问
- `s_panel` / `s_io` / `s_disp`（`board_display.c`）：LCD 面板、DBI IO、adapter display 句柄
- `net_wifi_state_t` / `net_wifi_get_info()`：WiFi 状态与 IP/RSSI

## Currently Enabled vs Present In Tree

**激活的**：
- `generated/ui_p4/`（AiDoGUI 导出）+ `components/ui_gen`（把它编进固件）
- `components/board/*`（自建 board 层，取代微雪 BSP）
- `components/net/*`、`components/ui_fonts/*`（若仍被引用）

**在树里但已不被调用**：
- 手写的 4 页 UI（`ui_start()` / `ui_set_status()` / `ui_set_clock()`）已于 2026-12-07 从 `components/`
  移到 **`legacy/ui/`**（不在 components 下 ⇒ ESP-IDF 不编译它）。`main.c` 早已改为调用 `aidogui_init()`。
- `components/ui_fonts/`：固件里已无人引用（只有 PC 模拟器 `p4_sim` 用），实际不进固件。

**注意**：`components/ui/include/ui.h` 与生成的界面头文件**曾经撞名**，现已通过改名（`aidogui_ui.h`）隔离。

## Tools

| 工具 | 用途 |
|---|---|
| `tools/aidogui.py` | 通过 stdio MCP 桥操作 AiDoGUI（22 个工具） |
| `sim/shot.py` | 截取模拟器窗口（PrintWindow，不抢焦点） |
| `sim/` + `p4_sim_gen` 目标 | 用同一份 LVGL 9.6 编译并运行生成的 UI |
| `tools/touch_probe.py` | 零扰动抓串口，筛 touch 相关日志 |

## Hardware Facts

- DSI: 2 lane × 1000 Mbps，`DPI_BUFFER_NUMS=3`（TRIPLE_PARTIAL 强制），RGB565
- 背光：LEDC 10bit @ **5kHz**，GPIO32
- 串口：**COM7 = USB-Serial-JTAG**（`VID_303A&PID_1001`，2026-12-07 WMI 实查；**不是 CH343P**）。
  H1 的 CH343P 未插时不枚举，插上会占用另一个端口号（历史为 COM6）。烧录 `idf.py -p COM7 -b 1500000 flash`
