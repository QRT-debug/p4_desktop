# MEMORY_DETAIL — 2026-12-07 精简前的完整记忆归档

> 本文件是 MEMORY.md 在 2026-12-07 01:30 精简前的**全文归档**（33906 字节）。
> 需要历史细节（方向参数试错过程、WiFi 踩坑全过程、模拟器 CMake 细节、亚克力尺寸推导等）来这里查。
> 日常开工先读 MEMORY.md（已按读取优先级重排）。

---

# P4 桌面屏项目 · 工程约定

> **★ 交接文档**：`docs/HANDOFF_2026-12-07.md`（今晚打通 AiDoGUI 链路后的完整交接：坑、验证、明天顺序）
> ★ **记忆位置**：本文件属于 P4 工程；`sample_project/.workbuddy/memory/` 是 S31 老项目，别混。


## 目录铁律（2026-12-06 用户明确）

- **本工程 = `C:\Users\Admin\Desktop\p4_desktop`**（`project(p4_desktop)`，target `esp32p4`）
- **一律用这个，不要再碰 `esp32-p4-panel`** —— 那是 `project(deskpanel)`，驱动 **JD9366**（10 寸屏）的旧工程，
  里面有 29 次烧录记录和大量代码，但**不是 7B 的工程**
- **S31 项目在 `sample_project`**（target `esp32s31`），两边绝不混：文件、工具、记忆各归各

## 硬件

- 微雪 **7B**（SKU 32510）：ESP32-P4NRW32 + **32MB Flash** + 32MB PSRAM
- 屏 **EK79007** 1024×600，触摸 **GT911**
- 烧录/日志口：
  - **H1 = CH343P**（Windows 上 COM6，名字含 `USB-Enhanced-SERIAL CH343`）
  - **H2 = P4 USB-Serial-JTAG**（COM7，VID `303A` PID `1001`，名字 `USB 串行设备`）
  - USB-A = Host，只出不进

## ~~屏幕驱动方式（微雪 BSP）~~ —— **已废弃，见下方「自建 board 层」（2026-12-06 晚）**

> ⚠️ 下面这一段是**历史记录**：当时用微雪 BSP 3.0.1 点屏成功。
> 后来为了摆脱 `lvgl ~9.5.0` 的版本锁定，已改为 `components/board/` 自建层，
> 并且 LVGL 升到 **9.6.0**。**新代码请按「自建 board 层」那一节写，别再用 `bsp_display_*`。**
> 保留下方内容只为参考「方向参数是怎么试出来的」。

**用微雪官方 BSP 组件，不要手写 EK79007 初始化序列。**

`main/idf_component.yml`：
```yaml
dependencies:
  idf: ">=5.4"
  waveshare/esp32_p4_wifi6_touch_lcd_7b:
    version: "==3.0.1"
  lvgl/lvgl:
    version: "==9.5.0"      # BSP 的 esp_lvgl_adapter 要求 9.5，别升 9.6
    public: true
```

API（头文件 `bsp/esp-bsp.h`、`bsp/display.h`）：
```c
bsp_display_cfg_t cfg = {
    .lv_adapter_cfg  = ESP_LV_ADAPTER_DEFAULT_CONFIG(),
    .rotation        = ESP_LV_ADAPTER_ROTATE_180,      /* ★ 必须 180，见下 */
    .tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_TRIPLE_PARTIAL,
    .touch_flags = { .swap_xy = 0, .mirror_x = 0, .mirror_y = 0 },  /* ★ 实测值，见下 */
};
bsp_display_start_with_config(&cfg);   // 失败返回 NULL
bsp_display_backlight_on();
```

### ★ 方向参数是实测出来的，别照抄例程（2026-12-06 踩过）

| 参数 | 微雪例程 08 | BSP 默认 | **实测正确** |
|---|---|---|---|
| `rotation` | `ROTATE_0` ❌ 文字上下倒置 | **`ROTATE_180`** ✅ | **180** |
| `touch_flags.mirror_x` | 1 ❌ | 1 | **0** |
| `touch_flags.mirror_y` | 1 ❌ | 1 | **0** |

**判断依据**：`bsp_display_start()`（无参版）内部用的是 `ROTATE_180` + mirror 1/1 —— **rotation 它对、mirror 它也不对**。
例程 08 的 `ROTATE_0` 是错的（或只适用别的批次）。
**踩坑过程**：ROTATE_0 → 文字倒；改 180 → 文字正但触摸左右反；mirror_x 改 0 → 左右正但上下反；mirror_y 改 0 → 全对。
所以正确组合是：**rotation=180, swap_xy=0, mirror_x=0, mirror_y=0**。

- 自动拉下来的组件：`espressif__esp_lcd_ek79007` 2.0.2、`espressif__esp_lcd_touch_gt911`、
  `espressif__esp_lvgl_adapter`、`lvgl__lvgl` 9.5.0
- `main/CMakeLists.txt` **不用改 REQUIRES**，组件管理器会自动挂依赖

## ★★ WiFi（P4 + C6）：IDF 6.1 内置 remote，别外挂组件（2026-12-06 实测踩坑）

**结论：只依赖 `espressif/esp_hosted`，绝对不要加 `espressif/esp_wifi_remote`。**

