# PC 监控页 · 当前进度（2026-12-28）

## 需求已定

- 指标：CPU 占用%、GPU 占用%、内存（已用/总）、磁盘（所有固定卷：每卷已用/总量/剩余），外加 GPU 温度、CPU 温度、GPU 显存；不要历史曲线/每核/网络/Top 进程。
- 入口：首页新增方块；1s 刷新；离线整页变暗、保留最后数值。
- 风格：像素 + 爱弥斯元素；英文标签；1024×600；深蓝黑底 + 洋红/青蓝/琥珀/薰衣草/粉白。
- 流程：先 Web 稿 → 模拟器 → 以后接 PC 采集脚本并上板。

## 设计定稿（`design/pc_monitor_v3.html`）

布局：顶栏 44（PC VITALS // REMOTE TELEMETRY + 主机名 + LINK ONLINE + 时钟）；左领航员栏 216（UNIT // AEMEATH、200×200 像素小人、ONLINE//SYNC 1s、HOST/UPTIME/LAST PKT）；右侧 2×2 卡片 372×235；脚注。

四张卡最终形态：

| 卡 | 形态 | 数据驱动 |
|---|---|---|
| CPU | **心形声痕**（17×15 像素格）：外荧光边 + 白色卷曲内线 + 中轴星芒 + 左侧缺口 + 2 格尾针；心核由内向外点亮 | 负载 <45% 常态青白；45–81% 开大左蓝紫/右洋红；≥82% 充满金→洋红渐变；80°C 以上 TEMP 转琥珀 |
| GPU | **火焰**（13×13 像素格，弯钩焰尖）：白热芯→金→橙，外缘暗红，8 阶暖色带 | 占用% 自下而上填充；温度显示在 TEMP 标签（≥80°C 转琥珀） |
| MEMORY | **4 根 DIMM 内存条**（每根 8 格，金手指点阵） | 32 格按内存% 自下而上填充，填充中的条亮边框 |
| DISK | **两个硬盘位槽**（边框+左侧色条+LED+16 块粗条） | C/D 各卷百分比、已用/总量、FREE、总已用；C≥90% 琥珀告警，低于 90% 回粉白 |

- 像素小人：`design/pc_assets/aemeath_idle.gif`（常态）、`aemeath_busy.gif`（高负载，GPU≥70 或 CPU≥86 切换）；素材来自 `Desktop/爱弥斯素材`（200×200 透明底 GIF）。
- 字体：Silkscreen（`design/pc_assets/silkscreen-*.woff2`，来自 Google Fonts）。
  - **大数字定稿：Silkscreen 48px bpp1**（2026-12-28，用户选定「Silkscreen 系」）。根因：Silkscreen 是 8px 网格字体，52px 放不开整数倍（6.5 倍）⇒ 像素块 6/7px 不均 + 4bpp 抗锯齿，数字「4」糊成实心块。改 48px（×6 整数）bpp1 后块均匀、无灰边。
    - 生成：`pcmon_s_48.c`（Silkscreen-Bold 48 bpp1 数字，默认）、`pcmon_sr_48.c`（Silkscreen-Regular 48 bpp1 数字，`--numfont silkr`，4 的结构更敞开）、`pcmon_n_75.c`（Jersey25 75px bpp1，`--numfont jersey`，备选）。实高均按底对齐（CPU/GPU 底 cy+115，MEM 底 cy+107）。
    - 「%」字形：Silkscreen 自带的 % 本来就是「工」状块（Bold/Regular 24/32 位图实查），所以「%」保留 `pcmon_n_pct.c`（Jersey25 28px bpp1，实高 18px）。
    - Web 稿 `pc_monitor_v3.html` 仍是 Silkscreen 52px（浏览器矢量渲染，无 bpp 问题），上板前需统一为 48px。
- Web 稿带演示扫描：默认约 26s 从 4%→100%→4%，四卡全动；`?freeze=1&cpu=…&gpu=…` 可定格；`?gpu_mode=flame|fin|fan|orb` 可看备选 GPU 形态（默认 flame=定稿）。

## 模拟器（本轮已做）

- 目标：`sim/build/p4_sim_pcmon.exe`（源码 `sim/main_pcmon.c`；字体 `sim/pcmon_fonts/`：小字 9 个 Silkscreen 字库 + 大数字 `pcmon_s_48.c`（默认，Silkscreen-Bold 48 bpp1）/`pcmon_sr_48.c`（Regular 48 bpp1）/`pcmon_n_75.c`（Jersey25 75 bpp1 备选）+ 百分号 `pcmon_n_pct.c`（Jersey25 28px bpp1）；小人 `sim/pcmon_sprite.h` 两张 200×200 RGB565 首帧）。`--numfont silk|silkr|jersey` 切大数字字体。
- 运行：
  - `sim\build\p4_sim_pcmon.exe` 交互预览，自动 150ms 扫 4%→100%→4%（四卡全动）；
  - `--shot out.bmp [--delay ms]` 截图（默认 1.6s）；`--freeze` 停在初始值。
- 已验证截图：`design/sim_pcmon_init_1024.png`、`sim_pcmon_scan_1024.png`（~12s）、`sim_pcmon_peak_1024.png`（~14s，CPU 100/GPU 86/MEM 61/C96/D45）。
- 与 Web 稿的已知差异：小人用首帧静态图（不播 GIF 动画）；卡片为直角矩形（未做切角）；无径向背景微光；其余坐标/字号/配色/仪表一致。

## PC 端采集脚本（2026-12-28 已落地）

`tools/pcmon/pc_monitor.py`（+ `requirements.txt` / `run.bat` / `README.md`）：每 1s 采集 → `GET http://<PC-IP>:8765/metrics` JSON（`/health`）。

| 字段 | 来源（本机实测） |
|---|---|
| `cpu.pct` | `psutil.cpu_percent`（窗口=采样间隔） |
| `cpu.temp_c` | LibreHardwareMonitorLib（pythonnet，`lhm/` 本地解压 v0.9.6）：`CPU Package` → `Core Max` → `Core Average`。**已装 PawnIO 2.2.0**（官方签名 `CN=namazso.eu`，`-install -silent`，`ROOT\PAWNIO\0000` OK）⇒ 已出数、`sources.cpu_temp="lhm"`：空闲 36℃，50% 负载 76→81℃，降温 62℃（实证）。★ NVIDIA App 浮窗的 CPU 温度来自它自带的 `FrameViewKMD.sys` + `FvSvc`（FrameView SDK `eCPUPkgTemp`），DLL 只导出 `fv_QueryInterface`，脚本用不上；ACPI TZ00 恒 27.9℃ 弃用 |
| `gpu.*` | NVML `nvml.dll`（`nvmlInit_v2` / `GetUtilizationRates` / `GetMemoryInfo` / `GetTemperature`），退路 `nvidia-smi`；本机走 nvml。实测 used 2.1 GB、total 16311 MiB=15.9 GiB、temp 38℃ |
| `mem.*` | `psutil.virtual_memory`，used=total−available（同任务管理器）；实测 31.7 GB / 15.0 used |
| `disks[]` | `psutil.disk_partitions(all=False)` 仅 `fixed` 卷 + `disk_usage` + `GetVolumeInformationW` 卷标；实测 C 200.1 GB 93% / D 731.1 GB 41% |
| `host/os/uptime_s` | hostname / winreg EditionID+`platform.win32_ver`（Windows 11 Pro）/ `time.time()-psutil.boot_time()` |

