# Handoff

## Current Status

> ⚠️ **2026-12-08 有一次回滚事故**：全屏频谱的「4 风格切换 + 5 种配色预设」逻辑丢失（从未提交）。
> 详细丢失清单、可恢复资产、以及一条可能救回 50fps 的假设，见 `Open Questions` 开头那节。

P4 桌面屏（1024×600）。**AiDoGUI 可视化设计器 → 导出 C → 本工程 LVGL 9.6 编译 → 烧板** 这条链路已经打通，
画布与板上渲染基本 1:1，帧数 65fps（静止）/ 60fps（8 方块压力）。

但**界面内容尚未定稿**：首页是拼盘（表格里是开发调试数据、圆弧里的 26℃ 是硬编码假数据）；
**导航 4 键是死的**（工程里只有 Screen1 一屏，`aido_event_screen1.c` 是空函数）；**时钟不走秒**（写死 22:53）。

**★ 画布锁已解开**（2026-12-07 01:25 查 `get_editor_state`：`transaction: null`、`revision=1`、`screenCount=1`）
⇒ 可以改画布了；但画布内容与上一轮相同（仍只有 Screen1）。

**★ 架构方向已有设计稿**（2026-12-07 04:0x，`docs/ARCHITECTURE.md`，**未落地**）：
针对"后续喇叭/麦克风加入、多路音频并发"提出五层结构（board / services / framework / apps / views）。
核心判断：**问题不是"多 app 抢硬件"，而是"多路流汇入单通道"** ⇒ 服务层做硬件唯一所有者 + 混音/仲裁。
**2026-12-07 04:00 已用原理图核对完毕**（见该文档 §9）：音频 6 根引脚全部证实；
TF 卡（GPIO39–44）与 C6 SDIO（14–19/54）**两套独立引脚**、不耦合；
★ 新增关键事实：**麦克风走 TDM 4 声道**（ES7210 `SDOUT1/TDMOUT`），不是立体声；
I2C 单总线（GPIO8/7）上挂 **5 类设备**（GT911 + ES8311 + ES7210 + CSI SCCB + 外部口）。
另：`main.c` 膨胀问题用**设备注册表**（`board_devices.c`）解决 —— 加外设 = 表里加一行，main.c 不变。

**★ 重构进度（2026-12-07 04:10，已烧板验证）**：
- ✅ `components/ui` → `legacy/ui`（不在 `components/` 下 ⇒ ESP-IDF 不再编译它）。
  **实测固件体积不变**（1,142,416 B）—— 死代码本来就没被链接，`--gc-sections` 早丢了；成本只是每次多编 317 行。
- ✅ `board_i2c.c` 成为 **I2C 唯一所有者**（SCL8/SDA7，五类设备共用）；`board_touch.c` 只申请设备。
- ✅ `board.h` 补齐音频 6 根 + SD 6 根引脚（全部对到原理图网络名）。
- ✅ 诊断代码（FPS/触摸探针/三色/压力方块，约 103 行）→ `components/board/board_diag.c`，
  Kconfig `BOARD_DIAG_ENABLE` **默认关**。`main.c` **265 → 167 行**。
- ✅ `board_devices.c` **设备注册表**落地（B1）：`board_init_all()` 按表初始化、逐项打印耗时；
  **CRITICAL**（display/lvgl）失败才停止启动，**OPTIONAL**（gt911/backlight）失败降级继续。
  ★ 已实测：临时插入必失败的假设备 ⇒ `4 ok, 1 failed` 后仍 `aidogui_init done` + `alive`。
- ⏳ 未做：services/framework/apps 三层、音频接线（等拍板/对齐 API）。
  **音频进展（2026-12-07 04:50）**：GMF 依赖已装且能在 IDF 6.1 编过；
  `board_audio.c` 写了两版都编不过、**已回滚**（工作树干净），根因是
  `esp_codec_dev` 实际是 **2.0.0-beta5**，`es8311_codec_cfg_t` / `audio_codec_*_cfg_t` 全换新模型。
  逐字段映射与下一步清单见 `docs/ARCHITECTURE.md` §9.5，**别再照抄 BSP 的字段名**。
- 验证手段：`python tools/boot_log.py COM7`（复位抓 12s 启动日志，自带 PASS/MISS 判据）。
  本次结果：`I2C1 up` ✓ / `ek79007 ok 204ms` ✓ / `gt911 ok 47ms` ✓ / `4 ok, 0 failed` ✓ /
  `aidogui_init done` ✓ / **无 fps 与 touchprobe 日志** ✓（证明烧的是新固件）。
  顺带得到启动耗时分布：**display 204ms、触摸 47ms、LVGL 9ms**（背光 0.01ms）。

## Update Rule

Refresh this file after substantial work. Treat work as substantial when at least one of these happened:

1. code edits were made
2. a suspected bug was confirmed or ruled out
3. multiple files were traced to complete one runtime chain
4. the next recommended investigation changed
5. the architecture understanding became meaningfully clearer

## Confirmed Findings

### 链路（2026-12-07 实测）

1. **AiDoGUI 的正确接入方式是 stdio MCP 桥**，不是直连 HTTP：
   `ELECTRON_RUN_AS_NODE=1` + `D:\Tools\AiDoGUIDesigner\AiDoGUIDesigner.exe resources\mcp\aidogui-designer-mcp.cjs`。
   直连 `127.0.0.1:20001` 会报 `PROJECT_SESSION_MISMATCH`（缺 MCP 初始化握手）。已封装 `tools/aidogui.py`（22 个工具）。
