# 播放页 · 状态单（2026-12-07 22:50）

## 2026-12-09 补记（这一节比下面的旧表新）

- **页面已经上板**：`UI_USE_AIDO_PLAYER=1`，启动日志 `player page up, spectrum tap armed`；
  固件 1,988,544 B，`alive, free heap = 27370 KB`。**"没上板"那条作废。**
- **播放键三角 40px**：`lv_font_montserrat_40`（26 号实测只有 23×26 ⇒ 40 号实测 35×40）。
  ▶ 右移 2px 修视觉重心，⏸ 不偏。
- **音量圆点**：画布 `volDot` 位置错（建在 root、轨道在 root_2）⇒ 运行时隐藏，自己画 14px 白圆；
  几何从 `volTrack` 读，画布重导出自动跟随。新增 `ui_player_bind_set_volume(0~100)`。
- **仍没做**：音量条不可触摸（只有显示接口）；`ui_apply_theme()`；设置页/NVS。
- **进度条已接真值（2026-12-09 22:4x）**：`board_diag_player_progress()` = 已写 I2S 字节 ÷ 每秒字节，
  250ms 刷一次；t1/t2 换成 `montserrat_16`（画布字体缺 0/6/7/8/9，不换必出方块）。
  ★ 烧完别只看 `Compile time`（增量 build 不刷新它），要回读 `0x20020` 或 grep bin 里的新字符串。
- **音量已可拖（2026-12-09 23:0x）**：36px 透明命中区 + 点/拖 → `board_audio_set_volume()`；
  拖动 50ms 节流（I2C 与触摸同总线），松手写 NVS（`ui`/`vol`），开机恢复。
  参考源 = `waveshareteam/ESP32-P4-WIFI6-Touch-LCD-7B` 的 `11_esp_brookesia_phone`
  （那边只有 4 档图标、没有滑块；我们按用户选择做连续 0~100）。

> 一页纸，只写「定了 / 没定 / 下一步」。聊天记录不可靠，以这里为准。

## 定了（模拟器已验，代码在 git）

| 项 | 结论 | 位置 |
|---|---|---|
| 版面 | 照 demo 竖排单列：白卡 / 上下 20px / 标题三行居中 / 4 图标行 / 频谱 250 / 控制行 / ALL TRACKS / 上下波浪 | `components/player/player_page.c` |
| 环排布 | 4 频带 × **20 根镜像成 40 段**，每段 9°、楔形 7°；`band_w={20,8,4,2}` 中心在 0/90/180/270 | `components/spectrum/spectrum_ring.c` |
| 环运动 | 安静时 `bar_rot++`（9°/帧）；两次鼓点 `bar_ofs++` 重排；20 帧插值 | 同上 |
| 环颜色 | 三档 + 两段渐变，**阈值按柱长比例**，颜色全来自主题 | `ui_theme.c` |
| 主题 | LIGHT：`#E9DBFC`→`#6F8AF6`→`#FFF`（0.34/1.00）<br>DARK：青→蓝→白（0.40/0.95） | `components/ui_theme/ui_theme.c` |
| 真频谱引擎 | 2048 点 FFT + 汉宁窗 + 对数分带 + AGC 50dB + gamma 2.0 | `components/spectrum/spectrum_gen.c` |
| 模拟器 | `p4_sim_player`（我们这页）/ `p4_sim_compare`（出厂 vs 复刻，可冻结帧） | `sim/` |
| 工具 | 录屏抽帧 `tools/rec_motion.py`、像素测量 `tools/png_measure.py`、放大拼图 `tools/png_zoom.py` | `tools/` |

## 没定（三个卡点，按重要度排）

1. **没上板**。页面只活在模拟器里，固件还是老的 aidogui 界面。
   ⇒ 帧率、真音频驱动、触摸、PSRAM 带宽，**全都没数据**。
2. **图标资产**。播放/上一首/下一首用的是 demo 的 PNG（62×62 / 79×77），
   圆底 + 右下阴影 + 尺寸不一**都烧在图里**：深色主题下会发脏，圆心那 3px 改不掉。
   ⇒ 需要**无底图标**（或同意我抠图，但边缘会有残影）。
3. **主题还没真正应用**。颜色是创建时写死的，换主题不会跟着变。
   ⇒ 缺 `ui_apply_theme(root)`；触发按钮和 NVS 属于设置页，可以更晚。

## 下一步（只做一件，按顺序）

| 顺序 | 做什么 | 为什么这个顺序 |
|---|---|---|
| **1** | **上板**：把 `player_page` 接进固件 + `board_audio_write()` 旁路 PCM 给 `spectrum_gen` | 模拟器能验的都验完了；剩下三件事只有真机能给答案 |
| 2 | `ui_apply_theme()` | 换主题前必须先把"颜色跟着主题走"做出来 |
| 3 | 图标重构（要资产） | 决定深色主题能不能干净落地 |
| 4 | 设置页：触发按钮 + NVS 持久化 | 功能层，最后做 |