| 事实 | 依据 |
|---|---|
| IDF 6.1 **自带** `components/esp_wifi/remote/` | 目录存在，含 `Kconfig.remote` |
| `CONFIG_ESP_WIFI_REMOTE_IN_IDF` | `bool, default y` |
| `CONFIG_ESP_WIFI_REMOTE_ENABLED` | `bool, default y if !ESP_HOST_WIFI_ENABLED` |
| `CONFIG_ESP_WIFI_REMOTE_LIBRARY` | 默认 `..._HOSTED` |

**踩坑现象**（外挂 `esp_wifi_remote 1.2.5`，微雪例程那样写）：
```
error: unknown type name 'nan_vendor_ie_t'
error: unknown type name 'wifi_nan_discovery_security_params_t'
error: 'ESP_WIFI_NAN_NDP_PMK_LEN' undeclared
```
外加 Kconfig 里 `WIFI_RMT_TASK_CORE_ID` / `ESP_WIFI_REMOTE_LIBRARY` **multiple definitions**。
根因：外部组件的旧头（含 `include/injected/`）覆盖了 IDF 6.1 的新 `esp_wifi_types_generic.h`，
而 IDF 6.1 的 `esp_private/wifi.h` 已经用上新 NAN 类型。**微雪那条 1.2.5 是给 IDF 6.0 及更早的。**

**IDF 6 还必须给 esp_hosted 补 SDMMC 依赖**（照抄微雪 05_wifistation 的 main/CMakeLists.txt）：
```cmake
idf_component_get_property(_hosted_lib espressif__esp_hosted COMPONENT_LIB)
idf_component_get_property(_sdmmc_lib  esp_driver_sdmmc    COMPONENT_LIB)
target_link_libraries(${_hosted_lib} PRIVATE ${_sdmmc_lib})
```
（esp_hosted 1.4.x 依赖 IDF 5 伞形 driver 的传递 include，IDF 6 拆了组件）

### 7B 上 esp_hosted 默认配置**正好匹配**（已对照原理图核对，别改）

| 项 | 值 | 核对结果 |
|---|---|---|
| 接口 | `ESP_HOSTED_SDIO_HOST_INTERFACE`，4-bit | ✅ |
| CMD / CLK | **19 / 18** | ✅ 与原理图一致 |
| D0–D3 | **14 / 15 / 16 / 17** | ✅ 与原理图一致（那排 51K 上拉就是它） |
| **RESET_SLAVE** | **GPIO54** | ✅ 原理图 `GPIO54 --R31 0R-- C6_CHIP_PU` |
| 从机目标 | `esp32c6` | ✅ |
| SDIO 时钟 | 40MHz | ✅ |

### 组件结构

```
components/net/
├── include/net_wifi.h   # 状态枚举 + start/state/get_info/state_text
└── net_wifi.c           # NVS + netif + event + esp_wifi；start 非阻塞（内部任务）
```
- 对外仍是**标准 `esp_wifi` API**（remote 透明转发），代码里看不到 esp_hosted
- 密码走 **Kconfig**（`main/Kconfig.projbuild` → `CONFIG_APP_WIFI_SSID` / `_PASSWORD`）
  ⇒ 不进 git（sdkconfig 已被 .gitignore 排除）
- `wifi_config_t.sta.ssid` 是 `uint8_t[32]` **不含 NUL** ⇒ 用 `memcpy`（`-Werror` 下
  strlcpy/strncpy 会报 truncation）
- main 里 `net_status_task` 每秒查状态，**变化时才**在锁内 `ui_set_status()`

### ★ WiFi 实测通过（2026-12-06 20:36）

```
2.11  transport: Received INIT event from ESP32 peripheral   ← C6 握手
2.15  transport: Slave chip Id[12]
3.19  net.wifi: STA started, connecting...
7.58  net.wifi: got ip: 192.168.1.12
7.61  net.wifi: ap rssi = -46 dBm
7.87  topbar: WiFi 已连接  192.168.1.12  -46 dBm
```
**一次成功，7.5 秒拿 IP，RSSI −46dBm。** 说明 SDIO 链路 + C6 从机固件 + esp_hosted 全部正常，
**不需要重烧 C6 固件**。

两个顺手修掉的观感问题：
1. UI 顶栏标题原来写死"P4 桌面屏 · PC 模拟器" → **板子上不该出现"PC 模拟器"**，已改中性"P4 桌面屏"
2. 上电先闪一下"WiFi 未配置" → `net_wifi_start()` 建好任务后**立即 `state_set(CONNECTING)`**，
   现在 0.87s 就显示"连接中..."
3. `ui_set_status(NULL)` 的默认文案由"1024x600 · RGB565 · LVGL 9.6.0"改为**空字符串**
   （那是模拟器信息，不该上板）

### ★ NTP 校时实测通过（2026-12-06 20:43）

```
7.52  got ip: 192.168.1.12
7.86  net.time: SNTP started (ntp.aliyun.com / cn.pool.ntp.org)
10.13 net.time: SNTP synced: 2026-12-06 20:43:59
10.84 app: clock: 20:44
```
**开机 → 时间准确：10.8 秒。**

实现要点：
- 组件：`components/net/net_time.{h,c}`，依赖 `lwip`（`esp_sntp.h` 在 lwip 组件里）
- 启动时机：**拿到 IP 之后**（main 的 `net_status_task` 首次见到 CONNECTED 时调 `net_time_start()`）
- API 用 `esp_sntp_*` 系列：`setoperatingmode(POLL)` / `setservername` / `esp_sntp_set_time_sync_notification_cb` / `esp_sntp_init`
- 服务器：`ntp.aliyun.com` + `cn.pool.ntp.org`（国内快）