2. **导出只能落到工程目录下的子目录**：传 `D:\p4_out` 报 `EPERM: mkdir 'D:\'`。用 `...\Projects\p4\export`。
3. **导出被事务挡住**：`AI_TRANSACTION_PENDING`。必须 `complete_external_task` **且用户点「接受」** 才真正结束。
4. **生成代码的入口是 `aidogui_init()`**（不是 `ui_init`）；控件句柄在 `generated/ui_p4/aidogui_objects.h`，通过 `aidogui_ui.screen1.xxx` 访问。
5. **两套 `ui.h` 会撞名**：生成的 `ui.h` 必须改名 `aidogui_ui.h` 并同步改所有 `#include`（含子目录里的 `"../ui.h"`）。

### 工具侧的坑（全部已解决）

6. `lv_obj` 默认 **`bgOpa=0`**（只设 bgColor 看不见）且 **`padAll=18`**（子组件被挤扁）；`padAll` 还不是合法属性名。
7. **`textFontSize` 依赖同一 selector 的 `textFont`**（`PROPERTY_DEPENDENCY_MISSING`）。
8. `arc` 的轨道色要用 `MAIN` 的 **`arcColor`**；设 `bgColor` 会填出一个方块。
9. 滚动不是样式：是 `properties.scrolling.scroll_dir`（走 patch，值 `NONE`）。
10. **`lv_led` 在 RGB565 局部重绘 + 高频重绘下会"化"掉**（径向渐变累积误差）⇒ 换无渐变 obj 或隐藏。
11. `lv_buttonmatrix` 的 `selected` 没暴露给外部 AI ⇒ 想要默认高亮只能用 4 个 `lv_btn`；且 `lv_btn` 自带 "Button" 文字要 `patch {"text": ""}`。
12. **撤销（revert）会把 `prepare_font_assets` 生成的字体一起回滚** ⇒ 之后所有 `textFont` 报"资源不存在"。

### ★★★ 字库只含「画布里出现过的字」

13. `prepare_font_assets` 的 `characters` 只是上限，**导出按画布实际字符生成位图**。
    ⇒ 运行时写画布上没出现过的中文（如「在线」「已连接」）**必成方块**。所有文案必须先在画布写一遍再导出。
    ⇒ 动态内容（WiFi 名 / 歌名 / 城市）必须换**全字库**（≈1.2MB，app 分区余 82%，放得下）。

### 硬件（★ 修正旧记忆）

14. 本板是 **MIPI DSI 2 lane × 1000 Mbps**（`DSI_LANE_NUM=2`/`DSI_LANE_BITRATE_MBPS=1000`），**3 个 framebuffer**，
    1024×600 EK79007，RGB565。**不是** S31 那块的 RGB 800×480 / PCLK 40MHz。
15. 背光 PWM **5kHz**（`BL_LEDC_FREQ_HZ`）⇒ 排除背光频闪。屏旁 6 脚 SOT23-6 是**背光升压 IC**，自身发热属正常。
16. **频闪是屏的批次共性**（S31 屏、鱼鹰 MIPI 屏、屏幕卖家评论区均反馈），"烧录后闪、几分钟~几十分钟自愈" = 屏的物理收敛，
    **不是代码、不是接口类型、不宜归因 VCOM**。本板 7b 今晚烧录约 10 次，**一次没闪**。

### 性能

17. 静止 **65fps**（面板上限 66）；8 个方块全屏移动 **60fps** ⇒ 渲染 ≈14~16ms，**性能不是瓶颈**。
18. **PPA 开不了（三个坑）**：① `LV_DRAW_BUF_ALIGN` 必须 = **128**（P4 的 L2 cache line，不是 64）；
    ② `LV_ATTRIBUTE_FAST_MEM_USE_IRAM=y` 触发 LVGL 9.6 属性冲突；③ `esp_lv_decoder` 也 include `driver/ppa.h`，
    只给 lvgl 补 `esp_driver_ppa` 不够。回退见 `sdkconfig.bak.ppa` + 项目根 CMakeLists 已注释的补丁。
19. RGB888 在 DSI 上链路够（250MB/s vs 107.6），真正代价是 LVGL 写内存 +50% ⇒ 压力场景 60 → 约 42fps。

### ★★★ 多个小对象是全屏动效的最差场景（2026-12-08 实测，频谱页三版对比）

同一页频谱，只改"怎么画"，差距 2.5 倍：

| 做法 | 每帧渲染 | fps | 说明 |
|---|---|---|---|
| 96 个 `lv_obj`（每柱一个） | 35~40 ms | **20** | 每帧 96 个 draw task，光调度/裁剪就 6~12ms |
| 同上 + **PPA 打开** | 40 ms | **20** | PPA 每次要先建立 DMA，**小任务反而更慢** |
| `lv_canvas` 全屏直写像素 | — | **0**（屏幕不刷新） | 本工程的画布路径走不通，别再试 |
| **`lv_chart` BAR 单对象** | **16.3 ms** | **50** | 96 根柱装在 1 个对象里，**每帧 1 个 draw task** |

> ★ **以上三行是 2026-12-08 的历史实验数据，三个实现都已不再使用。**
> **当前实现（单对象自绘：32 柱 + 12 粒子，`LV_EVENT_DRAW_MAIN` 一次画完）**（2026-12-11 实测）：
>
> | 模式 | fps | 每帧绘制 | 说明 |
> |---|---|---|---|
> | **柱状 bars** | **41~42** | **22.3~22.9 ms** | 和用户"平均 40 帧"一致 |
> | **折线 line** | **19.8~20.4** | **47.5~49.2 ms**（max 51） | ★ 反而比柱状**慢一倍** |
>
> ⚠ **代码注释里"折线是最省的形态"是错的**（实测打脸）。推断原因：折线是"双 pass 辉光 + 实线"，
> 同一条路径描边三遍；柱状是纯 fill 一次画完。**若要提速**：去掉辉光（单 pass），或辉光隔帧画。
> ⚠ 引用性能数字时必须说清"哪一版实现"，别拿旧实验值当现状（2026-12-11 我犯过这个错）。

