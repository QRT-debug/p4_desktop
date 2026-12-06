# P4 桌面屏 · 记忆（结论索引版，2026-12-07 01:30 精简）

> 精简前全文归档：`.workbuddy/memory/MEMORY_DETAIL.md`（34KB，历史细节全在那）。
> 交接：`docs/HANDOFF.md`（开工先读）· 当日细账 `docs/HANDOFF_2026-12-07.md` · 架构 `docs/PROJECT_MAP.md`

## 1. 现在在哪（读这段就能开工）
- **链路已通**：AiDoGUI 画布 → `project_export(c)` → `generated/ui_p4/` → `components/ui_gen` → 烧板，渲染与画布 1:1。
- **★ 画布锁已解开**（2026-12-07 01:25 查）：`transaction: null`、`revision=1`、`screenCount=1`（仍只有 Screen1）。可以改画布了。
- **还没做的三件事**（`main/main.c` 里就是空 TODO，第 73 / 93 行）：
  1. `clock_task` / `net_status_task` **算出字符串却没设进控件** ⇒ 时间写死 22:53 不走、顶栏 WiFi 不上屏。
     ★ **但不能直接接**：字库缺数字（见 §3.2），得先在画布补 `0123456789:` 再导出。
  2. **导航 4 键是死的**：只 1 屏，`aido_event_screen1.c` 是空函数。
  3. **首页是拼盘**：`tblParam` 是开发调试数据、`arcTemp` 的 26℃ 是假数据（板子没有温度传感器）。
- **界面内容未定稿**（A 桌面时钟屏 / B 设备监控面板）。**不定就动代码 = 返工。**
- **架构重构：只有设计稿，未落地**（`docs/ARCHITECTURE.md`，2026-12-07）。
  核心判断：**不是"多 app 抢硬件"，而是"多路流汇入单 I2S 单通道"** ⇒ 服务层做硬件唯一所有者 + 混音/仲裁。
  **★ 原理图已核对（2026-12-07 04:00）**：音频 MCLK13/SCLK12/LRCK10/DIN9/DOUT11/PA53 全部证实；
  TF 卡 GPIO43/44/39/40/41/42 与 C6 SDIO 14–19/54 **两套独立引脚**（原先的"可能耦合"担心解除）；
  **麦克风是 TDM 4 声道**（ES7210 SDOUT1/TDMOUT），**不是立体声**；I2C 单总线 GPIO8/7 挂 5 类设备。
  `main.c` 膨胀的解法 = **设备注册表** `board_devices.c`（加外设只加一行，main.c 不变）。
  音频栈推荐 B→A：先用 `esp_audio_simple_player`（SD/HTTP/Flash 三源一个组件）+ `esp_codec_dev`，要混音/AEC 再上 GMF。
  微雪 18 个示例**不全搬**；BSP 组件**不引入**（会钉 LVGL 版本），只当参考实现抄参数。
  ★ **待拍板**见该文档 §12，没拍板前不要改目录结构。

## 2. 工程身份（别再搞错目录）

| 目录 | 是什么 |
|---|---|
| **`Desktop/p4_desktop`** | ★ 本工程，`project(p4_desktop)`，target esp32p4，有 `.git` |
| `Desktop/esp32-p4-panel` | 旧工程 `project(deskpanel)`，JD9366 10 寸屏，**无 git**，别碰 |
| `Desktop/sample_project` | S31 老工程（esp32s31），**记忆在那边，别混** |

板子：微雪 **7B**（SKU 32510）P4NRW32 + 32MB Flash + 32MB PSRAM；屏 EK79007 1024×600；触摸 GT911。
串口 **COM7 = `VID_303A&PID_1001` 的 USB-Serial-JTAG**（2026-12-07 用 WMI 实查，**不是 CH343P**）；
H1 的 CH343P 没插时不会枚举，插上是另一个号（历史记录为 COM6）。两路都能烧、都能看日志。

## 3. 硬规则（违反就白干）