### ★★ 时区写成 `"CST-8"`，不是 `"CST+8"`（POSIX 语义反直觉）
`setenv("TZ", "CST-8", 1)` 表示 **本地 = UTC+8**。
写 `CST+8` 会变成 UTC−8（美洲时间）。这是经典坑。

### 顶栏结构（三段）
`P4 桌面屏`（左） | `HH:MM`（中，`ui_set_clock`） | `WiFi 已连接 IP RSSI`（右，`ui_set_status`）
- UI 侧只管显示，**不自己取时间**；板子由 `clock_task` 每秒查、分钟变化才重绘

### 模拟器也要有时钟（否则设计时钟页看不到效果）
`sim/main.c` 里 `lv_timer_create(sim_clock_cb, 1000, NULL)` 用 **PC 本地时间**喂 `ui_set_clock()`。
- ★ **MinGW 没有 `localtime_r`**（POSIX 扩展），会报 implicit declaration
  → 用 `localtime()` + 判空（LVGL 单线程，安全）

### 待做
- **界面骨架**（状态栏 / 主内容区 / 底部导航）—— 网络与时间已就绪，可以搭真实产品结构
- 天气数据（需要 API key）
- 屏保时钟（需要大字号数字字库，S31 项目里有 `ui_font_digit_96` 可搬）
- 触摸日志重复 5–6 次同一坐标（PRESSED + PRESSING 都注册），可优化

## ★ UI 层已共享（2026-12-06，`components/ui/`）

```
components/ui/
├── include/ui.h     # void ui_start(void); void ui_set_status(const char*);
└── ui_main.c        # 全部界面代码（顶栏 / 两栏卡片 / 底栏），自适应分辨率
```

- **板子**：`main/main.c` 里 `if (ui_lock()) { ui_start(); ui_unlock(); }`
- **PC**：`sim/main.c` 里直接 `ui_start()`（无线程锁概念）
- **组件只用 LVGL**，不 include board / ESP-IDF / SDL ⇒ 才能两边编译
- **锁的约定：ui_* 内部不加锁，调用方负责**（板子必须包在 `esp_lv_adapter_lock()` 里）
- 布局用 `lv_display_get_horizontal_resolution()` 动态算，不写死坐标（为将来更大屏留余地）
- 依赖：`ui` 组件 `REQUIRES lvgl ui_fonts`；`main` 的 REQUIRES 要加 `ui`

**工作流（这是引入模拟器的全部意义）**：
```
改 components/ui/ui_main.c
  → sim\build.cmd + sim\run.cmd（看效果，秒级迭代）
  → idf.py -p COM7 flash（确认硬件一致）
```

### ★ 字库里没有 `°`（U+00B0）——2026-12-06 截图发现
字库 `--range` 只含：`0x20-0x7E`（ASCII）、GB2312 一级汉字、`0xB7`(·)、`0x300C/0x300D`(「」)、`0xFF5C`(｜)。
所以 **`°` 渲染成方块**，用 `℃`（GB2312 内有）或写"26 度"。
**以后加任何特殊符号（★ ± @ 等）都要先确认在字库里**，最好在模拟器里先看一眼。

## ★ 截屏：`sim/shot.py`（2026-12-06 解决）

本机 **PowerShell `Add-Type` 被安全策略拦截**、**python 没有 Pillow**，所以自己写：
- Python 标准库 **ctypes 调 Win32 GDI**（BitBlt + GetDIBits）+ **自己编码 PNG**（zlib）
- 用法：
  ```
  python sim/shot.py --list                       # 列可见窗口
  python sim/shot.py --window p4_desktop -o sim/shot.png   # 截指定窗口
  python sim/shot.py                              # 全屏
  ```
- **截图默认用 `PrintWindow`（PW_RENDERFULLCONTENT=2）：不置顶、不抢焦点、零打扰**（2026-12-06 改）
  - 本机对 SDL 窗口实测有效（`via PrintWindow`），抓到的是完整界面
  - 只有 PrintWindow 返回全黑（抽样非零字节 < 2%）才回退到"临时置顶 + BitBlt"，
    并且**截完把前台还给截图前那个窗口**（失败再 `HWND_BOTTOM` 压底，或 `--minimize` 最小化）
  - ★ 教训：之前写的版本截完只取消 TOPMOST、不还前台，窗口就一直挡在用户屏幕上（用户反馈）
- 必须设 `SetProcessDpiAwareness(2)`，否则 2560x1440（150% 缩放）下窗口矩形错位
- 64 位下要给 `SetWindowPos` 等设 `argtypes`，否则 `HWND_TOPMOST = -1` 会被截断
- 全屏 BMP 14.7MB 会超出 ViewImage 限制；**只截窗口 + PNG** 后约 40KB

## ★ PC 模拟器（2026-12-06 完成，`sim/`）

**目的**：在电脑上调界面，再烧板子。**与板子共用同一份 LVGL 源码 + 同一份中文字库**，
所以 PC 上看到的排版 / 中文 / 颜色 ≈ 板子上的样子（剩下的差异只有屏幕硬件色域/背光）。

```
sim/
├── CMakeLists.txt   # LVGL 走 add_subdirectory（指向 ../managed_components/lvgl__lvgl）
│                    # 字库直接编 ../components/ui_fonts/src/*.c（5 份）
├── lv_conf.h        # 由 lvgl/lv_conf_template.h 生成后改 5 处
├── main.c           # SDL 窗口 1024x600 + 交互页面
├── build.cmd        # 双击编译
└── run.cmd          # 双击运行
```