**结论（下次画任何"很多柱子/很多点"的界面直接照这个做）**
1. **能用 `lv_chart` 就别用一堆对象**。柱状频谱 = `LV_CHART_TYPE_BAR` + `lv_chart_set_point_count(N)`，
   刷值用 `lv_chart_set_value_by_id()` 循环 + **最后 `lv_chart_refresh()` 一次**。
2. 省绘制的三件事：`lv_chart_set_div_line_count(chart, 0, 0)`（无网格）、`bg_opa=0`（无底）、
   `LV_PART_ITEMS` 的 `line_width=0`（柱子无描边）。
3. **PPA 只对大块搬运有用**：小图元每帧几十上百个时，PPA 的 DMA 建立开销会把收益吃光甚至变负。
   **社区一手数据（2026-12-10 查证，补在这里免得再争论）**：
   - ESPHome 讨论 [#3874](https://github.com/orgs/esphome/discussions/3874)（作者是 LVGL PPA stride bug 的修复者）：
     M5Stack Tab5（P4 / 720×1280）画 1280×720 RGB565 帧 —— PPA 关 **4.5 fps / CPU 44%**，开 **8.8 fps / CPU 30%**。
     ⇒ **大块图像搬运时 PPA 确实翻倍**，说明"它强在大块"，不是在所有场景都慢。
   - 乐鑫官方 [GSP 性能数据](https://docs.espressif.com/projects/esp-gsp/master/zh-cn/guide/performance/index.html)（ESP32-P4）：
     "32 层大面积变色" **FPS 7.09 → 5.34（开 PPA 反而降 25%）**；而"16/32 层半透明卡片"FPS 不变、CPU 8.88%→1.97%。
     ⇒ **负优化是真实存在的，且出现在"多层大面积"这类场景**。
   - LVGL issue [#6591](https://github.com/lvgl/lvgl/issues/6591)（用户实测）：
     "**On RGB565, there is basically no difference between using PPA and not**（fill 有提升，blend 不明显）"。
   **本工程实测**：压力场景 PPA 关 14.75 ms / 开 15.22 ms ⇒ **慢 3%**（`memory/2026-12-07.md` 20:17），
   **结论：当前界面（文字为主、无半透明叠加、无大图缩放）不开 PPA；等做封面/照片墙/视频再评估。**
4. **FFT 必须离开 LVGL 核**：`xTaskCreatePinnedToCore(fft, ..., 1)`，算好放全局变量；
   LVGL 核只读值+画。实测同核算：CPU 101%、帧率 51→35；分核后 **CPU 37%、稳定 50fps**。
5. **30fps 是本板稳定点**。定时器 20ms（50fps）时 CPU 冲到 146%、帧率反掉到 34。
7. ★★★ **`enable_ppa_accel = true` 会让整屏刷新永久卡死**（2026-12-08 实测，已定位）：
   表现 = 音频照常播放、`fps` 归零、触摸无响应（返回键点不动）、`cpu: lvgl 0.1%`。
   机理：适配层用 PPA 做刷屏，**大块（整屏）传输时收不到完成回调** ⇒ LVGL 认为"仍在刷"，
   不再发起下一次刷新。只在"整屏重绘"时触发（打开全屏页面 / 放歌让环动起来）。
   ⇒ **`board_display.c` 里必须保持 `enable_ppa_accel = false`**，打开前先验证 PPA 路径。
   定位过程：`uxTaskGetSystemState` 看任务状态 → 循环内加心跳 → 包住 `lv_timer_handler` 计时，
   发现卡在一次刷新里（心跳停、fps 0），最后用"关 PPA"复验（16 秒内 16 次心跳、稳定 30fps）。

8. **两个视图的实测开销（放歌时）**：播放页的环 **17~66ms 抖动（15~38fps）**；
   频谱页（32 根对象柱）**28ms 稳定（30fps）**。要提帧率，先动环，不是频谱页。

6. 画布（`lv_canvas`）在本工程实测**数据在跑但屏幕不刷新**（fps=0），128 字节对齐也没救，
   暂时不要用它做全屏动效。

### ★★★ 接时钟前必须先补字库（2026-12-07 01:35 从生成字体源码反查，实测）

20. `net_status_task`（第 73 行）与 `clock_task`（第 93 行）已经把字符串算出来 / 已拿到 `HH:MM`，
    `if (ui_lock()) { ... }` 里面是**空的**，只打了日志 —— 接控件的位置就在这。
21. **但直接接会出方块**，因为导出字体的字符集就是画布上那几个字。逐个数过（`unicode_list_0`）：

    | 字体 | 画布用途 | 实际包含的数字 |
    |---|---|---|
    | `..._ttf_64` | `lblTime` 大时间 | **只有 `2` `3` `5` `:`**（range_start=50，list={0,1,3,8}）⇒ 只够显示「22:53」 |
    | `..._ttf_28` | `lblTempV` 26 | **只有 `2` `6`** |
    | `..._ttf_18` | 顶栏/正文 | `0`–`6`、`8`、`:`（**缺 `7` 和 `9`**）、`°` `·` `B G M s - . /` |
    | `aidogui_default_alibaba_16` | 默认回退 | **`0`–`9` 全有**（但没有大字号版本） |

    ⇒ 时间只要出现 `7` 或 `9`（07 / 09 / 17 / 19 点、17:49、19:27…）**就是方块**；
      大时间只要不是 `22:53` 里那三个数**必成方块**。
    ⇒ **正确做法**：在画布上补一条（可放到 0×0 / 隐藏 / 移出屏幕外的）文案 `0123456789:`，
      让导出把 18px 与 64px 的字都生成齐，再导出。**在此之前不要接时钟。**
22. 运行期补丁现在是 3 条（`ledNet` 隐藏、`tblParam` 高度 232、screen 关滚动），
    都在 `app_main()` 的 `aidogui_init()` 之后，画布正式改好后应删掉。
23. **COM7 是 USB-Serial-JTAG，不是 CH343P**（2026-12-07 WMI 实查：`VID_303A&PID_1001`）。
    旧记忆里"H1 CH343P = COM6 / H2 JTAG = COM7"的对应关系没错，错的是后来把 COM7 标成 CH343P。
    CH343P 没插就不枚举；两路都能烧、都能看日志（IDF 6.1 默认开 USB-JTAG 次级 console）。

## Open Questions

### ✅ 2026-12-08 丢失 → 已全部恢复（含救援路径，以后遇到同样情况照这个做）

> **结果**：4 种模式 + 5 种配色 + NVS 持久化 + 触摸切换**已全部找回**，编译烧板验证通过，
> 已提交 `d1c4a58` 并打 tag **`v0.9-spectrum-restored`**（tag 不会被 reset 带走）。
> 上游参考项目名：**SpectraLab-P4**（代码注释第 70 行提到，原版 8 种视图，用户删到 4 种）。

#### ★★ 救援路径（重要：WorkBuddy 自己存了文件快照）

回滚只影响 git 与工作区，**WorkBuddy 的会话目录里保留了每次文件修改的快照**：

```
C://Users//Admin//.workbuddy//workspace//sessions//<会话id>//modify_backup_v2//commits//<编号>//snapshots//
```

- 会话 id 可从 `C://Users//Admin//.workbuddy//workbuddy.db` 的 `sessions` 表按 `cwd` / `title` 查到
- 每个 `commits/<N>/` 有 `commit.json`（记录本次涉及的文件）+ `snapshots/`（**文件内容本体**）
- 文件名形如 `<N>.d.<hash>.<原文件名>`，`.c` / `.h` 是**源码明文**，可直接读、可直接 `cp` 回去
- 本次就是按时间倒序比对 `spectrum_page.c` 的各版本，取 **commit 441（22:45，25902 B）** 恢复的

⇒ **以后遇到"回滚导致丢失"，先去这里翻，不要急着重写。**

#### 恢复时补的两个构建缺口（原来就缺，不是恢复引入的）

1. `components/player/CMakeLists.txt`：`spectrum_page.c` 用了 `nvs.h`，但 `PRIV_REQUIRES` 没有 `nvs_flash`
2. `components/spectrum/CMakeLists.txt`：`spectrum_palette.c` 文件存在，但 **SRCS 里从没列过它** ⇒ 链接期 `undefined reference`

---

### 原始丢失清单（已解决，留作记录）

**丢失（从没提交过，git 里查不到）**

- 全屏频谱的「**4 个风格切换**」+「**点按循环 5 种颜色预设**」的接线逻辑
- `05:46`（`c754eff`）之后的后续微调
- **判据**：`git log --all -S "spec_palette_set_current"` 只命中 `f3ec8f4`（删掉它的那次）
  ⇒ 调用逻辑从未入库；`spectrum_page.h` 里也没有 `set_style` / `next_palette` 这类接口

**保住的**

| 资产 | 位置 |
|---|---|
| 6 套配色（含从用户两张爱心图逐像素采样的青粉 / 玫瑰） | `components/spectrum/spectrum_palette.c/h` |
| **48 段真频谱 + 全部调参**（release 20%、blend 8 帧、peak-hold、防抖、裁切修复） | `c754eff`（12-08 05:46，reflog 可取） |
| 暗色主题 + 进度条 | `f3ec8f4`（当前 HEAD，23:12） |
| 环的定稿参数与对称方式 | 本文「环形频谱的定稿参数与对称方式」一节 |

**恢复组合（建议）**

1. `git checkout c754eff -- .` → 拿回 48 段 + 全部调参，**先 commit 锁住**
2. 把 `f3ec8f4` 的暗色主题（`ui_theme_set(&UI_THEME_DARK)`）与进度条（`player_page_set_progress`）手工搬过去
3. 4 风格 + 5 预设需重做——**配色值都在**，只缺切换逻辑（约 30~50 行）

**★ 一条可能救回 50fps 的假设（未实测，验证成本 30 秒）**

`7b716ed` 回退 `lv_chart` 的理由是「BAR 模式画不出柱子，只有轴线」。查 LVGL 9.6 源码：

```c
// lv_chart.c:971
else if(chart->type == LV_CHART_TYPE_BAR) draw_series_bar(obj, layer);
// lv_chart.c:1534
lv_obj_init_draw_rect_dsc(obj, LV_PART_ITEMS, &col_dsc);   // 柱子是"矩形"，可见性取决于 bg_opa
```

原代码设了 `set_type` / `set_point_count` / `set_range` / `set_div_line_count` / `line_width=0`，
**唯独没设 `LV_PART_ITEMS` 的 `bg_opa`**，而 `lv_chart_constructor` 也没给它默认值（只设 `pad_column`）。

⇒ 试：`lv_obj_set_style_bg_opa(chart, LV_OPA_COVER, LV_PART_ITEMS);`
⇒ 若成立：`20 fps → 50 fps`（`1246b9a` 实测 lv_chart 是 16.3 ms / 50 fps，是对象柱的 2.4 倍）

**四条教训**

1. **每改完一小块就 commit** —— 今晚的坑就是「一口气做完再提交」，一次回滚全带走
2. **回滚/重做前先确认基线是哪个 commit** —— 23:12 那次写成「基于 985e54c 重做」，就把 05:46 的 48 段覆盖了
3. **上下文回滚会让对话模型退化**（陷入「好。做。止。」复读），发现复读立即停用那个对话，避免它乱写文件
4. **★ 恢复快照时只恢复「明确要恢复的文件」，不要顺手带上别的改动**（2026-12-09 踩到）：
   恢复全屏频谱（441）时，看到 459 的 `spectrum_ring.c` 带「阶梯修复」，判断它是改进就一起换了，
   结果圆形频谱从「有缝隙的柱子」变成「连成一片的不规则三角形」——用户要的是前者。
   ⇒ **哪怕改动看起来是改进，也要单独确认**；尤其用户说过「不重要」的模块，更不该自作主张。
   ⇒ 判据：**用户描述的是「现象」（有缝/无缝），不是「机制」（半径取中值）** —— 先对齐现象，再谈实现。
   ⇒ **★ 用户在焦虑/情绪下说的「不重要」，只代表「优先级靠后」，不等于「可以随便改」**。
   当时全屏频谱刚丢，用户说「圆形频谱不重要」的真实意思是「先别管它，先救主要的」；
   我却当成「这个模块可以自由动」。**情绪状态下的取舍，不能被当作改动授权。**


1. **★ 这屏显示什么还没定**：A 桌面时钟屏（时间/日期/天气/日程/音乐）还是 B 设备监控面板（网络/内存/存储/帧率）。
   不定这个，后面做啥都可能返工。
2. **★ 分层重构方案待拍板**（`docs/ARCHITECTURE.md` §12 四条：音频栈选型 / 单前台 vs 分屏 / 视图层边界 / 死代码处置）。
   定了才动工程结构 —— **注意：重构与"首页内容"是两件独立的事，可以并行决定，但不要同时开工**。
2. **交互逻辑已对齐但未实现**：4 页 + 屏保（5 分钟无操作进屏保、触摸退出）+ 首页只读不可点、操作全在媒体/设置页。
3. ~~画布 pending 事务未接受~~ → **已解开**（2026-12-07 01:25 `transaction: null`），导出通道畅通。
4. 字库策略（**已升级为"卡住时钟"的硬问题**，见 §21）：
   - 只补 `0123456789:` → 时钟能走，但 WiFi 名/歌名/城市等动态文字仍是方块；
   - 换全字库（≈1.2MB，app 分区余 82%，放得下）→ 一劳永逸。
5. PPA 值不值得做（当前界面矢量为主，收益 20~30%；做壁纸轮播才 50%+）。
6. **★ 画布工程丢失（2026-12-07 21:00 发现）**：`D:\Tools\AiDoGUIDesigner\Projects\` 整个目录消失，
   `p4.aid` / `.ai-workspace` / `export/` 都没了（回收站 74168 条记录里 0 命中，是被直接删的）。
   - **不影响固件**：`generated/ui_p4/` 的 35 个 C 文件完好且已进 git
   - **恢复路径**：`ui_screen1.c` 是画布的忠实快照（含类型/坐标/尺寸/颜色/字体/文字/父子关系），
     可写脚本反查成组件树，再用 `add_component_tree` 重建
   - **也可能不必恢复**：界面内容（A/B）还没定稿，直接按新设计重画更省事
   - **教训**：工程不要放程序安装目录下（任何重装/更新/清理都会带走），改放 `Documents\AiDoGUI\`

## Recommended Next Steps

1. **定界面内容**（A / B），并把首页那块"开发调试数据"换掉。
2. ~~在 AiDoGUI 里点「接受」，解开画布锁~~ → **已解开，跳过**。
3. **在画布里改文案**（不要改 `main.c`——那样加不了中文），导出 → 同步 → 编译 → 烧。
4. 建其余三屏（媒体/时钟/设置）+ 给导航绑 `LV_EVENT_CLICKED` → `lv_screen_load_anim(..., MOVE_LEFT, 200)`。
5. 接数据：**先补字库**（见 §21，画布加隐藏文案 `0123456789:` 并导出），
   再 `aidogui_ui.screen1.lblTime` ← `net_time_get_hhmm()`；`lblClockTop` 同理；表格内存行 ← `esp_get_free_heap_size()`。
6. （可选，最后做）PPA。

## How To Resume In A New Chat

Use:

`使用 project-handoff-resume，然后继续这个工程。`

If the skill is unavailable, use:

`先读 CODEX_PROJECT_PROMPT.md、docs/PROJECT_MAP.md、docs/HANDOFF.md，再继续这个工程，不要从头重新阅读。`

补充（本项目特有）：
- 详细版当日记录见 `docs/HANDOFF_2026-12-07.md`（294 行，含完整命令与逐坑细节）
- 项目记忆在 `.workbuddy/memory/MEMORY.md`（**2026-12-07 已精简为 6.4KB 索引版**，按"现在在哪 → 硬规则 → 环境 → 参考"排序；
  历史细节在 `.workbuddy/memory/MEMORY_DETAIL.md`）
- ⚠️ `sample_project/.workbuddy/memory/` 是 **S31 老项目**，别混

**本文件快照**：2026-12-07 01:45 / commit `ddcd271` 之后。下次开工先看 `git log -1`，
若 commit 变了而本文没变，说明中间有活干过但没刷新交接 —— 以代码为准。

### 开工先跑这三条（确认环境还活着）

```bash
cd C:/Users/Admin/Desktop/p4_desktop

# 1) 画布/工程状态（能通说明 AiDoGUI 开着、MCP 桥可用）
#    ⚠️ 2026-12-07 21:00 实测：D:\Tools\AiDoGUIDesigner\Projects\ 整个目录已消失，
#       .aid 源文件丢失（回收站无记录），画布暂时不可用。见 Open Questions 第 6 条。
python tools/aidogui.py call get_editor_state \
  '{"aiWorkspacePath":"D:\\Tools\\AiDoGUIDesigner\\Projects\\p4\\.ai-workspace"}'

# 2) 固件是否可编译（不改代码，只验证工具链）
idf.py build

# 3) 板子在不在（当前 COM7 = USB-Serial-JTAG）
#    powershell: Get-CimInstance Win32_PnPEntity | ? { $_.Name -match 'COM\d+' }
```

## PC 模拟器（★ 另一个对话最容易漏的部分）

`sim/` 是 SDL2 模拟器，用的是**和板子完全相同的 LVGL 9.6 + lv_conf.h**，
所以模拟器上看到的排版/字体/颜色，基本等于板上看到的。

| 目标 | 跑的是 | 何时用 |
|---|---|---|
| `p4_sim` | `components/ui/` 手写 UI | 旧界面（固件已不调用，只作对照） |
| **`p4_sim_gen`** | **`generated/ui_p4/` 生成的 UI** | **验证 AiDoGUI 导出的结果** |
| **`p4_sim_player`** | **`components/player/` 代码绘制的播放页**（2026-12-07 21:2x 新增） | 画布丢失后，界面改为代码写 ⇒ 用它迭代布局 |
| **`p4_sim_compare`** | **出厂 demo（ref 原代码）+ 我们复刻版**，右上角按钮切换（2026-12-07 21:3x 新增） | **复刻时逐像素对看**，别靠文字描述和记忆 |

### 对照器 `p4_sim_compare`（★ 复刻的正确做法）

把 `ref/.../gui_music/` 的**原始三个 .c + 素材**直接编进模拟器，配 `sim/ref_stub/`（5 个桩：
`board.h`、`audio_player.h`、`esp_err.h`、`esp_log.h`、`stub_impl.c` 里的假播放器状态机），
再用 `sim/main_compare.c` 起一个窗口，**右上角按钮切换**出厂/复刻两版。

```powershell
$env:PATH = "C:\msys64\mingw64\bin;" + $env:PATH
cd sim\build
cmake --build . --target p4_sim_compare -j 8
.\p4_sim_compare.exe        # 0=出厂，1=复刻
python sim\shot.py --window "p4 compare" -o design\cmp_ref.png
```

**它已经抓出两条我自己编错的细节**：
1. 出厂会按低音把封面放大 `lv_image_set_scale(cover, 256 + spectrum[i][0])`（1.00–1.30×）；
   不缩放的话封面比圆盘小一圈，柱脚露出一圈白环。
2. 我在圆盘上加的"唱片纹内圈"**源码里没有**——对照器一跑就露馅。

⚠️ 两边都定义 `img_lv_demo_music_*`（我们那版素材是从 ref 拷的）⇒ **对照器只用 ref 的一份素材**，
我们的 `player_page.c` 里保留 `LV_IMAGE_DECLARE` 声明即可。

```powershell
$env:PATH = "C:\msys64\mingw64\bin;" + $env:PATH
cd C:\Users\Admin\Desktop\p4_desktop\sim\build
cmake --build . --target p4_sim_gen -j 8      # 编译
.\p4_sim_gen.exe                               # 运行（窗口标题 "p4 generated ui (AiDoGUI export)"）
python C:\Users\Admin\Desktop\p4_desktop\sim\shot.py --window "p4 generated ui" -o C:\Users\Admin\Desktop\p4_desktop\design\gen.png

# 代码绘制的播放页（窗口标题 "p4 player page (code)"）
cmake --build . --target p4_sim_player -j 8
python C:\Users\Admin\Desktop\p4_desktop\sim\shot.py --window "p4 player page" -o C:\Users\Admin\Desktop\p4_desktop\design\player.png
```

- 依赖：**MSYS2 mingw64**（`C:\msys64\mingw64\bin` 必须在 PATH 里，否则找不到 gcc/SDL2）
- `SDL2.dll` 由 CMake 的 POST_BUILD 自动拷到 build 目录
- `sim/shot.py` 用 `PrintWindow` 截图，**不抢焦点**，可以后台截

### ★ 环形频谱的定稿参数与对称方式（2026-12-08，用户逐项试听确认）

**几何 / 结构**
| 项 | 值 | 说明 |
|---|---|---|
| 段数 | **24**（12 根数据 × 2） | 40 段实测 17~66ms，24 段 14.3ms |
| 对称 | **中心对称 `idx = i % 12`** | 3 号方案；用户对比 2（竖轴镜像）/4（斜轴 45°）后选定 |
| 基座 / 最大伸长 | **82 / 72** | 82 就是 lv_demo_music 小屏的 `BAR_REST_RADIUS` |
| 起 / 落 | 0.92 / 0.41 | 快落才有"打点"对比；放慢回落反而削弱打点 |
| 低频脉冲 band0/band1 | 120 / 68 | |
| 静止门槛 | 20 | 低于此归零；30 太干净、12 太亮 |
| 重排过渡 | 5 帧 | demo 原值 20 帧（0.66s）会把鼓点磨平 |

**★ 三个必须记住的坑**

1. **`D_MAX_AMP` 改了不等于柱子变长**：`demo_build_radii` 里原来写死 `76/255` 换算，
   最大增量只有 76×360/512 ≈ 53，而颜色分档的跨度用 `max_len`(72) ⇒ 比值最高 0.74，
   **最高一档颜色永远出不来，整体偏蓝**。现在改成按 `max_len` 反推系数（`k=(max_len*512+180)/360`），
   最大增量 ≈ 71，色档计数从 8/16/0 变成 6/8/10。
2. **没信号时必须一颗柱都不画**：环是 24 个"从圆心到 r 的楔形"，bands 全 0 时 r=base=82，
   24 个楔形拼成半径 82 的实心盘 ⇒ 静止界面留一圈矮柱（用户："没放歌时还有柱子，但静态"）。
   现在四个频带全 0 持续 6 帧（≈0.2s）就直接 return，环区域透明。
3. **每根柱的"固定长短差"必须随能量缩放**：否则静止时基座被拉成 61~102，露出参差残柱。
   现在 `jit_scale = sum/2`（上限 100），sum=0 时无抖动。

**★ 对称方式与旋转的关系**
- 环有"重排"（每两拍循环移位一格）。**中心对称下移位读作"转 15°"，竖轴镜像下读作"晃"**。
- 用户选 3 号，正是因为它有"一直在旋转"的感觉。
- 安静时另有慢转（`bar_rot`）：条件必须是 **`sum > 0 && sum < 90` 且持续 12 帧**。
  只用 `< 90` 会一直转（低频长期低于 100），只用 `sum == 0` 时又因为基座被封面挡住而看不见。

**六种对称速查**（24 段，全部 24 个三角形，帧率相同）
| 编号 | 对称 | 代表索引 | 谁和谁相等 |
|---|---|---|---|
| 1 | 无对称 | `i` | — |
| 2 | 竖轴镜像 | `min(i,(24-i)%24)` | 1点=11点、3点=9点 |
| 3 | **中心对称** | `i % 12` | 1点=7点、3点=9点 |
| 4 | 斜轴 45° | `min(i,(18-i)%24)` | 12点=9点；**且必须停用重排**（循环移位会破坏斜轴配对）|
| 5 | 90° 旋转 4 重 | `i % 6` | 每 90° 重复 |
| 6 | 万花筒 | `min(i%6,6-i%6)` | 4 重 + 镜像 |

★ 2 和 3 在 **3 点/9 点 这条线上完全一样**（180° 本来就让它们相等），只在其余槽位的**配对方式**上不同，
所以初看会觉得"两种一样"——对比时必须用**上下差异明显**的数据才看得出。

⚠️ **模拟器不能用来测性能**：
- PSRAM 在模拟器里是普通内存，带宽和延迟完全不是一回事
- 没有 DSI 扫描、没有 cache 争用
- **帧率/CPU 占用必须在板子上测**（`fps_task` + `touch_probe_task` 就是为此加的）

⚠️ **模拟器也不加载板级驱动**：`board_display_init()` / `board_touch_init()` 不会执行，
所以背光、触摸、DSI 时序在模拟器里都验证不了。

（2026-12-07 01:26 实跑：三条全通 —— 画布 `transaction: null`、build 成功 1.14MB / 余 82%、COM7 在。）

**如果第 1 条报 `PROJECT_SESSION_MISMATCH`** ⇒ AiDoGUI 没开，或它重启过（session.json 会重新生成，`tools/aidogui.py` 会自动重读）。
**报 `AI_TRANSACTION_PENDING`** ⇒ 上一轮有未接受的事务，需要用户在 AiDoGUI 里点「接受」或「撤销」。

### 改画布的最短路径

| 要做 | 工具 | 备注 |
|---|---|---|
| 看当前状态 | `get_editor_state` | 拿 `revision` + `transaction.id` |
| 建组件树 | `add_component_tree` | 一次一个 root，可带 `children` |
| 改属性/样式 | `update_component` | `styles` 走样式数组，`patch` 走 properties |
| 查控件规格 | `batch_get` + `get_component_type_spec` | **不要猜属性名**（`scrollDir` vs `scrolling.scroll_dir` 就踩过） |
| 看真实渲染 | `screenshot` + `includeImage: true` | 返回 PNG，`tools/aidogui.py` 会自动存到 `design/` |
| 导出 | `project_export` | 目录必须是工程内子目录；然后按 §1.4 同步改名 |
| 收尾 | `complete_external_task` | 会弹"接受/撤销"，**用户必须点接受**才算完 |

### 每次导出后的固定动作（漏一步就编译失败）

见 `docs/HANDOFF_2026-12-07.md` §1.4 的 6 条命令：
`cp -r` 同步 → **`ui.h` 改名为 `aidogui_ui.h`** → `sed` 改所有 include（含 `"../ui.h"`）→ `idf.py reconfigure`（若文件增减）→ `build` → `flash`。

---

## ⏳ 待办：音频采样率改成固定 48 kHz（用户 2026-12-07 06:06 定的，**等他叫再动**）

**为什么现在还没改**：他正在用耳朵试听 SD 卡上的三首 44.1k WAV，改采样率会让他听到的音调变化，
搅乱判断。改动已写好又**全部撤回**，固件没有烧。

改法（已定）：
1. 删掉 `board_diag.c` / `board_diag_player.c` 里的 `board_audio_set_fs(w.rate)` 调用；
2. 换成 `if (w.rate != BOARD_AUDIO_SAMPLE_RATE) ESP_LOGW(...)` —— 只警告，不静默变调；
3. 每块长度按 **48k** 算 20ms（`48000*2/50`），不要再用文件采样率；
4. `board_audio_set_fs()` 函数**保留**，将来放 44.1k 源时仍可用；
5. 44.1k 源的正确出路是**重采样到 48k**（GMF transformer / esp_asrc），不是切 I2S 时钟。

他提到"后续会重新放歌曲"⇒ 换成 48k 素材后本来就不会变调。

---

## 构建/烧录：用 `tools/build_flash.ps1`（2026-12-07 加）

**为什么要它**：改 Kconfig 会触发全量重编（`sdkconfig.h` 变 ⇒ 所有 .c 失效），idf.py 会吐出
几千行、几 MB 的输出。这些输出一旦经过中间管道，**缓冲塞满后写端阻塞、进程不退出**，
外面看到的就是"CPU 掉到 0 却不返回"。VS Code 里点编译不受影响，因为它的输出直接进自己的终端。

脚本把 idf.py 的输出用 `*>` **直接写进 `build_last.log` / `flash_last.log`（不过管道）**，
自身只打印：错误行 + 耗时 + 产物时间戳。

```console
.\tools\build_flash.ps1                # 只构建
.\tools\build_flash.ps1 -Flash         # 构建 + 烧录（COM7 @ 1.5M）
```

实测：无改动 2.3 秒 / 改几个文件 ~30~50 秒 / 全量 ~3 分钟（ccache 命中 76%）。

**★ 改这个脚本时注意**：含中文的 `.ps1` 必须存成 **UTF-8 with BOM**，
否则 PS 5.1 按 ANSI(GBK) 读，中文乱码后会报一串"数组索引表达式丢失"的假语法错误。

### ★★★ 换/删 sdkconfig 前先清点 defaults（2026-12-11 00:4x，一晚栽两次）

**症状**：点播放键有按下反馈，但**永远不放歌**。日志只有 `ui.click: play button TAPPED`，
没有 `toggle:`，也没有 `wavui: request`。

**根因**：`CONFIG_BOARD_DIAG_ENABLE` 是关的 ⇒ `board_diag_player.c` 末尾的 `#else` 分支生效
⇒ `board_diag_player_toggle/next/prev` 全是**空函数** ⇒ 点击有反馈、什么都不做。

**怎么发生**：为修 FATFS 中文名删了 `sdkconfig`；出问题后回滚到 `sdkconfig.bak.ppa`，
而那是 **PPA 实验之前**的备份，**比 WAV 播放器还早**，里面没有播放器开关。
（`sdkconfig.bak.before40` 才是带播放器的版本，回滚时选错了备份。）

**已固化**：`sdkconfig.defaults` 末尾补了
```
CONFIG_BOARD_DIAG_ENABLE=y
CONFIG_BOARD_DIAG_WAV_PLAYER=y
CONFIG_LV_USE_PPA=n
CONFIG_FATFS_CODEPAGE_936=y   ← 别再加 CONFIG_FATFS_LFN_UNICODE，它会让板子反复重启
```
**规矩**：① 任何"换 sdkconfig / 删 sdkconfig"操作前，先 diff 新旧配置，列出**丢失的 =y 项**；
② 手改过的项一律补进 `sdkconfig.defaults`；③ 回滚时确认备份的**日期晚于**你要保留的功能。

### 为什么是 32 根（2026-12-11 补的判据，之前只有"最终采用"四个字）

**结论：32 根保留，不动。** 依据三条，都可量化：

| 柱数 | 格位宽（1008/N） | 柱宽（×0.7） | 观感 | 实测/估算 fps |
|---|---|---|---|---|
| 24 | 42 px | 29.4 px | 太粗，像普通柱状图 | ~45 |
| **32（当前）** | **31.5 px** | **22 px** | **与 24 px 正文同尺度，粗壮清晰** | **41（实测）** |
| 40 | 25.2 px | 17.6 px | 开始像"条" | ~33（估算） |
| 48 | 21 px | 14.7 px | 细条（接近 SpectraLab 50 根的观感） | ~26（估算） |

1. **帧率够用**：41 fps（≈24 ms），这类动效 24 fps 已顺滑；提根数只会把 fps 换到 33/26，**代价大于收益**。
2. **尺度对齐**：22 px 柱宽 ≈ 24 px 正文字高，画面元素尺度一致；40 根以上会明显细于文字。
3. **信息无损**：`SPEC_BINS=48` → `N_BARS=32`，插值比 1.5:1，相邻柱差异仍可辨；**超过 48 根才是插值造出来的假细节**（柱数上限 = 频带数）。
4. ★ 真正拖后腿的不是根数，是**折线模式**（20 fps / 48 ms，双 pass 辉光描边），要提速就动它。

### ★★★ 为什么 S31 上加速有效、P4 上无效（2026-12-12 00:1x，soc_caps 核对）

**不是"P4 太强不需要加速"，是"P4 缺了合适的加速器"：**

| 芯片 | `SOC_DMA2D_SUPPORTED` | `SOC_PPA_SUPPORTED` | 实际表现 |
|---|---|---|---|
| **ESP32-S31** | **1** | 1 | 两个都有：小图元走 DMA2D、大块走 PPA ⇒ 用户实测提升很大 |
| **ESP32-P4** | **无** | 1 | **只有 PPA**（重、配置开销几十 µs）⇒ 小图元负优化（实测 14.75→15.22 ms） |
| ESP32-S3 | 无 | 无 | 只能 LCD_CAM/GDMA 并行刷屏 |

**结论（替换掉之前"P4 本身够强"的说法）**：
- P4 的 PPA 只对**大块搬运/缩放/混合**有意义；我们的 UI 是文字+小色块+图标，**用不上**；
- 硬件上 P4 没有 DMA2D，软件绕不过去 ⇒ **当前界面不开 PPA 是硬件决定的，不是调优问题**；
- 反过来：**若哪天界面变成"大图/封面/视频"为主，PPA 才值得重新评估**（见 §18）。