- 实测稳态 `sample_ms` 10~30ms；`/metrics` 响应 1ms；时间戳 1s 递增 ✓。
- GPU 显存总量=15.9 GiB（NVML 驱动可见值），板端若要对齐设计稿「16.0 GB」需取整展示。
- 本地 `.venv/`（psutil 7.2.2 + pythonnet 3.2.1）与 `lhm/`（LHM 0.9.6 解压）不入 git，`.gitignore` 已屏蔽；换机按 README 重建。

## 板端移植规划

见 `docs/PC_MONITOR_PORT_PLAN.md`（两边数据入口映射表、首页第 6 块、net_pcmon + ui_pc 组件、flash/RAM 预算、实施顺序）。

## 待做（等用户发话）

1. PC 端：决定是否安装 PawnIO 驱动（<https://pawnio.eu>）以启用真实 CPU 温度；防火墙放行 8765 端口（`netsh advfirewall firewall add rule ...`）。
2. 板上落地：新页面 + 首页方块入口 + 手势返回 + 文字/图形字库与 flash 预算（固件余 ~505KB，需评估）；板端 HTTP 拉 `/metrics`（WiFi）并映射到卡片/离线变暗。
3. Web 稿 `pc_monitor_v3.html` 大数字 52→48 同步。

## 板端实现落地（2026-12-28 06:20）
- 首页画布：6 块重排（音乐92/开源榜236/AI榜380/热搜524/**PC监控668**/设置812，y=326，120×120 gap24）；`blkPC`(#22c8d8)+`symPC`("PC" 60px)+`lblPC`("监控" 16px)；`glyphPool16` 追加监控；导出 rev3 已由用户接受 → 同步 `generated/ui_p4`（`ui.h`→`aidogui_ui.h` + include sed）；字体 16px otf 15,767→17,599B、60px ttf 22,438→32,836B。
- 新组件 `net_pcmon`（`pcmon_net.c`，Kconfig：PCMON_HOST=192.168.1.2 / PORT=8765 / POLL_MS=1000 / OFFLINE_MS=3000）：纯 HTTP GET /metrics，页面可见才轮询（`pcmon_net_set_active`），轻量 range JSON 解析，互斥快照 + seq + age_ms；`main.c` 绑 `blkPC`→`pcmon_open_cb`→`ui_pc_show_from_cb()`，`ai_rank_start()` 后 `pcmon_net_start()`。
- 新组件 `ui_pc`（`ui_pc_page.c` 由 `sim/main_pcmon.c` 经 `tools/build_ui_pc_page.py` 移植；11 个 Silkscreen/Jersey 字库；`sprites.bin` 330,915B = idle 7 + busy 8 帧 LZ4 block，`pcmon_sprites.c` 自带解压，110ms/帧；心形/火焰/背景 canvas 放 PSRAM `EXT_RAM_BSS_ATTR`，小人帧缓冲 PSRAM 80KB）。离线：遮罩 alpha150 + LINK OFFLINE + OFFLINE//HOLD + LAST PKT OFFLINE，保留最后数值；首次无数据 `--` 灰态；`temp_c=null` → `TEMP N/A`；CPU 温度≥80/磁盘≥90 琥珀。
- 固件：`p4_desktop.bin` = **0x5e2ff0 = 6,176,752 B**，分区 6,291,456 → **余 0x1d010 = 118,800 B（1.8%）**（方案 A 双态全动画刚好塞进）；已烧 COM7（写 6,172,672B，Hash verified）；启动日志 PASS：显示/触摸/ES8311/WiFi/SNTP(2026-12-28 06:19)/bili OK。
- 待验：真机点首页 PC 方块 → `ui_pc: pc page built` / `net_pcmon: online: ...` 日志 + 画面核对（离线/恢复/小人动图/心形三态）。

## 小字整体放大（2026-12-28 06:30）
- 用户反馈板端「很多字母偏小」→ 在模拟器先调：Silkscreen 小字整体上调 —— 原 r_8/9/10/11/12 → **r_13/14/15**，b_13/14/15/16 → **b_16/17/18/19**（9 个字体合并成 7 个：r13/r14/r15/b16/b17/b18/b19；大数字 s_48 与 % n_pct 不变；ink 高度从 5~7.6px 提到 8.2~12px）。
- 配套布局改动（sim/main_pcmon.c 同步到 tools/build_ui_pc_page.py 生成的板端页）：顶栏副行字体 r14、标题分隔线起点 360→436、链接 chip y+5、左栏 UNIT/CH-01 用 r13、状态带在线文案缩成 `ONLINE // 1s`（离线 `OFFLINE // HOLD`）、温度 chip 高 22→24 文字 y+2、VRAM 行字体 r13 值 x0+60/进度条 x0+190、BAY 文案去掉「· SSD」、CPU 卡脚注去掉右侧「1s SAMPLE」（避免与 SOUND MARK 重叠）、页脚右标签宽 240。
- 模拟器截图：`design/sim_pcmon_bigfont_1024.png`；板端重新生成并烧录：bin `0x5e3f00` = 6,176,512 B，余 **0x1c100 = 114,944 B（1.8%）**。

## SD 挂载回归修复（2026-12-28 06:40）
- 现象：字体放大版烧板后 `board.sd: 挂载失败 (ESP_ERR_NO_MEM)` → `tinyusb_msc: Failed to allocate memory for MSC storage`；第二次起 `SD_HOST: slot is not available`，SD 图标 `no-card` 不恢复。
- 根因：① 内部 DMA RAM 太紧（挂载时不足 `heap_caps_aligned_calloc(4, sizeof(msc_storage_obj_t≈2×8KB buf+...), MALLOC_CAP_DMA)`）；② `host.deinit` 是 dummy（esp_hosted 占控制器），slot0 只 add 一次；原代码每次 mount 都再调 `sdmmc_host_init_slot`，首次 MSC 失败后 slot 留在控制器里 ⇒ 重试永远 `slot is not available`（热插拔重挂也会踩）。
- 修复：`net_pcmon` 任务栈改 `xTaskCreateWithCaps(MALLOC_CAP_SPIRAM)`（省 5KB 内部）、`s_rx[4096]`/`tmp` 移 PSRAM；`ui_pc` 小静态数组（s_hcells/s_white/s_all4/s_outer/s_fl_r,c/star_buf）改 `EXT_RAM_BSS_ATTR`（~4KB）；`board_sd.c` 加 `static bool s_slot_ready`，slot 只 init 一次，后续只 `sdmmc_card_init`+挂载（失败重试/热插拔可恢复）。
- 验证（06:39 启动日志 `design/boot_fix.txt`）：`SD storage registered to MSC, mounted at /sdcard`、`TinyUSB MSC driver installed`、`board.sd: card inserted -> mounted`、wavui 扫描 13 首 OK。

## 小人动画刷新实测（2026-12-28 06:50，真机 COM7）
临时测量固件（测完已 revert 并烧回正式版 0x5e3f00）：`ui_pc` 内给 `pcmon_sprites_decode` 计时 + 挂 `LV_EVENT_RENDER_START/READY` 按「本周期是否含 sprite invalidate」分类统计；并设置**数据冻结窗口**（建页后 10–38s 不更新数据）拿干净的纯小人帧。日志 `design/pcmon_prof.txt`（首轮）/ `design/pcmon_prof2.txt`（分类轮）。
- **纯小人帧（冻结窗口稳态，45 帧/5s = 9.0–9.2 fps，节拍 110ms 无掉帧）**：
  - `pcmon_sprites_decode`（LZ4 解压 80KB→PSRAM）：**avg 1.95 ms / max 2.13–2.25 ms**
  - LVGL 渲染+flush 一帧（RENDER_START→READY，200×200 区域、50 行分块 partial）：**avg 3.27–3.41 ms / max 3.59–6.08 ms**
  - 合计 **≈5.3 ms/帧**，占 110ms 帧周期约 5%；9fps 下每秒 ~48ms。
- **正常运行（每秒数据更新）**：sprite-render avg 4.0–4.7 ms（与数据帧合并时 max 13.3）；`other` 周期 avg 14–20 ms / **max 56–79 ms**，4–6.6 次/秒 —— 其中每秒 1 次 ≈56ms 是整页数据刷新帧（多 label + heart/flame canvas），其余是 `LAST PKT x.xs AGO` 文本每 250ms 更新导致的 4 次/秒小刷新。
- 进页瞬态：首帧 decode max 30 ms、render max 128–198 ms（首建页+首次数据）。
- 结论：**小人刷新不是瓶颈（5.3ms/110ms），无需为此开 PPA 或做脏矩形优化**；若以后要省，优先处理每秒 56ms 的数据刷新帧（如 LAST PKT 文案降到 1Hz 更新）。

## 硬盘位槽切角对齐网页稿（2026-12-28 07:10）
- 现象：网页稿 `.bay` 有 `clip-path: polygon(7px 0, 100% 0, 100% calc(100%-7px), calc(100%-7px) 100%, 0 100%, 0 7px)` —— **左上 + 右下各 7px 斜切**，左侧还有 4px 盘位色粗条；模拟器/板端原来只是直边矩形，没切角 → 与设计不一致。
- 实现（`sim/main_pcmon.c` 的 `bay_cut_paint/bay_cut_create`，并经 `tools/build_ui_pc_page.py` 同步到板端）：每个 bay 叠 2 个 8×8 canvas（TL/BR，`s_baycut_buf[2][2][64]`，板端放 PSRAM BSS）；TL 切掉 `px+py+1<7` 的三角、其余按 x<4→dc 条 / y<2→上边框 / 填充色；BR 切掉 `15-rx-sy<7`、其余 x/y≥6→边框。`bay_cut_paint` 带颜色 memo，仅在 warn/色变时重画。
- 第一版曾用「4 单位宽 dc 斜带」画斜边，视觉上像把角封成实心三角（用户："你怎么封口了呢"）→ 改成只做三角剪裁、让 4px 条与边框沿斜边自然收口，细斜边与网页稿一致。
- 验证：模拟器截图 `design/sim_pcmon_baycut2.bmp` + 放大 `cmp_sim2_bayC_left/right.png` 对照网页稿 `cmp_web_bayC_left/right.png`；板端重新生成 `ui_pc_page.c`、编译 0x5e4200（余 114,176B）、已烧 COM7 并 boot_log PASS（SD 13 首）。

## 内存 DIMM 金手指对齐（2026-12-28 07:14）
- 用户反馈「紫色横条和底下黄点没对齐」：模拟器原来金手指是 8 个 `w=4, step=7` 从 x=6 起 → 只铺到 x=58，比紫色条（x=8..61，宽 54）右端差 3px、左右不对称。
- 按网页稿 `.dimm::after`（padding box left/right 4 → x=6..64；bottom 2、h=4 → y=60..63；`repeating-linear-gradient(3px 金 + 2px 缝)`）改为 **12 个 w=3 step=5 从 x=6 起、y=60 高 4**、ea `0xc9a85c` opa 217 ≈ .85。金手指比紫条左右各宽 2px（与网页稿一致、左右对称）。
- 同步生成脚本 → 板端重新生成、编译 0x5e4200（余 114,176B）、烧 COM7，启动日志 PASS。截图 `design/cmp_sim_mem2.png` 对照 `design/cmp_web_mem.png`。

## 内存 DIMM 内部居中修正（2026-12-28 07:19）
- 用户反馈「方框里的东西偏右」：实测模拟器截图（y=470 像素扫描）dimm1 外框 278..347（内 280..345），紫色条 288..341 → 左距 8 / 右距 4 ⇒ 偏右 2px。
- 根因：LVGL 子对象坐标相对父 **content 区**（border 2px 之后）。紫条写 x=8（应为 6）、金手指写 x=6 起（应为 4），都会整体 +2。
- 修正：紫条 x 6（54 宽居中：6+54+6=66）；金手指 x 4 起、12 个 w3 step5（58 宽居中：4+58+4=66）、y 58（外框 60..63，底部距边框 2px）。实测改后：紫条 286..339（左右 6/6）、黄点 284..341（左右 4/4）。同步生成脚本 → 重生成板端 → 编译 0x5e4200（余 114,176B）→ 烧 COM7 → boot PASS。截图 `design/cmp_sim_mem3.png`。


## 内存类型动态化（2026-12-28 07:27）
- 用户指出「我的内存是 DDR4」：原来 MEMORY 卡右上角的 `DDR5` 是写死的 demo 字符串（已确认本机实为 **DDR4 3200 2×16GB / 4 槽**）。
- 采集：`pc_monitor.py` 新增 `_mem_hw()`（启动时一次 CIM：`Win32_PhysicalMemory.SMBIOSMemoryType`（26=DDR4, 34=DDR5…）+ Capacity/Speed + `Win32_PhysicalMemoryArray.MemoryDevices`），并入 `mem` 对象：`type: "DDR4"`、`speed_mhz: 3200`、`sticks: 2`、`slots: 4`、`stick_gb: 16.0`（已实测 `--once` 输出）。
- 板端：`pcmon_snapshot_t` 加 `char mem_type[8]`，`pcmon_net.c` 解析 `mem.type`；`ui_pc` 的 `DDR5` 标签改为动态 `s_lbl_memType`（sim 的 demo 字符串改为 "DDR4"，生成脚本同步）；空值时显示 `--`。规格 JSON 见 `tools/pcmon/README.md`。
- 澄清：CPU/GPU 型号本来就是动态的（`cpu.name` 来自注册表 `ProcessorNameString` 清洗 → i5-14600K；`gpu.name` 来自 NVML → RTX 5060 Ti）；只有 DDR 类型与 4×8 格子数此前是写死的设计常量。

## 心形声痕三态动效 + 星芒/细节修正（2026-12-28 21:10，已上板）
- 普通（CPU<45%）：外圈两个白点从顶部中缝 (2,8) 同时出发沿左右轮廓走到尖底 (12,8) 会合循环（4s/圈）；内层白线小心形静止；右上（中缝为中心两侧）粉晕 pink_top()。
- 中载（45–81%）：白点 2s/圈；内层白线心形本体按格子波前由内向外扩散 2.8s/轮；中档配色 split_grad() 横向蓝→紫→品红→粉渐变+上亮下深。
- 高载（≥82%）：白点 1s/圈；扩散 1.4s/轮；暖粉配色。
- 细节：白点改为**逐格贴合 rim**（1 格宽 × 2 格长，历史 lround 偏右下 1px + 斜向插值离线问题一并消除）；星芒按档位染色（普通 #d8f4ff / 中载 #efe8ff / 高载 #fff2e2，星心混白 30/30/38%、星臂混底 10/10/6%）；中轴点线收窄到 r2..10（r11 归外圈，消掉心尖上方 50% 透明灰格）；P_INNER 纳入点亮排序（满负载无暗格）。
- 移植：`tools/build_ui_pc_page.py` 生成 `components/ui_pc/ui_pc_page.c`，补 `tick_anim_cb`（40ms，`s_anim_t += 0.04`，离线冻结）、page_build 初始 paint + `s_anim_t=0`、page_destroy 删定时器。
- 固件：`p4_desktop.bin` 0x5e5010 = 6,181,904 B，余 **0x1aff0 = 110,576 B（2%）**；烧 COM7，boot_log PASS（SD mounted、net_pcmon task started）。

## 板端 PC 页「时不时掉线」排查与修复（2026-12-28 23:40）
- 排查：PC 侧实测 15s × 74 次拉取：**0 错误、响应 max 24.4ms/avg 3.3ms、采样间隔 1.00s（max 1.01s）** ⇒ PC 服务与网络稳定；问题在板端探测链路。
- 根因（三条叠加）：① WiFi 默认 `WIFI_PS_MIN_MODEM` 省电，收包按 DTIM 唤醒，偶发几百 ms 延迟；② 每次请求 `keep_alive_enable=false` 要重新 TCP 握手，碰上延迟更容易超时；③ `PCMON_TIMEOUT_MS=700` 偏紧，且轮询循环是「抓取 + 固定 vTaskDelay(1000)」，一次 700ms 超时会把节拍拖到 1.7s；**连续两次超时**（~2.4s 无成功）+ 3s 离线阈值 ⇒ LINK OFFLINE 闪一下。
- 修复（`components/net_pcmon/pcmon_net.c`）：页面可见期间 `esp_wifi_set_ps(WIFI_PS_NONE)`、退页恢复原模式（`esp_wifi_get_ps` 记录）；HTTP keep-alive 打开（idle 10s / interval 2s / count 3）；超时 700→**1500ms**；轮询改固定 1s 节拍（扣除本次抓取耗时，最低 50ms）；PC 侧 `pc_monitor.py` 的 `Handler.protocol_version="HTTP/1.1"`（Content-Length 已有）以支持 keep-alive。
- 固件 0x5e5190 = 6,181,264 B，余 0x1ae70 = 110,192 B（2%）；已烧 COM7、boot PASS；PC 服务已用新版重启（实测 HTTP/1.1 200 + Content-Length）。

## 重启后连不上：DHCP 换了 IP → 加 UDP 信标自动发现（2026-12-28 23:55）
- 现象：开着 VPN 重启 PC 后板端 PC 页一直离线。
- 实查：`Get-NetIPAddress` 以太网变成 **192.168.1.12/24**（原 192.168.1.2 已被别的设备占用，ARP `1e-a0-64-5f-c3-92`）；VPN 适配器 `Meta 198.18.0.1/30`；8765 服务在跑、防火墙规则 `pcmon 8765`(Any) 在。板端 Kconfig 写死 `192.168.1.2` ⇒ 打到了别的设备。VPN 本身不是根因（192.168.1.0/24 仍走以太网直连路由）。
- 修复（动态发现，不改静态 IP）：
  - PC `pc_monitor.py`：新增 `_beacon_loop`，每 2s 向各私网接口的定向广播 + 255.255.255.255:8766 发 `{"pcmon":1,"port":8765}`（跳过 127/169.254/198.18/198.19）；实测本机 UDP 8766 能收到（源 192.168.1.12 / 198.18.0.1）。
  - 板端 `pcmon_net.c`：任务里开 UDP 8766（`MSG_DONTWAIT` 轮询，页面不可见时也在收），收到后把 `s_url` 改为 `http://<广播源IP>:<port>/metrics`，日志 `beacon: PC at x.x.x.x:8765 -> ...`；Kconfig 的 `PCMON_HOST` 退化成首次信标到达前的兜底。
- 固件 `0x5e5510`，余 `0x1aaf0` = 109,296 B（2%），已烧 COM7：`beacon: PC at 192.168.1.12:8765`。
- 附带：清掉了 flash 里残留的旧 core dump（4608B，很早以前的）；清完 boot 干净（USB 复位、无 PANIC），SD/触摸/界面 PASS。

## 播放中途停（1:24/43s 不固定）根因：内部 DMA 耗尽 → SD 读失败（2026-12-29 02:50）
- 复现日志：`sdmmc_cmd: allocate_dma_buf: not enough mem, err=0x101` → `diskio_sdmmc: sdmmc_read_blocks failed` → `wavui: fread 出错 ×3` → `fread=0 done=…` → `stream 结束`（s_stop=0）。不是歌/暂停逻辑问题。
- 机制：FATFS 读缓冲不满足 SDMMC 的 DMA 对齐 ⇒ `sdmmc_read_sectors` 每次读临时 `heap_caps_malloc(MALLOC_CAP_DMA)`（最小 512B）；内部 DMA RAM 长期运行后被消耗（开 25KB → 2.5h 后 12KB、min 0）→ 某次读卡分不出 → 整首提前结束。停的秒数不固定，取决于余量。
- 修复：① `spectrum_gen.c` 的 `s_rb`(32KB)+`s_hann`(8KB)+`s_bitrev`(8KB) 移 PSRAM → 开机 `internalDMA 25KB → 69KB (min 32KB)`；② `board_sd.c` 常驻 4KB `host.dma_aligned_buffer`（读卡不再动态申请，日志 `sd dma bounce buffer ready`）；③ 播放器 `setvbuf(_IONBF)` + 20ms PCM 块改 PSRAM 静态；④ 清旧 coredump 分区。
- 实测（`design/play_fix_watch.txt`）：track 13（48kHz/259s）从 21s 播到 240s 以上（218s/259s）**零 fread/sdmmc 报错**，期间 `internalDMA=69KB min=31KB`。
- 副作用观察：两次烧录后第一次启动偶发 `Guru Meditation (Store access fault)` 后自动重启，正常复位干净（待观察）。

## 中/高负载「静止的白方格」修复（2026-12-29 17:10）
- 来源：点亮排序里「最后点亮的那一格」（`idx == lit-1`）被特判成纯白 `0xffffff`（中载/高载原来分别是 0xffffff / 0xfff7e6，普通也是纯白）。CPU 稳定时 `lit` 不变，这一格就钉在原地 ⇒ 中/高载亮色背景下一眼就是静止白方块；CPU 抖动时它在那附近闪，所以「时不时能看到」。
- 修复：去掉纯白特判，改成在所属档位颜色上 `mixc(col, 0xffffff, 0.25f)` 轻微提亮（`sim/main_pcmon.c` → 生成器 → `components/ui_pc/ui_pc_page.c`）。校验：中载 60% 与高载 90% 冻结帧里心形内纯白格数 = 0。
- 固件 `0x5e55e0`（余 108,832 B）已烧 COM7，启动正常（internalDMA 69KB / min 32KB，SD 挂载 OK）。截图 `design/headfix_sheet.png`。

## 心形下半部对称化（2026-12-29 17:20）
- 用户指出心尖上方不对称。实测 occupancy：r4..r11 右缘比左缘多 1 格（行中心 8.5），顶/底中心是 8 ⇒ V 形右倾。原 r4 注释的「左侧缺口」也是这个偏置的一部分。
- 修复（`sim/main_pcmon.c` → 生成器 → 板端）：r4..r11 外轮廓按中轴列 8 左右对称：`r4 2..14, r5 2..14, r6 3..13, r7 4..12, r8 5..11, r9 6..10, r10 7..9, r11 8, r12 8`；`rimR` 白点路径镜像更新（`(3,15)(4,14)(5,14)(6,13)(7,12)(8,11)(9,10)(10,9)(11,8)(12,8)`）；尾针 stem 由 2 格改为 1 格（r13），保持整体针长仍 3 格。
- 校验：occupancy 0..14 行左右完全对称；`internalDMA` 仍充足（烧后 40KB/min31）。固件 `0x5e55e0`（同尺寸）已烧 COM7，静置后只读监听正常。截图 `design/sym_sheet.png`。

## 外轮廓缺口只在左侧（2026-12-29 17:25）
- 用户指出参考图 `ref_normal_8x.png` 的外轮廓**只有左侧**在 r4 处有一个缺口，右侧是平滑斜线；上一版对称化把 r4 右缘 16→14 也收成缺口（r3 右缘 16→r4 14 跳 2 格再 r5 14 平一行）。
- 修复：`s_outer[4] = RM(2,15)`（右缘只从 16 收到 15，之后 14/13/…/8 每行 −1 连续；左缘保留 0→2 的缺口，r5 仍 2 起）；`rimR` 去掉 `{3,15}`、`{4,14}`→`{4,15}`（20 个点）。下半仍以列 8 居中（缺口只让 r4 单独缺左 1 格）。
- 校验：模拟器 freeze 截图 0/50/90% 三档 `design/gap_*.bmp`、放大 `design/gap_90_zoom3.png`；生成器已同步 `components/ui_pc/ui_pc_page.c`（未烧录）。

## 顶部改弧形拱顶 + 内缘斜线落中缝（2026-12-29 17:30）
- 用户指出参考图顶部不是平顶：每瓣是「弧线 → 顶部小角 → 斜线下落到中缝相交」。
- 改 `sim/main_pcmon.c` 上半轮廓：`r0 = 3..5 | 11..13`（3 格拱顶）、`r1 = 1..6 | 10..15`（6 格）、`r2 = 0..7 | 9..16`（中心 c8 缺，凹点落 r3 顶）、r3 起仍全宽（0..16）；r4 仍为 2..15（仅左侧缺口）。
- `rimL/rimR` 白点路径跟着改：从凹点 (3,8) 出发，沿内侧斜线 (2,7)(1,6)(0,5)… 绕拱顶；左侧 20 个点、右侧 20 个点。
- 生成器已同步 `components/ui_pc/ui_pc_page.c`（未烧录）。放大截图 `design/top_90_zoom.png`。

## 顶部弧度按参考图量化重校（2026-12-29 17:38）
- 量法：`design/ref_normal_8x.png`(944×760) 取蓝色描边（B−R≥22）→ 每列自上而下第一个描边像素 y_top(c)；心形总宽 837px = 17 格 ⇒ 1 格 = 49.2px；网格顶 y=4。
- 结果（列 0..16 的 y_top，单位=行）：`3.25 1.95 1.00 0.28 0.08 0.22 0.75 1.61 2.48 1.59 0.77 0.30 0.04 0.14 0.71 1.73 3.01`。
  - 每瓣是一段半径 ≈4 格的 1/4 圆弧（最宽处 y≈200–230px ↔ 从顶点往下 4 行），凹点 y≈126px ↔ 顶下 2.5 行。
  - 上一版每列首行 = `2 1 1 0 0 0 1 2 3 2 1 0 0 0 1 1 2`：外缘 c0/c1/c15/c16 早 1 行 ⇒ 圆弧被压平。
- 改：`r0=3..5|11..13`，`r1=2..6|10..14`，`r2=1..7|9..15`，`r3=0..16`（c8 首行取 3 保持 V 深 3 行；参考值 2.48 介于 2/3 间）。`rimL/rimR` 同步 19 点：`(1,2)(2,1)(3,0)` / `(1,14)(2,15)(3,16)`。
- 生成器已同步 `components/ui_pc/ui_pc_page.c`（未烧录）。截图 `design/top2_90_zoom.png`。

## 左侧缺口下方补横向格 + 下半按参考图放宽（2026-12-29 17:42）
- 问题：用户问「参考图左边缺口下方要不要补一个横向方格」。重测 ref_normal_8x 左边界（每行 xmin ÷ 49.235 得列坐标，格心 c+0.5 判定）：
  `r3 0.30→c0, r4 0.00→c0, r5 1.40→c1, r6 1.67→c2, r7 2.40→c2, r8 3.35→c3, r9 4.41→c4 …`；
  竖直线段 y=280..325px（x≈80，≈列 1.6）就是「缺口」的竖边。⇒ 缺口在 r6/r7（同为 c2），其上 r5 是 c1（横向格），r4 仍全宽。
- 旧版把 r4 就收到 c2（缺口高了一行、深了一格），且下半整体比参考窄 1 格/边。改（仍以列 8 对称）：
  `r4 0..16, r5 1..15, r6 2..14, r7 2..14, r8 3..13, r9 4..12, r10 5..11, r11 6..10, r12 7..9, r13 8（单格尖）`，尾针 r14；`s_outer/s_white/s_isOuter/s_all4` 扩到 14 行（HEART_H=133 = 15 行，正好）。P_SPINE 延到 r12；rimL/rimR 重排 19 点（…(4,0)(5,1)(6,2)(7,2)(8,3)…(13,8)）。
- 生成器 `tools/build_ui_pc_page.py` 三处数组尺寸 13→14 已同步；板端 `ui_pc_page.c` 已重新生成（未烧录）。截图 `design/notch_90_zoom.png`。

## 去掉右侧缺口：严格按参考图逐行（不再镜像对称）（2026-12-29 17:52）
- 上一版把 r6/r7 设为 2..14（关于列 8 对称）⇒ 左右都出现 c2/c14 竖边，右侧也多了个缺口；用户指出参考图只有左边有缺口。
- 重新按 ref_normal_8x 实测边界逐行取整（不做对称化）：`r4 0..16, r5 1..15, r6 2..14, r7 2..13, r8 3..12, r9 4..11, r10 5..9, r11 6..8, r12 7`；
  左缘 c0→c1→c2→c2（r6/r7 竖边=缺口）→c3→c4→c5→c6→c7；右缘 c16→15→14→13→12→11→9→8→7 连续收窄无停顿。
  参考图 V 轴在列 7（r10 5..9 / r11 6..8 / r12 c7 关于列 7 对称）；s_outer[13]=0，尾针 2 格 r13/r14 列 7；rimL 20 点、rimR 21 点（补 r10 的 (10,10)/(10,9) 过渡）。
- 校验：从 `design/notch2_90.bmp` 反读 17×15 占用与上表一致；生成器同步 `ui_pc_page.c`（未烧录）。

## 中轴回列 8、只保留左侧缺口（2026-12-29 17:56）
- 上一版照参考图把 V 轴放到列 7（r7..r12 左偏），中轴点线/星链在列 8 ⇒ 下半脊柱与尖错开 1 格，看起来心是歪的（用户预览 notch2_90.bmp 发现）。
- 改回：`r4 0..16, r5 2..15, r6 2..14, r7 3..13, r8 4..12, r9 5..11, r10 6..10, r11 7..9, r12 8`，尾针 r13/r14 列 8。
  左缘 r4 c0 → r5 c2（跳两格，缺 c1）→ r6 c2（竖边）→ r7 c3…；右缘 c16→15→14→13→12→11→10→9→8 连续无停顿；r6 以下关于列 8 完全对称。
- rimL 21 点（含 (4,1) 过渡）、rimR 20 点。校验：`design/notch3_90.bmp` 反读占用一致，中轴对齐。生成器同步（未烧录）。

## 修掉心尖上方的灰色格（2026-12-29 18:00）
- 用户指 `notch3_90.bmp` 心尖上方有一格灰色（r11 c8）。根因：P_SPINE 绘制时奇数行 `opa=0.5` 与深色底混合 → 变灰；旧代码本来「中轴点线只到 r10」就是为了避开它，我在扩行时把条件改成了 `r<=12` 把灰格放回来。
- 改回 `c==8 && r>=2 && r<=10` 为 P_SPINE：r11 c8 归 P_CORE（高载 #ff2c8b），r12 c8 为 P_RIM（#ff85c5）。校验 `design/notch4_90.bmp`：r11 三格 #ff8dc5/#ff2c8b/#ff8dc5，无灰格。生成器同步（未烧录）。

## 缺口下方补回 c1 横格（按参考图逐行，2026-12-29 18:02）
- 用户问「左边缺口底下要不要补横向格」。复核 ref_normal_8x 左边界（列单位）：r4 0.00（c0）、r5 1.40（c1 格心 1.5 → 覆盖 52%，算有）、r6 1.67（c1 出局）、r7 2.40（c2 留）。⇒ 要补：r5 应为 `1..15`；缺口竖边在 r6/r7（都从 c2 起）。
- notch4 为了把中轴钉在列 8 把 r5 改成 2..15，丢了这格。现改回逐行量化：`r4 0..16, r5 1..15, r6 2..14, r7 2..13, r8 3..12, r9 4..11, r10 5..9, r11 6..8, r12 7`；尾针 r13/r14 列 7。
- 代价（与参考图一致）：V 轴在列 7，心尖/尾针比中轴点线列 8 左 1 格；脊柱点线仍到 r10（无灰格）。rimL 20 点 / rimR 21 点。校验 `design/notch5_90.bmp` 占用表一致。生成器同步（未烧录）。

## 回退：不补 c1，下半保持列 8 对称（2026-12-29 18:05）
- 用户明确：补不补那格都行，但下面不能歪。a80d317（补 c1 + 参考图逐行）把 V 轴拉回列 7、心尖偏出脊柱列 1 格 ⇒ 回退到 648402a 的轮廓。
- 结论：参考图 r5 的 c1 只有 52% 覆盖（擦边格），补它就得让下面整体左移半格才留得住缺口；在 17 列奇数网格上二者不可兼得。取「下半关于列 8 对称、脊柱/尖/尾针同列、右缘连续无缺口、左侧缺口竖边在 r5–r6 的 c2」，不加 c1。

## 火焰高载「燃烧」动效 ①②③（2026-12-29 23:20）
- 三档（GPU）：<45 静态（原样）；45–79 轻闪轻摆；≥80 全套 + 80→100 越烧越白。
- ① 白热化：tier2 时 r≤3 色阶 +2（红→橙黄）；r≤2 且 c5..7 中心格混向暖白黄（0xfff0b0→0xfffbe6，78%，不用纯白——橙+纯白会发粉）。
- ② 火舌摆动：r≥4 每行偏移 round(A·sin(ωt−0.55(r−4)))，高载 A=1.0 ω=7.5，中载 A=0.55 ω=4.5（格单位）。
- ③ 逐格闪烁：确定性 hash(i,r,c,floor(t·spd)) 亮度 ±amp（高 ±12% @12Hz，中 ±5% @6Hz）。
- 接入：模拟器 anim_cb / 板端 tick_anim_cb（40ms）在 s_gpu≥45 时推进 s_flame_t 并 paint_flame()；新增测试参数 --gpu N。
- 验证：`design/flame_tier_strip.png`（30/60/92%）、`design/flame_high_frames.png`（高载 4 帧可见摆动+闪烁）；板端 idf.py build 通过，未烧录。

## 火焰动效补 ④火星 ⑤热光晕（2026-12-29 23:26）
- 画布加高：`FL_PAD=18`（顶部 2 行给火星），`FLAME_H=115+18=133`（15 行）；火焰绘制 y 从 `(12-r)*9` 改 `(14-r)*9`；画布位置 `cy+62-18=cy+44`（在 TEMP 芯片下方 4px，无重叠）。
- ④ 火星（仅 tier2）：3 个确定性槽位，周期 0.82/0.99/1.16s，前 78% 存活；从火尖上方 q=1→0 两行，col=5..9 加 ±2 漂移（hash 周期），色 `0xffe27a→0xff6a2a` 并按 life 向底色淡出（最多 -35%）。
- ⑤ 热光晕（仅 tier2）：lmap（已亮格）4 邻接的外圈空格（含轮廓内未亮格）铺 `mix(C_PANEL,0xff5a2a, g)`，`g=(0.34+0.24*pulse)*(0.60+0.45*khot)`（≈3Hz 脉动；第一版 0.12 太暗与未亮暗格≈0.30 混同，调亮后明显）。
- 验证：`design/flame_glow_strip.png`（86% vs 92%，可见暗橙红外圈、顶部火星、白热核心）；`idf.py build` 通过，未烧录。

## 火星改为逐行上升（2026-12-29 23:34）
- 问题：原火星只在顶部 2 行（q=1→0）跳，且 3 槽叠在一起时同排并排 → 看着像「横向连续」或「凭空从顶往下掉」。
- 改：`FL_PAD 18→36`（顶部 4 行可飞），画布位置固定 `cy+44`（原 `cy+62-18`，等价不变），火焰区随之下移 18px（画布底 abs 267，VRAM 行在 282，不重叠）；
  火星 3 槽（周期 0.85/1.05/1.25s，占空比 76%）从 q=3→2→1→0 每行 1 步（约 0.16s/行），起始列 c6..8，随 life 左右漂最多 ±3 格（方向由周期 hash 定），色 `0xfff3a6→0xff8a32` 并按 life 向底色淡出 45%。
- 校验：`design/flame_sparks_seq.png`（100ms 间隔 6 帧：可见火星从火尖上方向上跑到顶）；`design/flame_card_check.png`（GPU 卡片布局不压 VRAM 条）。生成器同步，待 build/烧录。

## 火焰/心形动画顿一下的修复（2026-12-29 23:38）
- 根因：`paint_heart()` 与 `paint_flame()` 末尾各自 `lv_obj_invalidate + lv_refr_now(display)`；40ms 动画回调里两者连着跑 ⇒ 每拍同步刷新两次并阻塞定时器；再叠上每秒 1 次数据包（`pc_apply_data` 改一堆 label/样式再触发整帧）+ 精灵 100ms 帧 + 业务 250ms，刷新一挤，摆动就“顿一下”。另外动画时钟按回调次数 `+0.04s` 累加，被长帧推迟后相位落后 ⇒ 视觉冻结一拍。
- 修：① 两个 paint 只 `lv_obj_invalidate`，去掉 `lv_refr_now`（由 LVGL 主循环把心形+火焰合并成一次刷新）；② 动画时间改用 `lv_tick_get()` 真实毫秒 `fmod 3600`，长帧后相位直接追上。
- 模拟器截图模式仍正常（design/anim_fix_check.bmp，火焰区 5158 非底色像素）；固件 build 通过，未烧录。

## 动画「顿一下」的真因与根治（2026-12-29 23:50）
- 现象：板端 35fps 但每秒有一帧 render max ≈57ms（fps 里 max gap 79ms → worst 12fps）。
- 定位（临时打点）：慢帧紧跟在 `slice 3 (MEM)` / `slice 4 (DISK)` 之后；MEM 一次改 32 个 DIMM 格 + 4 个边框 + 若干 label，DISK 改 16+16 个磁盘格 + label ⇒ 单帧 invalidate 次数 > `LV_INV_BUF_SIZE=32`（hardcode 在 lv_display_private.h）→ LVGL `lv_inv_area()` 溢出直接把整屏加入刷新（`tmp_area_p=&scr_area`）→ 整屏重绘 ~57ms。
- 先做的两步（保留，仍有价值）：① paint_heart/paint_flame 去掉 lv_refr_now 合并刷新；② 动画时钟改 `lv_tick_get()` 真实毫秒；③ 1Hz 数据拆 5 片分摊到 40ms 拍（pc_apply_head/cpu/gpu/mem/disk，s_pend 快照）。
- 根治：新增 `lbl_put/bg_put/border_put/text_color_put/x_put` —— 值/颜色没变就不调 setter（`strcmp` / `lv_color_eq` / `lv_obj_get_x`），只脏真正变化的格子。临时打点已全部移除。
- 实测（最终固件，烧 COM7 只读监听）：render avg 4.1–4.5ms，**max 5.5–8.1ms**（原 avg 7.7 / max 57ms）；fps 35–37 稳定，max gap 45–48ms（原 79ms）；alive heap 21437KB internalDMA 68KB min 30KB。

## 六套 Q 版爱弥斯 + assets 分区（2026-12-30 00:15）
- 方案：原空置 `spiffs`(8MB @0xC20000) 改名 `assets`（data, subtype 0x99）；`assets/aemeath_pack.bin`（PCM2，6 组 72 帧，1,693,504 B）用 `esptool_py_flash_to_partition(flash assets ...)` 进烧录清单；板端 `pcmon_sprites.c` 用 `esp_partition_mmap` 只映射前 2MB（整 8MB 映射在 P4 上返回失败）读取，零拷贝；app 去掉内嵌 `sprites.bin`（`p4_desktop.bin` 6,185,360 → 5,856,176 B，余量约 430KB）。
- 素材归档 `assets/aemeath/{default_6cc4,happy_c4a8,excited_7aabba,busy_bc49ef,relax_35d2,sleepy_da80}.gif`；`tools/build_sprites.py`（venv: PIL+lz4）GIF→RGB565(透明合成 #0c142b)→LZ4 block→PCM2。
- 组序：0 DEFAULT 睁眼静看 16f / 1 HAPPY 举手开心(告警) 8f / 2 EXCITED 兴奋举臂(满载) 8f / 3 BUSY 活力(高载) 8f / 4 RELAX 眯眼开心(轻松) 7f / 5 SLEEPY 张望打盹(离线) 25f；全部 110ms/帧。
- 状态机（250ms 评估，`sprite_state_tick`）：离线>3s→SLEEPY；告警(温≥80 或 mem≥90 或 磁盘≥90，退阈 −5)→HAPPY；满载(GPU≥88||CPU≥92，退 80/84)→EXCITED；高载(GPU≥70||CPU≥86，退 60/76)→BUSY；轻松(GPU<25&&CPU<25，退 35/35)→RELAX；否则 DEFAULT。候选态需连续 2s（离线 3s）且切后保底 2s。离线时小人也继续播（tick_sprite 去掉 !s_online）。
- 编译通过并已烧 COM7（分区表+app+assets）；启动 alive（heap 21807KB internalDMA 68KB min30）。待打开 PC 页验证 "sprites ok: 6 groups, 72 frames" 及切换日志。

## 点开 PC 监控页崩溃（2026-12-30 00:22）
- 现象：烧完六套精灵固件后，点开 PC 页立刻重启。`idf.py coredump-info` 抓到：Crashed task `lvgl`，Panic `assert failed: spi_flash_disable_interrupts_caches_and_other_cpu cache_utils.c:114 (esp_task_stack_is_sane_cache_disabled())`；调用栈 `page_build → pcmon_sprites_init → esp_partition_mmap → spi_flash_mmap → s_stop_cache → s_stop_cache 断言`。
- 根因：`pcmon_sprites_init()` 在 LVGL 任务（触摸事件 `page_build`）里调用 `esp_partition_mmap`，需要关 flash cache，在 LVGL 任务栈上触发断言。启动时日志看不到是因为页面没打开，init 没跑。
- 修：`pcmon_sprites_preload()` 在 `app_main` 启动时（主任务）用 `esp_partition_read` 把 assets 分区前 2MB 读入 PSRAM；`page_build` 的 `pcmon_sprites_init()` 只解析内存（s_base==NULL 时只报错不碰 flash）。main.c 在 board init 后调用 preload。旧 coredump 已清。
- 验证：boot 日志 `pcmon_sprites: sprites ok: 6 groups, 72 frames`；启动后 free heap 21.4MB→19.7MB（2MB PSRAM 读入）；点开 PC 页待用户确认不崩。

## 按游戏实截重校心形形状与三态配色（2026-12-30 00:55）
- 参考：用户桌面 `Snipaste_2026-12-30_*.png` 六张（常态 00-40-07/00-39-56、大招能量充满 00-45-33/00-45-18、开大后常态 00-46-28/00-46-16），200px 级、可量化。
- 形状（按 00-40-07 蓝色描边掩码，格心判定：横向 17 列 pitch 8.76px、纵向 9.12px、中心轴 x=77.5）：
  - 实测每行：r0 3..5|11..13, r1 2..6|10..14, r2 1..7|9..15, r3/r4 全宽(0..16), r5 1..16, r6 2..15, r7 2..14, r8 3..13, r9 4..12, r10 5..11, r11 6..10, r12 7..9, 尾针 r13..r16 c8（心形 V 13 行 + 尾针 4 行 = 17 行；游戏总高 155px/宽 149px ≈ 1.04，现 151/151=1.0）。
  - 旧版（15 行）：r5 2..15, r6 2..14, r7 3..13, r8 4..12, r9 5..11, r10 6..10, r11 7..9, r12 单格尖、尾针 2 行 ⇒ 下半窄 1 格/边、V 少一行、尾针短 2 格。
  - 新几何：`HEART_H 133→151`；数组 14→18 行；`s_outer[0..12]` = 3..5|11..13 / 2..6|10..14 / 1..7|9..15 / 0..16 / 0..16 / 1..15 / 2..14 / 2..14 / 3..13 / 4..12 / 5..11 / 6..10 / 7..9，尾针 r13..r16 c8；rimL/rimR 22 点（至 (16,8)）；is_star 行 +1（r4/r7/r10 三格宽、r6/r8 中轴，星心 r7c8）；生成器三处数组尺寸 14→18。
- 颜色（采样点 4x 放大图；实截取色）：
  - 常态：顶 #feeef2 粉白 → 上中 #b1d1eb 淡紫蓝 → 中 #028ee3/#0f99e6 亮蓝 → 底 #2d91e5/#0bade7；描边青 #23d5ef→蓝 #1fa0ea。旧版整体淡冰青 #a6ebff→#f0fdff，明显偏白。
  - 大招能量充满：奶白 #fff6ec → 浅粉 #f7bfd0 → 粉 #f5b4c9/#e8a4c1；描边左黄绿 #eef09a、右粉紫 #dfb4ee、底偏黄 #f4e6a2。旧版中档是横向蓝→紫→品红→粉 split_grad，无此态。
  - 开大后常态：左上淡蓝紫 #c1badf、右粉紫 #cf91ce，中品红 #d858ba/#dd3f90，下玫红 #c3316c，描边左上粉 #f792e6 → 右青绿 #64d6d6 → 底青蓝 #4f96e5。旧版高载粉 #ff2f8e 未含此紫红态。
- 实现：`grad_v()` + NORM_CORE/FULL_CORE/AFTER_CORE + `core_col()/rim_col()`；三档内部配色改为上→下渐变；未点亮格按档着色（蓝/粉/紫）。模拟器 `--freeze --cpu 44/81/100` 截图 `design/game_vs_new.png`（上游戏、下模拟器）。固件 build 通过，**未烧录**。

## 边缘不再单独描边色（2026-12-30 01:02）
- 用户要求：边缘格不要单独描边色，直接用它附近格子的颜色。
- 改：paint_heart 中 P_RIM/P_STEM 由 rim_col() 改为 core_col(state,r,c)（同一纵向渐变色场）；删除 rim_col()。三态现在整颗心是连续渐变色块（常态 粉白→淡紫蓝→蓝；中档 奶白→浅粉；高载 淡紫粉→品红→玫红），外圈与内部无青/彩虹描边差异。
- 模拟器截图 `design/edge_states_strip.png`（44/81/100%）；生成器已同步 ui_pc_page.c，固件 build 通过，未烧录。

## 恢复仅左侧缺口（2026-12-30 01:05）
- 上一版把 r5/r6 写成 1..15 / 2..14（左右一起收）→ 心形左右对称、缺口没了。按实截逐行重测本应：
  r4 0..16, r5 1..16, r6 2..15, r7 2..14, r8 3..13, r9 4..12, r10 5..11, r11 6..10, r12 7..9, 尾针 r13..r16 c8。
  左缘 c0→c1→c2→c2（r6/r7 竖边=缺口）→c3…；右缘 c16→c16→c15→c14→c13… 连续 −1 无停顿。
- rimR 更新为 {4,16},{5,16},{6,15},{7,14}…；模拟器反读占用与上表一致。截图 `design/notchfix_strip.png`；板端生成同步，build 通过，未烧录。

## 内层白线心内缩（不顶边）+ 波纹保留（2026-12-30 01:08）
- 问题：17 行新轮廓后旧 `wl` 坐标（r2 起）在内缩后的心形里贴近外缘（r2 的 c6 紧邻 r6 边）；用户要求内层白线心不要顶到边缘。
- 改：`wl` 整体内缩并下延：`{3,5},{3,6},{4,4},{4,6},{5,4},{6,5},{7,6},{8,7},{9,7}`（左右镜像）；与边距 ≥2 格，顶弧从 r3 起；白线格 16→18 个（wlist 容量 32 够）。
- 波纹动效未动：state≥1 仍按 `1 - |d − R|/bw` 在 P_CORE/P_INNER 上叠白，Tp 2.8s（中）/1.4s（高）；模拟器 60% 两个时刻截图可见波前位置不同。
- 截图 `design/inner_strip.png`（44/60/90 与 60% 两帧波形）。生成器同步，build 通过，未烧录。

## 内白线不碰中轴 + 中轴去灰格（2026-12-30 01:10）
- 内白线（wl）去掉 {8,7},{9,7} 及镜像 → 只剩 `{3,5},{3,6},{4,4},{4,6},{5,4},{6,5},{7,6}`（左右镜像，12 格）；两侧最低 c6/c10，距中轴 c8 仍隔 c7/c9，不再贴着中轴。
- 中轴 P_SPINE 去掉奇偶行半透明（旧 `opa=(r%2==0)?0.95:0.5` + 混底色 → 奇数行变灰块）：改为实色，按档配色（常态 #eef9ff / 能量充满 #fff9ee / 开大后 #fff2fa），删掉 `opa` 变量。星链星格保持原样。
- 截图 `design/axis_strip.png`（44/60/90% + 60% 两帧波纹）；生成器同步，build 通过，未烧录。

## 心形逐格取色平滑 + 边缘沿用邻格 + 中载压深 + 整颗点亮 + 波纹加快（2026-12-30 02:38–03:22）
- 取色：三态 17×17 逐格采样表 `REF_COL[3][17][17]`（来自 `design/refcol.json`），保留原图左右不对称、局部泛白。
- 生成期处理 `build_col_tables()`：核心色 2 遍 3×3 邻域加权平滑 + 混 30% 原采样（`s_smooth`）；rim/尾针不取表，由核心格向外 8 轮扩散取邻格平均（`s_rimcol`，`rim_col()`）；中载（state1）亮端不动（lum≥219）、暗端 lum<219 压深 ×1.5（下限 150）；高载（state2）保持平滑原采样，不压深不提白。
- 点亮：state1/2 整颗心点亮（`lit = s_core_n`），state0 仍按 CPU 由下往上逐格点亮。
- 波纹周期：中载 1.8 s、高载 0.9 s（原 2.8 / 1.4）。
- ★ 根因（板端高载一直是旧对称渐变）：`tools/build_ui_pc_page.py` 生成板端初始化段时漏了 `build_col_tables();` → 板端 `s_smooth/s_rimcol` 全 0，全部退回 `grad_v` 对称渐变。已补上并校验：新 `p4_desktop.bin` 可搜到 `REF_COL`（修复前搜不到）。
- 已烧录 COM7：`p4_desktop.bin@0x20000` 写入 verified；真机日志 render ~3 ms / 37–38 fps / heap 19.7 MB 正常。

## 离线只亮 Q 版爱弥斯 + 透明精灵 + WiFi 断网自愈 + 常态粉白（2026-12-30 18:22–23:37）
- 离线整页遮罩 `s_dim` 不动；`apply_online_visual()` 离线分支加 `lv_obj_move_foreground(s_sprite)`，精灵提到遮罩之上。
- 精灵帧改 LVGL RGB565A8：`tools/build_sprites.py` 每帧输出 RGB565 + A8 透明遮罩（raw 120000B），重新打包 `assets/aemeath_pack.bin`（1.90 MB，被 .gitignore 的 *.bin 忽略，需本地重生成）；`pcmon_sprites.h` 加 `PCMON_SPRITE_FRAME_BYTES`，校验/decode 改用它；生成器 `s_sprite_px` 改 `uint8_t[FRAME_BYTES]`、`dsc.header.cf = LV_COLOR_FORMAT_RGB565A8`。离线时不再出现亮的矩形底块。
- WiFi 断网自愈（`net_wifi.c`）：断线重试 5 次失败后不再永久 FAILED，`esp_timer` 每 15 s 自动再发起一轮 `esp_wifi_connect()`（手动关 / 空密码 / 已 CONNECTED 不触发）。
- 常态粉白：`build_col_tables()` 中 state0 原采样 lum≥210 的亮端格改为混 85% 原采样（原 30%），顶部由 `cdd6e6` 灰蓝白变 `eee2ee`/`eedee6` 淡粉白。
- 全部已烧录 COM7（app 0x5970c0），启动日志正常。

## 左栏迷你负载曲线（sparkline）接真实数据（2027-01-02 00:56）
- sim：spark_push/spark_draw/spark_label/spark_set_online 拆开；sim 用 spark_tick 自由 1s 时钟（#ifndef PCMON_BOARD）。
- 板端：生成器加 `#define PCMON_BOARD 1`；tick_data_cb 在 `online && d.seq != s_last_seq` 里 `spark_push(d.cpu_pct,d.gpu_pct); spark_draw();`（跟快照 seq 对齐，不用自由时钟）；page_build 清空 spark 对象指针。
- 离线：隐藏折线 + 数值行 `OFFLINE · NO DATA`；重连清平 60 点到当前值重新累积；离页重进清空（不保留旧历史，避免时间误导）。
- 已 build + flash COM7，启动/上线正常。