**工具链（本机已具备，不用装）**：
- `C:\msys64\mingw64` gcc **16.2.0**（MSYS2）
- SDL2 **2.32.10**（`mingw-w64-x86_64-SDL2`，自带 CMake config）
- CMake **4.4.2** + Ninja（PATH 里已有）
- **没有 MSVC**（vswhere 找不到）→ 只能走 MinGW

**`lv_conf.h` 相对模板只改 5 处**（其余保持模板默认）：
| 项 | 值 | 原因 |
|---|---|---|
| 首行 `#if 0` | **`#if 1`** | 模板默认关内容 |
| `LV_MEM_SIZE` | **8MB** | 三缓冲 1024x600x2x2 ≈ 2.4~3.6MB |
| `LV_DEF_REFR_PERIOD` | **15** | 对齐 60Hz，与板子一致 |
| `LV_USE_LOG` | **1** | 看日志 |
| `LV_USE_SDL` | **1** | SDL 驱动 |
- 颜色格式不用改：9.6 的 `LV_COLOR_FORMAT_DEFAULT` 默认就是 **RGB565**，与板子一致

**关键 CMake 点**：
- LVGL 用变量 **`LV_BUILD_CONF_PATH`**（不是 `LV_CONF_PATH`）指定 lv_conf.h 绝对路径
- LVGL 的 SDL 驱动内部是 `#include "SDL2/SDL.h"` → 必须给 `lvgl` target 加
  `target_include_directories(lvgl PUBLIC "${MSYS2_MINGW_ROOT}/include")`
- 链接顺序：`lvgl` + `SDL2::SDL2main` + `SDL2::SDL2`（Windows 下不链接 SDL2main 会缺 `SDL_main`）
- 编译后自动把 `SDL2.dll` 复制到 exe 旁边（否则运行报找不到 DLL）

**命令**（也可直接双击 `build.cmd` / `run.cmd`）：
```powershell
$env:PATH = "C:\msys64\mingw64\bin;" + $env:PATH
cmake -S sim -B sim/build -G Ninja -DCMAKE_BUILD_TYPE=Release `
      -DCMAKE_C_COMPILER=C:/msys64/mingw64/bin/gcc.exe `
      -DCMAKE_CXX_COMPILER=C:/msys64/mingw64/bin/g++.exe
cmake --build sim/build -j 8
sim\build\p4_sim.exe
```
- 首次编译 **972 个目标**（含 LVGL ThorVG / demos / examples 静态库），约 1 分钟；增量很快

### ★ 本机两个"工具受限"（踩过）
- **PowerShell `Add-Type` 被安全策略拦截**（"compiles and loads .NET code at runtime"）→ 不能用来截屏
- 系统 python **没有 PIL**（`ModuleNotFoundError: PIL`）→ 也不能截屏
⇒ **模拟器效果只能人工看窗口**，我不能自动截图验证。别反复试这两种截图方式。

### 待做
- 板子屏上的实际观感待确认（与模拟器截图对照色差）
- 触摸日志会重复 5–6 次同一坐标（PRESSED + PRESSING 都注册），不影响功能，可优化
- 做频谱/动画时再测真实性能（见上"perf monitor 不可信"）

## ★ flash mode：header 写 DIO 是正常的，别去改（2026-12-06 误判过）

**现象**：`build/*.bin` 的 header 第 3 字节 = `0x02 (DIO)`，`idf.py build` 提示 `--flash-mode dio`。

**真相（IDF 6.1 源码 `esptool_py/Kconfig.projbuild:79`）**：
```kconfig
config ESPTOOLPY_FLASHMODE
    string
    default "dio" if ESPTOOLPY_FLASHMODE_QIO      # ← QIO 也返回 "dio"
    # 注释原文：The 1st and 2nd bootloader doesn't support opi mode ...
    #          In ROM the flash mode information get from efuse,
    #          so don't care this dout choice.
```
⇒ **IDF 故意这么写**（一级 bootloader 不支持 opi，ROM 从 efuse 读模式，不看该字段）。
⇒ 手动改 `CONFIG_ESPTOOLPY_FLASHMODE="qio"` 会在下次 cmake 时被**重算回 "dio"**。

**真正决定运行模式的是 `CONFIG_ESPTOOLPY_FLASHMODE_VAL`**：
`1=QIO / 2=QOUT / 3=DIO / 4=DOUT / 5=OPI`。本项目 `VAL=1`，**已经是 QIO**。
写 `CONFIG_ESPTOOLPY_FLASHMODE_QIO=y` 就会带出 `VAL=1`，**不需要额外操作**。

**教训**：判断 flash 模式要看 `ESPTOOLPY_FLASHMODE_VAL`，或看启动日志里 bootloader 打印的 `SPI Mode : QIO`；
**不要拿 bin header 的 spi_mode 字节当证据**。

## ★ 自建 board 层（2026-12-06 完成，已取代微雪 BSP）

`components/board/`（3 文件，约 250 行），**不再依赖 `waveshare/esp32_p4_wifi6_touch_lcd_7b`**，
换来 LVGL 版本自由（`esp_lvgl_adapter` 只要求 `>=8,<10`）。