## 别再犯的错（写下来省得重演）

- **sim 构建必须在 PS 工具里、PATH 带 mingw64**；从 bash 跑 gcc 找不到 `cc1` ⇒ **静默失败**
- **不要 `| head` 截构建输出** ⇒ 管道被关，构建收到 SIGPIPE 中途死掉
- 每次构建后**核对 exe 比源码新**，或 `grep` 二进制里新加的日志串
- 例程的 `v` **就是像素半径**，不要再加任何缩放
- 环对象必须**透明**（不透明底会把柱子盖掉）
- 频谱数据别按"各频带自己的最大值"归一化（会把低频放大 4.5 倍）

## 2026-12-26 补记：动态歌名 + 长名尾部闪烁修复

- 播放页大标题改为当前曲目名（`ui_player_bind_set_song`，28px 全量字库 `ui_player_song_28`，源码 `components/ui_player/fonts/`；`board_diag_player_current_track()` 只读快照、main 250ms 轮询）。
- `LV_LABEL_LONG_DOT` 对超宽歌名会把 **label 内部文本原地改写**成 `"…Wo...\0"`（`lv_label_set_dots()`，`lv_label.c:1469-1472`）
  ⇒ 原来用 `lv_label_get_text(song)` 和完整歌名比较永远不等 → 每次轮询都 `lv_label_set_text` 重排 → 截断尾部（如 `KoruSe、mzmff - Two Different Worlds` 的 `Wo...`）闪一下。
  修法：`ui_player_bind.c` 里自己存 `static char s_song_title[96]` 记录上次设过的**完整**歌名，只和它比；不再读回 label 文本比较。
  （`artist`/`album` 两行不超宽不被改，仍按原方式比较；进度条标签同理不受影响。）
  提交 `c46a0c9`，已烧板。

## 2026-12-26：播放页改版式（复刻 design/web_player.html @1024x600）已上板

- 界面：`components/ui_player/ui_player_bind.c` 整页自建 LVGL（不再用 generated/ui_p4 的 Player 屏）；顶栏 56 / 左 220 / 中 534 / 右 270 / 底栏 40；封面占位 `NO ARTWORK`；左栏 TRACK 序号 + SPECS + SIGNAL 24 柱；右栏 UP NEXT 歌单。
- 真数据来源：
  - 歌名/艺术家/路径/序号：main 250ms 轮询 `board_diag_player_current_track` → `ui_player_bind_set_song`（标题含非 ASCII 用 `ui_player_song_28`，否则 `ui_pl_disp_28`）。
  - SPECS / 歌单时长 / 文件大小：`board_diag_player.c` 扫描时用 `board_wav_read_info` 解析 rate/bits/ch/data_len 算出时长、`stat` 取文件大小；新增 `board_track_meta_t` + `board_diag_player_track_meta()`（只读内存表，不碰 SD）。main 每 250ms 调 `ui_player_bind_set_track_meta`；曲目数变化时整表填 `ui_player_bind_queue_set_row`。
  - 小窗口频谱：`player_spec_tick`（20ms）把 48 bins 喂 `ui_player_bind_set_bins`；FFT 任务的 need 条件加 `s_player_visible && board_diag_player_is_playing()`；界面内部 48→24 插值 + 逐帧平滑 + 峰值保持（20ms timer）。
  - 音量拖动沿用 `on_volume`（50ms 节流，松手写 NVS）；进度条只显示（板端无 seek API）。
  - SPECTRUM / 小窗口点击 → `on_open_spectrum`（复用板端 spectrum_page）；返回统一走底部上划手势（新页面没有左上角返回键）；首页「音乐」→ `nav_to_player` 加载 `s_player`。
- 字体：新增 `components/ui_player/fonts/web/`（模拟器与板子共用）：Bahnschrift 10/11/15/21/28/84、Consolas 9/10/11/12/13、ARIALUNI 11/13/15 子集（缺字 fallback `ui_font_cn18`）。旧 generated Player 屏不再被引用而被链接器裁掉：固件 5,790,784 B（92.04%，余 488KB），比旧版小 3KB。
- 上板验证：构建+烧录成功；启动日志 `ui_player: web player built` / `player page up, spectrum tap armed` / `volume restored: 30%` / got ip 5.5s，无 panic；自动点播时歌单 13 行/时长、SPECS、进度、小频谱、高亮均正确（日志 + 帧缓冲抓图确认；三缓冲部分刷新下 fb0/1/2 内容会落后半拍，截图需认当前活动缓冲）。
- 未接/已知：shuffle/repeat/mute 只有 UI 切换（板端播放器无对应后端）；进度不可拖；封面图未做（用户暂无封面）；歌单/艺术家小字库只含当前卡内曲目字形，缺字回退 18px `ui_font_cn18`；曲目名仍受 `track_t.name[48]` 截断（既有上限）。

