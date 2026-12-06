# Project Prompt

## Purpose

`p4_desktop` 是 **ESP32-P4 桌面屏固件**：1024×600 MIPI DSI（EK79007），LVGL 9.6.0，
用一块板子做「摆在桌上的信息屏」（时间/天气/媒体/设置）。

界面**不是手写控件代码，而是由 AiDoGUI Designer 可视化画布生成 C**，再编进固件；
手写部分只保留 board 层（显示/触摸/背光）与网络层。

## Reading Priorities

1. `main/main.c` — 启动顺序、`aidogui_init()` 调用点、运行期补丁（★ 注释段）、后台任务
2. `components/board/board_display.c` — DSI/DPI 配置、fb 数量、背光 PWM；`board_touch.c` — GT911
3. `docs/HANDOFF.md` — 当前状态、已确认结论、待解决问题（**开工先读这个**）
4. `generated/ui_p4/aidogui_objects.h` — 控件句柄名（接数据时要用）
5. `tools/aidogui.py` — 改画布的唯一入口（22 个工具）
6. `docs/PROJECT_MAP.md` — 架构地图

## Runtime Facts

- 真实入口：`app_main()`（`main/main.c`），**不是** `app_main.c`
- 界面入口：**`aidogui_init()`**（生成代码，`generated/ui_p4/ui.c`）
- 主循环：`esp_lv_adapter` 内部任务跑 LVGL（不在我们代码里）；我们只加后台 FreeRTOS 任务
- 所有 LVGL 调用必须在 `esp_lv_adapter_lock()` 临界区内
- 屏：MIPI DSI 2 lane @1000Mbps，3 个 framebuffer，RGB565，1024×600
- 背光：5kHz LEDC（GPIO32）

## Important Distinctions

- **生成代码 vs 手写代码**
  - 生成：`generated/ui_p4/`（从 AiDoGUI 导出，**会被重新导出覆盖，不要手改**）
  - 手写：`components/board/`、`main/main.c`、`components/net/`
- **两套 UI 并存**
  - `generated/ui_p4/`（活的，由 `components/ui_gen` 编进固件）
  - `components/ui/`（手写 4 页 UI，**已不被调用**，`ui_start()` 没人调了）
- **两套 `ui.h` 曾撞名**：生成的已改名 `aidogui_ui.h`；新增生成文件时**必须再执行改名 + `sed` 替换**（见 `docs/HANDOFF.md` §同步步骤）
- **运行期补丁**：`main.c` 里 `aidogui_init()` 之后那段（★ 注释）是为了修生成代码的缺陷
  （screen 可滚动、led 重绘消失、表格高度不足）。**画布侧正式改好后应该删掉这些补丁。**
- **字库只含画布出现过的字**：运行时不能凭空加中文（会成方块）。
- **`sdkconfig.bak.ppa`** 是"开了 PPA 但编不过"的备份，当前 `sdkconfig` 是回退后的可用版本。

## 不要做的事

- ❌ 直接改 `generated/ui_p4/` 里的代码（下次导出覆盖）
- ❌ 在 `main.c` 里写新的中文文案（字库没有 → 方块）
- ❌ 用 `D:\p4_out` 之类的绝对路径做导出目录（报 EPERM）
- ❌ 把 `sample_project/.workbuddy/memory/` 当成这个项目的记忆（那是 S31 老项目）