```
components/board/
├── include/board.h     # 引脚/方向常量 + API
├── board_display.c     # 背光 PWM + LDO + DSI + EK79007 + adapter 注册
└── board_touch.c       # I2C1 + GT911 + indev 注册
```
调用顺序：`board_display_init()` → `board_touch_init()` → `board_lvgl_start()` → `board_backlight_on()`

### ★★ 两个必须记住的坑

1. **`DPI_BUFFER_NUMS` 必须 = 3，不是 2。** adapter 的 `TRIPLE_PARTIAL` 强制要 3 个 fb；
   写 2 会先报 `invalid frame buffer number` / `required=3`，随后 assert 崩在 `heap_caps_get_allocated_size`。
   BSP Kconfig 默认就是 3（`default 3, range 1 3`）——我凭记忆写 2，崩了一次。
2. **LEDC `output_invert = 1`**：本板背光反相驱动，照抄 BSP，别推理。
   通道 1 / timer 1 / 10bit / 5kHz / duty_max 1023。

### 其他关键值（全来自 BSP 实测，别改）

- **I2C 用 `I2C_NUM_1`**（不是 0）：SCL=8 SDA=7，400kHz，`enable_internal_pullup=true`
- GT911 @ **0x5D**（备用 0x14），rst/int 均 `GPIO_NUM_NC`（靠屏复位上电）
- DSI：2 lane / 1000Mbps / PHY LDO **ch3 @2500mV** / DPI 52MHz
- video timing 由 `EK79007_1024_600_PANEL_60HZ_CONFIG_CF(LCD_COLOR_FMT_RGB565)` 内置
- `esp_lv_adapter_lock(timeout_ms)` 返回 **esp_err_t**（不是 bool）
- 组件依赖写 `esp_driver_ledc` / `esp_driver_i2c` / `esp_driver_gpio`，
  **不能只写 `driver`**（IDF 6 拆分了驱动组件）

固件 742KB（比用 BSP 时小 3KB），app 分区占 18%。

### LVGL 已升到 9.6.0（2026-12-06，编译+运行均通过）

- `main/idf_component.yml`: `lvgl/lvgl: 9.6.0`（v9 收官稳定性版本）
- **唯一需要改的代码**：`main/CMakeLists.txt` 里**只对 `esp_lvgl_adapter`** 加 `-Wno-error=cpp`
  - 原因：9.6 把公共头从 `src/` 迁到 `include/lvgl/`，adapter 0.6 仍 include 旧路径 → `#warning`
  - IDF 默认 `-Werror` 把它当错误；只放行该组件，不关全局
- 固件 1.32MB（比 9.5 大 20KB），app 分区占 33%
- 已验证：中文、触摸、显示、`TRIPLE_PARTIAL` tearing 控制全部正常

### ★★ perf monitor 的 CPU% 不可信（2026-12-06 自相矛盾被用户抓住）

`LV_USE_PERF_MONITOR` 显示的是"**LVGL 渲染时间占帧周期比例**"，而且它每帧改自己的数字文本
→ 产生脏区 → 持续重绘 → **静态界面也会显示 100% CPU**，是自举假象。
**不能拿它判断性能好坏，也不能用它对比两个版本。**（我曾说它是假象，下一轮又拿它当判据，矛盾）

**正确测法**：
- 关掉 `CONFIG_LV_USE_PERF_MONITOR`，用 `vTaskGetRunTimeStats()` 看 idle 占比
- 或在**真实动画场景**（频谱/粒子）测每帧间隔
- 或跑 `lv_demo_benchmark` 官方标准场景

**9.6 的 66% 提升只在"旋转 + ARGB 混合"场景体现**（官方原文），静态标签页看不出来，属正常。

### 待做

- 触摸日志会重复 5–6 次同一坐标（PRESSED + PRESSING 都注册），不影响功能，可优化
- 做频谱/动画时再测真实性能（见上"perf monitor 不可信"）

## sdkconfig 的正确改法（重要）

**`sdkconfig` 是生成物，改配置要改 `sdkconfig.defaults`，然后删 `sdkconfig` 重新生成。**
直接在 `sdkconfig` 里手写 `CONFIG_SPIRAM=y` 而不开子项会不生效（子项在父项开启后才出现在 Kconfig 里）。

`sdkconfig.defaults` 已按微雪 08 例程写好，关键项：
`CONFIG_SPIRAM=y` + `SPIRAM_SPEED_200M` + `SPIRAM_XIP_FROM_PSRAM` +
`CACHE_L2_CACHE_256KB` + `CACHE_L2_CACHE_LINE_128B` + 自定义分区表 + LVGL 565/15ms。
**PSRAM 不开会直接崩**（LVGL 三缓冲 3.6MB 无处安放）。

## 当前状态（2026-12-06 18:52）