## 2026-12-26：小窗口频谱卡顿修复（48 对象 → 单张 canvas）

- 现象：新版播放页小窗口 24 柱频谱明显卡，约 30fps 且一卡一卡。
- 实测基线（真机 diag 日志）：`render: avg 31 ms / 50 fps` 实际仅 30fps，avg gap 34ms、worst 27-45fps；FFT 任务每帧 avg 3.3~5.6ms（60Hz 循环）；`LV_EVENT_INVALIDATE_AREA` 统计 **~6,900 次/s、单帧 200+ 个小失效区**（avg 61px）。
- 根因：24 柱 + 24 峰值帽 = 48 个独立对象，20ms 定时器每帧对每个对象写 `set_y/set_height/set_style_bg_color`，且 `clear_flag(HIDDEN)` 每帧重复调用；48 个互不相邻的 5px 柱产生大量小失效区，DSI 三缓冲逐个部分刷 → 渲染 31ms。
- 修复（`components/ui_player/ui_player_bind.c`）：
  - 小频谱改为**单张 180×48 RGB565 canvas**（`s_sig_buf` 17,280B 放 PSRAM BSS `EXT_RAM_BSS_ATTR`，不动内部 RAM/DMA 堆），背景/3 条网格/基线/24 柱渐变/峰值帽在 `sig_canvas_draw()` 里一次写像素，每帧只 `lv_obj_invalidate(canvas)` 一个矩形。
  - 状态量化 + 变化检测：只在该柱整数高度/峰值帽位置/最高柱 accent 变化时才重画+失效；暂停落回基线后不再失效。
  - 定时器改为每 20ms 取新 bins（原 `s_frame % 8` → 160ms 才更新目标，呈阶梯跳）；暂停时外部 bins 目标归零（修掉板端暂停后仍拿旧 bins 柱子不掉的问题）。
  - 非活动屏直接 return（首页时不再后台空算）；`audio_fft_task` 在 `UI_USE_AIDO_PLAYER=1` 下跳过无人使用的 `spectrum_gen_step_bands4`。
- 修复后实测：`render: avg 0.55~0.60 ms / max 1.3~2.2 ms / 50 fps`，`fps: 102-103 frames/2s | instant=52 fps | avg gap 19 ms | max gap 22-23 ms | worst 43-45 fps`（50Hz 定时器上限）。画面经真机 framebuffer 截图确认 24 柱渐变、网格、峰值帽、橙 accent 帽均正常。
- 固件 5,791,424 B（6MB 的 92.05%，余 488 KB）。启动日志正常（web player built / player page up / volume restored 30%，无 panic）。

## 2026-12-26（模拟器已验，尚未烧板）：小字上提 + 小频谱 180×64 + 歌单可滑无滑条

- 字号（`components/ui_player/ui_player_bind.c`）：9/10/11px 统一上提——`50 Hz / 8 kHz`、`NO ARTWORK` → mono 11；分区标题（TRACK/SIGNAL/NOW PLAYING/UP NEXT/SPECTRUM/LOCAL AUDIO）、SPECS 列名、`0/12 TRACKS` → 新增 `ui_pl_disp_12`（Bahnschrift 12，ASCII+·×）；SPECS 数值、进度时间 → mono 13；歌单歌名 cn 15 / 歌手 cn 13 / 序号与时长 mono 11；路径、底栏中文提示、`← →` 键帽 → cn 13；`SPACE / M` 键帽 mono 11，键帽框高 15→17。`C_FAINT #75736e→#8a8883`（对比 4.13→5.53:1）。
- 小频谱 180×48 → 180×64：`BAR_H_MAX 38→54`（=H-10）、`BAR_BASE_Y 46→62`（=H-2）、网格按 maxH 25/50/75% 计算（`lroundf(BASE - MAX*k/4)`）；canvas 缓冲 23,040B 仍放 PSRAM BSS；`SIGNAL` y460→442、`SPECTRUM ↗` 按钮 (104,439,100,20)、meter (24,465)，`50 Hz / 8 kHz` y534。比例依据：网页桌面版 236×88（0.373）→180×67→取 8 网格 64；细长比与桌面网页同档。
- 歌单：`s_qlist` 加 `LV_OBJ_FLAG_SCROLLABLE`、`LV_DIR_VER`、`LV_SCROLLBAR_MODE_OFF`（无滑条）；`ui_player_bind_set_song` 曲目变时 `lv_obj_scroll_to_view(row, LV_ANIM_ON)` 自动把当前行滚入视野（不打断手势）。12 行内容高 588 > 视口 467。
- 模拟器 `sim/main_uiplayer.c`：demo 12 首 + 元信息/播放态/进度/48 bins 动态包络；`--shot <bmp>` 1.6s 截图退出、`--track <0..11>` 指定当前曲目（测自动滚动）、`--song` 仍可。已实测拖动：上滑列表滚出后续曲目，无滑条，行点击区分滚动/点击；截图 `design/sim_uiplayer_after.png`、`sim_uiplayer_scroll.png`、`sim_uiplayer_drag_crop.png`。
- 未做/待办：板子未构建未烧录；`design/web_player.html` 与 `p4_sim_webplayer` 仍是旧字号/48px 版。


