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
  提交 `45c16cd`，已烧板。
