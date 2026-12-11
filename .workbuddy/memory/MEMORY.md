
## ★★★ 绝对不要主动 open COM7 去看现场（2026-12-11 已犯 3 次）

**现象**：`serial.Serial('COM7', ...).open()` 这个动作本身就会拉 EN 线，
板子立刻 `rst:0x17 (CHIP_USB_UART_RESET)` —— **用户刚复现的现场被我冲掉**。
即使 open 后立刻 `dtr=False; rts=False` 也没用，复位在 open 那一瞬间就发生了。

**唯一正确姿势**：
1. **先**挂 `python -u tools/cold_boot_log.py COM7 <秒数>`（后台），它会等"端口消失"；
2. **再**让用户拔电；
3. 脚本等端口重现后从第一行抓，全程我不碰串口。

**禁止**：任何"我抓一下看看"式的直接 `open` —— 用户复现场景时最忌讳这个。

# P4 桌面屏 · 记忆（结论索引版，2026-12-07 01:30 精简）

> 精简前全文归档：`.workbuddy/memory/MEMORY_DETAIL.md`（历史细节全在那）。
> 交接：`docs/HANDOFF.md`（开工先读）· 当日细账 `docs/HANDOFF_2026-12-07.md` · 架构 `docs/PROJECT_MAP.md`

## 1. 现在在哪（读这段就能开工）
- **链路已通**：画布 → `project_export(c)` → `generated/ui_p4` → `ui_gen` → 烧板，渲染与画布 1:1。
- **★ 画布锁已解开**（2026-12-07 01:25 查）：`transaction: null`、`revision=1`、`screenCount=1`（仍只有 Screen1）。可以改画布了。
- **还没做的三件事**（`main/main.c` 里就是空 TODO，第 73 / 93 行）：
  1. `clock_task` / `net_status_task` **算出字符串却没设进控件** ⇒ 时间写死 22:53 不走、顶栏 WiFi 不上屏。
     ★ **但不能直接接**：字库缺数字（见 §3.2），得先在画布补 `0123456789:` 再导出。
  2. **导航 4 键是死的**：只 1 屏，`aido_event_screen1.c` 是空函数。
  3. **首页是拼盘**：`tblParam` 是开发调试数据、`arcTemp` 的 26℃ 是假数据（板子没有温度传感器）。
- **界面内容未定稿**（A 桌面时钟屏 / B 设备监控面板）。**不定就动代码 = 返工。**
- **架构**（`docs/ARCHITECTURE.md`）：核心判断 = **不是"多 app 抢硬件"，而是"多路流汇入单 I2S 单通道"** ⇒ 服务层做硬件唯一所有者 + 混音/仲裁。
  原理图已核对：音频 MCLK13/SCLK12/LRCK10/DIN9/DOUT11/PA53；TF 卡 43/44/39–42；
  ★ **TF 与 C6 引脚独立但 slot 撞**：`SDMMC_HOST_DEFAULT()` 默认 `slot=SLOT_1`，esp_hosted 也用 SLOT_1
  ⇒ TF 必须显式 `host.slot = SDMMC_HOST_SLOT_0`，否则 `add_slot(): slot is not available`；
  **麦克风：ES7210 是 4 路 ADC 且支持 TDM，但微雪 BSP 默认只跑 MONO 单麦**（要 4 路得自己配 TDM slot）；I2C 单总线 8/7 挂 5 类设备。
  ★ 微雪 BSP **装不进来**（`~lvgl 9.5.0`）；
  引脚命名陷阱（GPIO9 是 P4 的 .dout 不是 .din）见 ARCHITECTURE §9.4。
  `main.c` 膨胀的解法 = 设备注册表 `board_devices.c`（加外设只加一行）。
  **音频栈 A = GMF**（`simple_player`+`audio_render` 已装）；**`board_audio.c`【已出声】**：
  ES8311 地址宏 **0x30** 可用、MCLK、PA=53、hw_gain 3.3V、**必须 `open()`+`set_out_mute(false)`**
  （漏了＝日志全对、喇叭静音）；只占 **+120KB**；字段名按 v2.0-beta。`ref/` = 官方仓库克隆。

## 2. 工程身份（别再搞错目录）

| 目录 | 是什么 |
|---|---|
| **`Desktop/p4_desktop`** | ★ 本工程，`project(p4_desktop)`，target esp32p4，有 `.git` |
| `Desktop/esp32-p4-panel` | 旧工程 `project(deskpanel)`，JD9366 10 寸屏，**无 git**，别碰 |
| `Desktop/sample_project` | S31 老工程；**板子已退货，板已退货(2026-12)，只当参考** |

板子：微雪 **7B**（SKU 32510）P4NRW32 + 32MB Flash + 32MB PSRAM；屏 EK79007 1024×600；触摸 GT911。
串口 **COM7 = `VID_303A&PID_1001` 的 USB-Serial-JTAG**（2026-12-07 用 WMI 实查，**不是 CH343P**）；
H1 的 CH343P 没插时不会枚举，插上是另一个号（历史记录为 COM6）。两路都能烧、都能看日志。

## 3. 硬规则（违反就白干）

1. **`generated/ui_p4/` 不许手改** —— 下次导出覆盖；要改去画布改。
2. **★★★ 字库只含「画布里出现过的字」**：`characters` 只是上限，导出按画布实际字符生成位图 ⇒ 运行时写画布没有的中文/数字**必成方块**。新文案先在画布写一遍；动态内容（WiFi 名/歌名）必须换全字库（≈1.2MB）。
   **证据**：64px 时间字体只有 `2 3 5 :`，18px 正文缺 `7 9` ⇒ 接时钟前必须在画布补 `0123456789:` 再导出。