## 2026-12-26：小字/64px 频谱/歌单滑动 已对齐网页稿并烧板

- 网页稿 `design/web_player.html` 已同步：`--faint` → `#8a8883`；cap/标题/数值/歌单/底栏/键帽/刻度字号与板端一致（12/13/15/11）；`@media (max-height:630px)` 小频谱 48 → 64px（`maxH=H-10` 自动成 54）；`.qlist` 隐藏滚动条（scrollbar-width:none + webkit width 0）。无头 Edge 1024×600 截图 `design/web_player_1024_new.png`，无溢出。
- 板子：`build_flash.ps1 -Flash -Port COM7` 构建 53.9s + 烧录 45.9s 成功；固件 **5,774,544 B（91.78%，余 504KB）**——比上一版小 17KB（未引用的旧字号字体被链接器裁掉）。复位日志：`ui_player: web player built`、`player page up, spectrum tap armed`、`volume restored: 30%`、`got ip 192.168.1.15`，无 panic。
- 模拟器共用 `ui_player_bind.c`，已验证 64px 小频谱与歌单拖动无滑条（`design/sim_uiplayer_drag_crop.png`）。

## 2026-12-26：底栏删掉网页键盘提示（板子无键盘），只保留英文两端

- 用户指出板子底栏 `SPACE 播放/暂停 · ←→ 切歌 · M 静音` 意义不明；此前先换成中文触控提示又犯了两个错：整体界面是英文标签、突然混中文突兀；且 `ui_pl_cn_13` 子集缺“底部上滑返回点击”，回退 `ui_font_cn18` 变成 18px 不齐、`text_w()` 按 13px 估宽导致居中不准。
- 最终方案：底栏**中间整块不加任何提示**，只留 `LOCAL LIBRARY · SD CARD`（左）与 `ESP32-P4 · 1024 × 600`（右）；`components/ui_player/ui_player_bind.c` 删除键帽组、中文提示块和不再使用的 `text_w()`；`ui_pl_cn_11/13/15.c` 还原到原提交（曾临时补 8 个汉字，已回退）。网页稿保留键盘提示（网页里 Space/←→/M 是真快捷键）。
- 新增可复现工具 `tools/gen_player_fonts.py`（lv_font_conv 生成 `components/ui_player/fonts/web/ui_pl_*.c`，子集 = 曲目字 + `本地文件播放暂停切歌静音封面、`）。
- 上一次烧录在 37.1% 被中断；这次完整重烧：构建 15.6s + 烧录 50.4s（Hash verified）。固件 **5,773,920 B（91.77%，余 505KB）**，启动日志 `web player built` / `player page up, spectrum tap armed` / `volume restored: 30%`，无 panic。模拟器截图 `design/sim_uiplayer_footer.png`。

## 2026-12-26: load queue and track info without pressing play

- Symptom: entering the player page, the UP NEXT queue and SPECS/title were empty until Play was pressed once.
- Cause: track scan only ran inside player_task when a play request existed. Before playback s_scanned was false, board_diag_player_current_track() returned false, and the main 250ms poll fell into set_song(NULL,-1,0), which also skipped filling the queue and metadata.
- Fix: components/board/board_diag_player.c player_task now runs scan_tracks() once in the background as soon as the SD card is mounted (auto_scan_tried, reset on remount; an empty card does not rescan every 50ms). The play-request path still calls scan_tracks() as fallback. After the scan, s_scanned=true and s_cur=0, so the 250ms poll fills TRACK 01/N, title/artist/path, SPECS, FILE size and all 13 queue rows before any playback.
- Board verification (reset, no touch, 14s serial capture): after SD mount at ~9.0s, log shows "扫描到 13 首 wav" at ~9.35s without any button press; no panic. Firmware 5,773,920 B (91.77% of 6MB, 505KB free).