1. **`generated/ui_p4/` 不许手改** —— 下次导出覆盖；要改去画布改。
2. **★★★ 字库只含「画布里出现过的字」**：`characters` 只是上限，导出按画布实际字符生成位图 ⇒ 运行时写画布没有的中文/数字**必成方块**。新文案先在画布写一遍；动态内容（WiFi 名/歌名）必须换全字库（≈1.2MB，app 分区余 82%）。
   **现成证据**：导出的 64px 大时间字体只有 `2 3 5 :`（只够画布上的「22:53」），18px 正文缺 `7` 和 `9`
   ⇒ **接时钟前必须在画布补一条 `0123456789:` 再导出**，否则 07/09/17/19 点全是方块。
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
python tools/aidogui.py list|schema <tool>|call <tool> '<json>'|batch steps.json   # 画布（AiDoGUI 要开着）
cd sim/build && cmake --build . --target p4_sim_gen -j 8 && ./p4_sim_gen.exe        # 验生成的 UI
python sim/shot.py --window "p4 generated ui" -o design/gen_running.png
```

## 5. 硬件真值（已修正旧记忆）

- 屏是 **MIPI DSI 2 lane × 1000 Mbps**，**不是** RGB 并口（那是 S31 那块）；1024×600 / RGB565 / **3 个 fb**。
- 背光 LEDC 10bit **5kHz**，GPIO32，**`output_invert=1`**（反相驱动，照抄 BSP，别推理）。
- 帧数实测：静止 **65fps**（面板上限 66）/ 8 方块压力 **60fps** ⇒ 渲染 14~16ms，**性能不是瓶颈**。
- bin header 写 `dio` 是正常的（IDF 故意）；真值看 `ESPTOOLPY_FLASHMODE_VAL=1`（QIO）。

## 6. 已确认的坑（速查，细节见 HANDOFF_2026-12-07.md）

- **画布侧**：`lv_obj` 默认 `bgOpa=0` + `padAll=18`（容器须显式 4 边 pad=0，要底色必须 bgOpa=255）；`arc` 轨道色用 `arcColor` 不是 `bgColor`；`scrollDir` 不是样式（走 `properties.scrolling.scroll_dir`）；`lv_led` 高频重绘会"化"掉；`buttonmatrix` 的 selected 没暴露（用 4 个 `lv_btn` + `patch {"text":""}`）；**撤销会连字体资源一起回滚** ⇒ 重跑 `prepare_font_assets`。
- **screen 默认可滚动** ⇒ 手指拖动整屏偏移，右边缘控件像"消失"。工具改不到 screen，在 `main.c` 里 `lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE)`。
- **PPA 开不了（三坑）**：① `LV_DRAW_BUF_ALIGN` 必须 **128**（P4 L2 cache line）；② `LV_ATTRIBUTE_FAST_MEM_USE_IRAM` 触发 9.6 属性冲突；③ `esp_lv_decoder` 也 include `driver/ppa.h`。回退件 `sdkconfig.bak.ppa` + 根 CMakeLists 注释补丁。收益仅 20~30%（矢量为主），**不是功能**。
- **频闪不是代码**：烧录后闪、几分钟~几十分钟自愈 = 面板物理收敛（S31 屏、鱼鹰 MIPI 屏都有），与接口类型/VCOM 无关；本板 7b 烧约 10 次一次没闪。**一直不愈**才查背光频率 / DSI。
- **perf monitor 的 CPU% 是自举假象**，不能当判据；要测用 `vTaskGetRunTimeStats()` 或真实动画场景。
- `°` **在画布字库里有**（画布已含「体感 24°」）；手写 cn18 那套没有，`×` 也没有 ⇒ 尺寸乘号写 ASCII `x`。

## 7. 两套 UI 的关系

- **活的**：`generated/ui_p4/` + `components/ui_gen`，入口 **`aidogui_init()`**，句柄 `aidogui_ui.screen1.xxx`（见 `aidogui_objects.h`）。
- **已退役**：手写 4 页 UI 已移到 **`legacy/ui/`**（不在 `components/` 下，固件不编）。
  ★ **实测：移出前后固件都是 1,142,416 B** —— 死代码本来就没被链接（`--gc-sections`），成本只是每次多编 317 行，**不占 flash**。
- 组件：`board`（显示/触摸/背光/**I2C 单所有者**/诊断）/ `net`（WiFi+C6+SNTP）/ `ui_fonts`（现在只有 sim 用）。

## 7.1 已完成的重构（2026-12-07，已烧板验证）

- `board_i2c.c` = I2C 唯一所有者（GPIO8/7，五类设备共用）；`board_touch.c` 只申请设备。
- `board.h` 引脚表已补齐音频 6 根 + SD 6 根（见 §1 架构条）。
- 诊断代码 → `components/board/board_diag.c`，`CONFIG_BOARD_DIAG_ENABLE` 默认关；`main.c` **265 → 167 行**。
- 验证工具：`python tools/boot_log.py COM7`（复位抓启动日志，自带判据）。
- 未做：`board_devices.c` 设备注册表、services/framework/apps、音频 —— 等拍板。

## 8. 参考（需要时按指针查 MEMORY_DETAIL.md）

亚克力底板（175×110、4×φ3.0、孔距 156×89、M2.5×15 + `M2.5*15+6` 单通柱）· 分区表（双 OTA 6MB + spiffs 8MB + fatfs 11.8MB）· 模拟器 CMake（`LV_BUILD_CONF_PATH`、SDL2 include/link 顺序、MinGW 无 `localtime_r`）· 微雪 BSP 时代方向参数（rotation=180 / mirror=0/0）· WiFi（IDF 6.1 内置 wifi_remote 别外挂、esp_hosted 补 SDMMC、`TZ=CST-8`）。