3. **导出后必须改名**：`ui.h` → `aidogui_ui.h`，并 sed 改所有 include（含 `"../ui.h"`），否则撞 `components/ui/include/ui.h`（手写那套，死代码但仍在编译）。
4. **导出目录只能是工程内子目录**（`...\Projects\p4\export`）；`D:\p4_out` 报 `EPERM: mkdir 'D:\'`。
5. **改 `sdkconfig` 无效**（生成物）⇒ 改 `sdkconfig.defaults`，删 `sdkconfig` 重新生成。
6. **`DPI_BUFFER_NUMS` 必须 3**（TRIPLE_PARTIAL 强制），写 2 会 assert 崩。
7. 导出后若**新增/删除 .c** ⇒ `idf.py reconfigure`（`ui_gen` 用 GLOB，不支持 CONFIGURE_DEPENDS）。

## 4. 环境与命令

```powershell
# 固件（Git Bash 跑不了 export.sh，必须 PowerShell）
$env:IDF_PATH="D:\esp\.espressif\v6.1\esp-idf"; $env:IDF_TOOLS_PATH="D:\esp\.espressif"
$env:IDF_PYTHON_ENV_PATH="C:\Espressif\tools\python\v6.1\venv"
& "C:\Espressif\tools\Microsoft.v6.1.PowerShell_profile.ps1" *> $null
idf.py build;  idf.py -p COM7 -b 1500000 flash
```

```bash
python tools/aidogui.py list|schema|call|batch steps.json   # 画布（AiDoGUI 要开着）
cd sim/build && cmake --build . --target p4_sim_gen -j 8 && ./p4_sim_gen.exe   # 验生成的 UI
python sim/shot.py --window "p4 generated ui" -o design/gen_running.png
```

## 5. 硬件真值（已修正旧记忆）

- 屏 **MIPI DSI 2 lane ×1000Mbps**（**不是** RGB 并口，那是 S31）；1024×600 / RGB565 / **3 fb**。
- 背光 LEDC 10bit **5kHz**，GPIO32，**`output_invert=1`**（照抄 BSP，别推理）。
- 帧数实测：静止 **65fps**（面板上限 66）/ 8 方块压力 **60fps** ⇒ 渲染 14~16ms，**性能不是瓶颈**。
- bin header 写 `dio` 是正常的（IDF 故意）；真值看 `ESPTOOLPY_FLASHMODE_VAL=1`（QIO）。

## 6. ★ 崩溃现场（2026-12-07 已开）

- **Core dump 到 flash**：分区 `coredump` @0x1FF0000/64KB（`sdkconfig.defaults` 已开）。
  取 `idf.py coredump-info -p COM7`（任务名+源码行号）；
  清 `python -m esptool --chip esp32p4 -p COM7 erase-region 0x1ff0000 0x10000`（**`coredump-erase` 在 6.1 不存在**）。
  前提：任务栈在内部 RAM（本工程满足）。
- 启动打印 `reset reason:`，带 ★ 的（PANIC/WDT/BROWNOUT）才是真崩。

## 7. 已确认的坑（速查，细节见 HANDOFF_2026-12-07.md）

- **画布**：`lv_obj` 默认 `bgOpa=0`/`padAll=18`（要底色必须 255）；`arc` 用 `arcColor`；**撤销会回滚字体** ⇒ 重跑 `prepare_font_assets`。
- **screen 默认可滚动** ⇒ `main.c` 里 `lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE)`（工具改不到 screen）。
- **PPA 开不了（三坑）**：`LV_DRAW_BUF_ALIGN`=**128** / `FAST_MEM_USE_IRAM` 冲突 / `esp_lv_decoder` 也要 `driver/ppa.h`；收益仅 20~30%。
- **频闪 = 面板物理收敛**，不是代码（本板烧约 10 次一次没闪）。**perf monitor 的 CPU% 是自举假象**。

## 8. UI 与组件现状（含 2026-12-07 已完成的重构）

- **活的 UI**：`generated/ui_p4/` + `components/ui_gen`，入口 **`aidogui_init()`**，句柄 `aidogui_ui.screen1.xxx`。
- **已退役**：手写 4 页 UI → `legacy/ui/`（不编译）。★ 实测移出前后固件同体积 ⇒ **死代码不占 flash**。
- 组件：`board`（显示/触摸/背光/**I2C 单所有者**/诊断/设备表）/ `net`（WiFi+C6+SNTP）/
  `ui_fonts`（**未启用但保留**：已编译未链接，flash 占 **0**；要用加 `REQUIRES ui_fonts`，代价 ≈670KB）。
- ✅ 已落地：`board_i2c.c` 独占 I2C(8/7)；`board_devices.c` 设备注册表（display/lvgl 致命，
  gt911/backlight/sdcard 降级）；`main.c` **265 → 174 行**；启动 display 204ms / 触摸 47ms / LVGL 9ms。
- 工具：`python tools/boot_log.py COM7`（复位抓启动日志，自带判据）。
- ⏳ 未做：services/framework/apps 三层。
  ★ **音频待改（用户 2026-12-07 06:06 定，等他叫）**：采样率**固定 48k、不跟文件走**（跟着硬件）；
  现在还是"按源采样率重开 codec"（44.1k 的歌音调正确）。改后 44.1k 源会变调，需先重采样到 48k。

## 9. 参考（需要时按指针查 MEMORY_DETAIL.md）

亚克力/紧固件见 `hardware/acrylic/` · 分区表（双 OTA 6MB + spiffs 8MB + fatfs 11.8MB）· 模拟器 CMake（SDL2 顺序、MinGW 无 `localtime_r`）· WiFi（内置 wifi_remote 别外挂、`TZ=CST-8`）。