- **屏已点亮**：`main.c` = BSP 初始化 → 三色自检（红/绿/蓝各 700ms）→ 触摸画板（白底 + 红点 + 坐标）
- 编译 745KB，**app 分区占 18%，余 82%**
- 运行验证：`alive, free heap = 28800 KB`（**进入 while 说明 display init 成功**——失败会 return）
- **flash size 已从 2MB 改为 32MB**
- **自定义分区表 = 方案 C（双 OTA 6MB）**，2026-12-06 20:05 改定，回读 0x8000 = SAME：

  | 分区 | 偏移 | 大小 | 用途 |
  |---|---|---|---|
  | nvs | 0x9000 | 24K | 配置（位置不变，不丢数据） |
  | **otadata** | 0xf000 | 8K | 记录从哪个 ota 启动 |
  | phy_init | 0x11000 | 4K | RF 校准（P4 无射频，永久闲置） |
  | **ota_0** | 0x20000 | **6MB** | 当前运行 |
  | **ota_1** | 0x620000 | **6MB** | 升级目标 |
  | spiffs | 0xc20000 | 8MB | 壁纸/图标/提示音 |
  | fatfs | 0x1420000 | 11.8MB | 备用（音乐请放 TF 卡，别写片内 flash） |
  | coredump | 0x1FF0000 | 64K | 崩溃现场 |

  **为什么是 6MB 而不是 4MB**：多档中文全量字库很占空间——18px 全量 670KB，
  再加 28px 全量约 +1.6MB、24px 全量约 +1.1MB，4MB 会顶到天花板。
  OTA 要求**固件 ≤ 单分区容量**，所以留余量。
  **代价**：fatfs 从 21.9MB 缩到 11.8MB——无所谓，音乐该放 SD 卡。
- **日志在 COM7 就能看**：IDF 6.1 默认 `CONFIG_ESP_CONSOLE_SECONDARY_USB_SERIAL_JTAG=y`，
  主 console 仍挂 UART0，但**次级 console 让 USB-JTAG 也输出** —— 不用改配置，H1 也不必插
- 出厂 **ESP-Brookesia 固件已被覆盖**，可从微雪 GitHub `firmware/` 或例程 `11_esp_brookesia_phone` 恢复

## 环境

- IDF：`D:\esp\.espressif\v6.1\esp-idf`（v6.1）
- Python venv：`C:\Espressif\tools\python\v6.1\venv`
- **Git Bash 不能跑 `export.sh`**（IDF 不支持 MSYS）→ 要 build 用 **PowerShell** 或 VS Code 扩展
- 直接烧录可绕过 IDF：`esptool`（v5.7.0）在 venv 里，能烧 `build/` 里的 bin

### ★ 增量烧录的两个"假警报"（2026-12-06 改分区表时遇到）

1. **`NOTE: Verification failed after fast reflash ... Reflashing the whole image`**
   esptool 会先做差分烧录（只写变化的 4KB 块），校验不过就自动全量重烧。
   **看到这句不必惊慌**，只要后面出现 `Hash of data verified` 就是成功的。
2. **改小固件后，回读尾部对比会 DIFF**
   旧固件更长，缩短后 `旧尾部之后` 残留旧数据，导致"多读出来的部分"对不上。
   **正确比法：只比固件有效长度内的字节**（`flash尾部[:固件剩余长度]`）。
   我第一次直接拿 0x1000 全长比，误判成"没烧进去"。
3. 改分区表后 `idf.py flash` 会自动烧 `ota_data_initial.bin` 到 otadata（把 active 指向 ota_0），
   **不用手动擦 otadata**。

## 工具

- `tools/watch_serial.py` —— 零扰动串口监听（`DTR/RTS` 在 `open()` 前拉低，不复位设备）

## 亚克力底板（2026-12-06 定案，出图完成）

- ★★★ **工程归属（2026-12-06 被用户当场指出，别再搞错）**：
  - **活跃工程 = `Desktop/p4_desktop`**（有 `.git`、有 commit、build 时间最新）—— UI/NTP/sim 全在这里；
  - **`Desktop/esp32-p4-panel` = 旧工程**（**无 git**，`build/` 停在 12-03，只剩一堆 flash*.log / nb*.log）；
  - `Desktop/sample_project` = 另一个老工程（JD9366/osptek/spk 那个屏）。
  - ⇒ **判断依据看 `.git` 是否存在 + 最近 build 时间**，别看"哪个目录里参考资料多"（esp32-p4-panel 里 7B 资料最多，最容易误判成它）。
- 硬件图纸落点：**`p4_desktop/hardware/acrylic/`**（`make_dxf.py` / `make_drawing.py` 已改为按 `__file__` 定位输出，不再硬编码绝对路径）。
- **尺寸来源 = 微雪官方产品尺寸图**：`p4_desktop/hardware/acrylic/ref/ESP32-P4-WIFI6-Touch-LCD-7B-details-size.jpg`。
  取图方法：`docs.waveshare.net` 页面的「产品尺寸」章节是图片，WebFetch 的 markdown 会丢图 ⇒
  **curl 原始 HTML 后 grep `<img src=`** 拿到 `/w/upload/c/c9/...jpg`，**必须取原图**（600px 缩略图标注数字糊到读不出）。
- **实测/一手数据**：
  - PCB **164.00 × 97.00**
  - **孔心距 156.00 × 89.00**（图上 156/89 的引线正穿四个孔心，164/97 的落在板边 ⇒ 孔心距四边各 **4.00mm**）
  - 屏玻璃 **164.28 × 99.17**，可视区 154.58 × 86.42，边距 3.06/6.65/4.02/8.73
  - 像素独立复核：156.9 × 89.7、距边 3.5（JPEG 0.26mm/px 量化误差内）⇒ 与官方标注一致，**不需要再拿卡尺量板子**
- 交付：`hardware/acrylic/acrylic_base_175x110.dxf`（AC1009/R12、`$INSUNITS=4`、层 `OUTLINE`+`HOLES`）
  + 同尺寸 PNG 加工图；ezdxf 回读校验：4 圆 r=1.5 圆心精确、外轮廓周长 564.85mm = 理论值
- 底板参数：**175 × 110**（PCB 每边 +5.5，也 ≥ 屏每边 +5.3）、四角 R3、**4 × φ3.0 通孔**、孔距 156 × 89、孔心距外形边 9.50/10.50
- ★★★ **紧固件最终定稿（2026-12-06 下单，前面 20/30/25 三个版本全部作废）**：
  - **柱型决定螺丝长度**，这是唯一判据：`M2.5*15+6` 单通柱（6mm 外螺纹拧进 LSK）**占了 15mm 空腔** ⇒
    螺丝只穿亚克力 5 + 拧进柱 10 = **M2.5×15**；若改回通孔套管 `5*15` 才用 **M2.5×25**。
  - 实际采购：螺丝 `M2.5*15` 304 杯头 + 尼龙柱 `M2.5*15+6` 白色单通六角 +
    平垫 `M2.5*6*0.5`（内径*外径*厚）+ 硅胶脚垫 `8*3` **每位置叠 2 片 = 6mm** + 2mm 平头内六角扳手。
  - 高度：螺丝头 2.5 + 平垫 0.5 = **凸出 3.0**，脚垫 6mm ⇒ 净空 3mm。**8mm 直径的硅胶垫淘宝现货最厚只有 3mm**
    （已实测搜过脚垫/圆片两类目），5mm 厚的只有方形板材或大直径垫块，所以必须叠片。
  - ★ 教训：改柱型时必须**同时宣布旧螺丝长度作废**，否则用户手上会同时存在两个互相矛盾的结论。

## UI 骨架（2026-12-06 落地，已提交 ab55057）

- **结构**：`ui_main.c` 只管外壳（顶栏 48 + 内容容器 + 底部导航 72），页面各自一个文件在 `components/ui/pages/`。
- **加页面的三步**：① `page_xxx.c` 里定义 `const ui_page_t` ② `ui_main.c` 的 `s_pages[]` 加一项
  ③ `components/ui/CMakeLists.txt` + **`sim/CMakeLists.txt` 两处** 的 SRCS 各加一行（漏了模拟器会链接失败）。
- `ui_page_t = {name, build, on_clock, on_status}`，后两个可选；只在页面存活期间被调。
- **★ 踩坑1：`lv_obj_get_content_width/height()` 在首次 layout 之前返回 0**，
  页面里拿它算卡片尺寸 ⇒ 卡片被算成 0×0 ⇒ **界面上一片空白但没有任何报错**。
  ⇒ 改用 `ui_content_width()/ui_content_height()`（分辨率减固定值算，与 layout 时机无关）；
  `ui_goto()` 里另加 `lv_obj_update_layout(s_content)` 兜底。
- **★ 踩坑2：`×`(U+00D7) 不在 cn18 字符集里，渲染成方块（tofu）**；`℃`、`·` 是有的。
  ⇒ 尺寸类的乘号一律写 ASCII `x`。（这条扩充了"中文只能用 cn18"的老铁律：**非 GB2312 符号同样会 tofu**）
- **背光解耦**：页面 → `ui_backlight_set()` → `ui_set_backlight_handler()` 回调，
  板子侧在 `main.c` 注册 `board_backlight_set`；模拟器不注册就只改数值。UI 层仍然零板级依赖。
- **字体**：时钟页用 `lv_font_montserrat_48`，**两边都要开**（板子 `sdkconfig`/`sdkconfig.defaults` 的
  `CONFIG_LV_FONT_MONTSERRAT_48=y` + 模拟器 `sim/lv_conf.h` 的 `LV_FONT_MONTSERRAT_48 1`），否则一边编译不过。
- **模拟器新增参数**：`p4_sim.exe <页号>` 启动即停在该页（0 首页/1 媒体/2 时钟/3 设置），逐页截图用。
- 现状：48px 时间在 1024×600 上**偏小**，正式屏保要 96px 以上 ⇒ 待用 lv_font_conv 生成纯数字大字号
  （只含 0-9 与 `:`，体积很小），不要指望开 Montserrat 96（尺寸大且只有拉丁）。
- 固件 1.79MB（0x1be880）/ 6MB 分区，余 71%。

## AiDoGUI Designer 接入（2026-12-07 打通，重要）

- **位置**：程序 `D:/Tools/AiDoGUIDesigner/`（871MB，注册表有项，没占 C 盘）；工程 `D:/Tools/AiDoGUIDesigner/Projects/p4/p4.aid`
- **接入方式（关键）**：它带 MCP 桥，**直连 HTTP `127.0.0.1:20001` 会被拒**（`PROJECT_SESSION_MISMATCH`，缺 MCP 初始化握手）。
  必须走 stdio 桥：`ELECTRON_RUN_AS_NODE=1` + `AiDoGUIDesigner.exe resources\mcp\aidogui-designer-mcp.cjs`
  env: `AIDOGUI_WORKSPACE` / `AIDOGUI_DESIGNER_BRIDGE`。已封装成 **`tools/aidogui.py`**（list/schema/call/batch）。
  22 个工具：`add_component_tree` `update_component` `batch_get` `screenshot` `prepare_font_assets` `project_export` `preview_ui` `complete_external_task` …
- **★ 三个必踩的坑**：
  1. **撤销（revert）会把字体资源一起回滚** ⇒ 所有 `textFont` 变"资源不存在"，要重新 `prepare_font_assets`
  2. **`lv_obj` 默认 `padAll=18` 且 `bgOpa=0`**：容器要显式 `padTop/Bottom/Left/Right=0`，要显示底色必须 `bgOpa=255`（只设 bgColor 永远看不见）
  3. **`textFontSize` 依赖 `textFont`**（`PROPERTY_DEPENDENCY_MISSING`）；`padAll` 不是有效属性（用 padTop/padRow 等）
- **导出**：`project_export(format="c", outputDirectory=…)` 是异步 job（查 `get_delivery_job`）；
  ★ **outputDirectory 只接受「工程目录下的子目录」**，传 `D:/p4_out` 会报 `EPERM mkdir 'D:/'`（它对 dirname 的处理有 bug）
- **导出产物**（`Projects\p4\export`，35 文件）：`ui.c` 入口是 **`aidogui_init()`**；字库 4 个共 **108KB**；
  有编译期断言 **`LV_COLOR_FORMAT_DEFAULT == RGB565`**（我们的 sim 正好是）；带 `custom/custom.c` 用户挂钩
- **已验证**：导出代码放进 `generated/ui_p4/`，用 `sim` 新增的 **`p4_sim_gen` 目标**（main_gen.c + GLOB 源）编译通过并渲染成功，
  与画布一致（中文无豆腐块）。★ 它自带的 `verify_pc` 不可用（`PC_TOOLCHAIN_UNAVAILABLE: gcc`，进程环境没有 gcc）

## P4 这块板 + AiDoGUI 的真实结论（2026-12-07 凌晨实测，修正旧记忆）

- ★★ **屏不是 RGB 并口**：是 **MIPI DSI 2 lane × 1000 Mbps**（`board_display.c`: DSI_LANE_NUM=2,
  DSI_LANE_BITRATE_MBPS=1000, **DPI_BUFFER_NUMS=3 三缓冲**，`require_double_buffer=false` 只是 adapter 参数）。
  ⇒ 之前记忆里"800×480 RGB / PCLK 40MHz / 1120×541"是**另一块板**，本板是 1024×600 EK79007。
  ⇒ **不存在"单缓冲撕裂风险"**；DSI 链路 250MB/s，RGB565 只用 71.7、RGB888 107.6 ⇒ **色深换 888 链路够**，
     真正代价是 LVGL 写内存 +50%（压力场景 60fps → 约 42fps），静止不受影响。
- ★★ **PPA 开不了（三个坑，别再当"两行配置"）**：
  1. `LV_DRAW_BUF_ALIGN` 必须 = **128**（= `CONFIG_CACHE_L2_CACHE_LINE_SIZE`，**P4 是 128 不是 64**），否则编译期 `#error`;
  2. `LV_ATTRIBUTE_FAST_MEM_USE_IRAM=y` → LVGL 9.6 section 属性冲突（`-Werror=attributes`），编不过；
  3. `lv_draw_ppa_private.h` include `driver/ppa.h`，而 **`esp_lv_decoder` 也 include 它** ⇒ 只给 lvgl 组件补
     `esp_driver_ppa` 不够（日志显示链接成功但 esp_lv_decoder 仍报 No such file）。需遍历组件补依赖，或摘掉 lv_decoder。
  回退方式：`sdkconfig.bak.ppa` + 项目根 CMakeLists 的补丁已注释。
- ★★ **帧数实测**：静止 **65fps**（=面板 66 上限）；8 个方块全屏移动 **60fps**（丢 5 帧）⇒ 渲染 ≈14~16ms，性能不是瓶颈。
- ★★★ **中文字库只含"画布里出现过的字"**：`prepare_font_assets` 的 characters 只是上限，导出按画布实际字符生成。
  ⇒ **运行时 `lv_table_set_cell_value("在线")` 必成方块**（"在"不在画布）。动态内容（WiFi 名/歌名）必须换**全字库**（≈1.2MB）。
- **硬件**：屏幕旁 **6 脚 SOT23-6 的发热件 = 背光升压 IC**，自身开关损耗，属正常；不要在本体上压导热垫（焊点脆弱），
  要降就降背光 PWM 或铺铜。**COG/COF 驱动 IC 绝对不能受任何机械压力。**

## 屏幕频闪：更正一条旧结论（2026-12-07 用户指出，重要）

★★ 旧记忆写「持续几分钟的频闪 = 面板 VCOM 偏压 + 液晶离子扩散」——**这条是混了两个机制，已作废**：
- **VCOM 直流残留 / 离子迁移**：真实存在，但时间尺度是**小时～天**，必须**断电隔夜**才干净；
- **几分钟～几十分钟自己好**：是**液晶预热**（冷态分子预倾角不齐，加电后靠电场逐渐梳理），与 VCOM 无关。

★ 实测背景：S31 + 配套屏、鱼鹰（**也是 MIPI 屏**）+ 配套屏，**烧录后都会频闪，过一段时间自愈**；
卖家评论区也有多人反馈同现象 ⇒ **屏的批次级通病**，非驱动/代码问题。
⇒ 所以「频闪」不能用接口类型（RGB/MIPI）解释，也不能一概归给 VCOM。

★ 本板（P4 + EK79007）**无此现象**，两个已确认条件：
1. **背光 PWM = 5kHz**（`BL_LEDC_FREQ_HZ`，远高于人眼可感知）⇒ 排除背光频闪；
2. 这块屏批次较好（面板自身）。
⇒ 以后别的屏在本板闪光，**先看背光频率，再看是不是需要预热**，不要一上来改 LVGL/DSI 参数。
