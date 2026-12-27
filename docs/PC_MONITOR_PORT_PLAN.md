# PC 监控页 · 板端移植规划（含两边数据入口）2026-12-28

状态：**规划定稿待开工**。设计定稿 = `design/pc_monitor_v3.html`；模拟器 = `sim/main_pcmon.c`（`p4_sim_pcmon`，默认 Silkscreen-Bold 48 bpp1 大数字 + Jersey 28 百分号）；PC 采集 = `tools/pcmon/pc_monitor.py`（已跑通，`/metrics` 1Hz，CPU 温度走 LHM+PawnIO，GPU 走 NVML）。

---

## 1. 两边数据入口（本规划的核心）

```
PC: tools/pcmon/pc_monitor.py (管理员)                    P4: 板端
 采集 1Hz → /metrics JSON  ──WiFi(esp_hosted)──HTTP GET──▶ net_pcmon 组件
 (192.168.1.2:8765，防火墙已放行)                           │ 1Hz 轮询 / 3s 超时为离线
                                                             ▼ 互斥快照 pcmon_snapshot_t
 首页画布 blkPC（第 6 块）─点击→ pcmon_open_cb → ui_pc 页面（lv_layer_top）
                                                             │ 250ms 定时器：快照变了才刷 UI
                                                             ▼
                                                  四卡 + 左栏 + 顶栏/脚注（离线整页变暗）
```

### 1.1 PC 侧入口（生产者）

| 项 | 约定 |
|---|---|
| 地址 | `http://192.168.1.2:8765/metrics`（GET，JSON UTF-8，`Cache-Control: no-store`）；`/health` → `ok` |
| 监听 | `0.0.0.0:8765`（脚本默认），防火墙规则 `pcmon 8765` 已建（TCP 8765 Inbound Allow Any） |
| 刷新 | 采集循环 `--interval 1.0`；HTTP 返回最近一次快照（`ts` 为采样时刻 unix 秒） |
| 启动 | 管理员终端 `tools\pcmon\run.bat`（venv python；PawnIO 已装→CPU 温度有数） |
| 备选配置 | 若以后 PC IP 变了：改 `net_pcmon` 的 Kconfig 默认（见下）或路由器静态租约；暂不做设置页输入 |
| 协议演进 | 不动现有字段；本轮**只新增** `cpu.p_cores` / `cpu.e_cores`（已加，6P+8E 实测） |

JSON 字段 → 板端 `pcmon_snapshot_t` → UI 映射（**唯一的字段对照表**）：

| PC JSON 字段 | 板端字段 | UI 位置 | 规则 / 边界 |
|---|---|---|---|
| `ts` | `px_ts` | （内部） | unix 秒，仅存；离线由接收时刻 `age_ms` 判定 |
| `host` | `host[32]` | 左栏 HOST 行 | 截断显示；顶栏副标题 `DESKTOP-TF0CBO0 · WINDOWS 11 PRO` |
| `os` | `os[24]` | 顶栏副标题后半 | 大写 |
| `uptime_s` | `uptime_s` | 左栏 UPTIME 行 | 格式 `Dd HH:MM` 或 `HH:MM` |
| `cpu.pct` | `cpu_pct` | CPU 大数字（0-100 两位，`%02d` 或 100） | 心形状态：`<45` normal、`45–81` split、`≥82` charged；心核点亮格数 `round(pct/100*N)` |
| `cpu.temp_c` | `cpu_temp_c`（int16，-32768=无效） | CPU `TEMP xx°C` 琥珀框 | **null** → `TEMP N/A`（琥珀/灰）；`≥80` 转琥珀告警 |
| `cpu.name` | `cpu_name[20]` | CPU 卡 `i5-14600K` | 短名（PC 已清洗前缀） |
| `cpu.threads`/`cores`/`p_cores`/`e_cores` | `threads/cores/p_cores/e_cores` | CPU 卡 `14T · 6P+8E` | 无 p/e（null）→ `14T · 14C` |
| `gpu.pct` | `gpu_pct` | GPU 大数字 | 火焰自下而上点亮行数（按 `pct`） |
| `gpu.temp_c` | `gpu_temp_c` | GPU `TEMP xx°C` | `≥80` 琥珀 |
| `gpu.name` | `gpu_name[24]` | GPU 卡 `RTX 5060 Ti` | 用短名 `name`（非 `name_full`） |
| `gpu.vram_used_gb` / `vram_total_gb` | `vram_used` / `vram_total`（0.1 GB 定点，×10 存） | `VRAM 2.1 / 16.0 GB` + 12 格条 | 脚行：`used/10` / `round(total)` 显示 `16.0`（实测 15.9，驱动可见值；误差已在 README 标注） |
| `mem.pct` | `mem_pct` | MEM 大数字 + 32 格 DIMM | 点亮格 `round(pct*32/100)`（自下而上、第 1 根起） |
| `mem.used_gb`/`free_gb`/`total_gb` | `mem_used/free/total`（×10） | `USED x GB` / `FREE x GB` / `31.7 GB TOTAL` | 1 位小数 |
| `disks[0]`（按盘符升序第 1 个 fixed 卷） | `disk[0]{letter, pct, used, free, total, label}` | BAY 0（C:） | 16 块条 `round(pct*16/100)`；`pct≥90` → 琥珀告警，否则粉白 |
| `disks[1]`（第 2 个 fixed 卷） | `disk[1]{...}` | BAY 1（D:） | 只有 1 个卷时：第二槽显示 `NO VOLUME`；≥3 个卷暂不显示（后续可翻页） |
| `sources.cpu_temp` | （调试） | 脚注可选 | `lhm` / `none`；`gpu`：`nvml`/`nvidia-smi` |

板端解析策略：不引 cJSON，沿用 `net_hf` 的轻量 range 取值法：先切出 `"cpu":{...}`、`"gpu":{...}`、`"mem":{...}`、`"disks":[...]` 子串，再在子串里取数字/字符串；整包长度上限 4 KB，失败则本轮丢弃并计入离线超时。

### 1.2 板端入口（消费者 + UI 入口）

| 项 | 约定 |
|---|---|
| 同页开关 | `net_pcmon` 只在 PC 监控页可见时轮询（`ui_pc_show()` 置 `want=1`，`hide()` 置 0）；进页立刻拉一次，退页停轮询 |
| 轮询 | 页面可见时每 1 s GET 一次；`esp_http_client` 连接/读超时 600 ms；WiFi 未连时直接跳过不报错 |
| 新固件配置 | Kconfig（`net_pcmon/Kconfig`）：`PCMON_HOST` 默认 `"192.168.1.2"`、`PCMON_PORT` 默认 `8765`、`PCMON_POLL_MS` 1000、`PCMON_OFFLINE_MS` 3000 |
| 快照 | `pcmon_snapshot_t` + 互斥锁；`pcmon_net_get(out, &age_ms)` 拷一份；`seq` 每次成功 +1 |
| 离线 | 距上次成功 > `3000 ms`（或连续 3 次失败）→ `age_ms` 超限标识 offline：**保留最后一次数值**，整页变暗（半透明黑遮罩 alpha≈120），顶栏 chip `LINK ONLINE`→`LINK OFFLINE`（灰红），左栏 `ONLINE//SYNC 1s`→`OFFLINE//HOLD`，`LAST PKT` 显示 `xx s ago`；恢复后自动还原 |
| 首次未拉到 | 沿用模拟器初值? **否**：显示 `--`/`0%` 灰态（避免假数据），左栏/UPTIME 显示 `--` |
| 时钟 | 顶栏 `HH:MM` 沿用板端 `net_time`（`main.c clock_task` 已有，每秒刷新），不依赖 PC `ts` |
| 入口 | 首页画布新增第 6 块 `blkPC`（见 §2）→ `pcmon_open_cb` → `ui_pc_show_from_cb()`；底部上滑返回 `ui_pc_hide()`（`ui_back_gesture_attach`） |

---

## 2. 首页入口（画布改动，AiDoGUI 在线，revision=0 实查）

现状（Screen1，5 块 120×120、gap 24、y=326、x=164 起步）：音乐 / 开源榜 / AI榜 / 热搜 / 设置；`glyphPool16` = `音乐设置热搜开源榜AI`。

改法（6 块，重排居中）：
- 总宽 6×120 + 5×24 = 840 → 起始 x = **92**；x 坐标：音乐 92、开源榜 236、AI榜 380、热搜 524、**PC监控 668**、设置 812（各块对应的 sym/lbl 同步 `x`）。
- 新增：`blkPC`（lv_obj 120×120 r36，底色候选 `#22c8d8` 青色，与 AI 蓝/热搜粉区分）、`symPC`（text `PC`，白，60px 同 `symAI` 字体）、`lblPC`（text `监控`，16px 同 `lblAI` 字体）。
- 字库池：`glyphPool16` 追加 `监控`；60px 的 `symHF/symAI` 字体追加 `P`/`C`（`prepare_font_assets` 重跑，避免方块）。
- 导出：`project_export(c)` → 覆盖 `generated/ui_p4`；**必须** `ui.h`→`aidogui_ui.h` + include 改名；有新增 .c ⇒ `idf.py reconfigure`；不手改 generated。
- main.c：`aidogui_ui.screen1.blkPC` 绑定 `ui_player_bind_add_press_feedback()` + `lv_obj_add_event_cb(..., pcmon_open_cb, LV_EVENT_CLICKED)`；在 `net_wifi_start` 后调用 `pcmon_net_start()`。
- 备选（不推荐）：跳过画布、运行时在 Screen1 上自建方块——会破坏“字库只含画布字符”的约定且下次导出被覆盖。

---

## 3. 板端组件划分

```
components/net_pcmon/     # 数据入口：HTTP 拉取 + 解析 + 离线计时
  include/pcmon_net.h     # pcmon_snapshot_t / pcmon_net_start / pcmon_net_set_active / pcmon_net_get
  pcmon_net.c             # 任务栈 5120、优先级 3；纯 HTTP（不走 net_gate，不与 TLS 任务抢）
components/ui_pc/         # 页面：复刻 sim/main_pcmon.c（lv_layer_top 整页，Ui 结构与模拟器同源）
  ui_pc_page.c            # ui_pc_show/_show_from_cb/_hide/_visible
  fonts/                  # 13 个 Silkscreen/Jersey 字库（由 sim/pcmon_fonts 复制；见 §5）
  sprites/                # 小人 LZ4 帧数据（见 §5）
```

页面计时：`lv_timer` 250 ms 检查 `pcmon_net_get()`：`seq` 变了才刷四卡数字/图形；`age` 超限只切一次离线态（遮罩+文案）；小人切换条件 `gpu_pct≥70 || cpu_pct≥86`（与模拟器同）。

图形实现（复刻模拟器的坐标/颜色/状态机，逐条对齐 `sim/main_pcmon.c`）：
- 心形声痕：17×15 格 → `lv_canvas` 151×151 RGB565（PSRAM），三态阈值/配色/心核排序照搬；每帧只重绘 canvas 再 `lv_obj_invalidate`。
- GPU 火焰：13 行 `FLAME_MASK` + 8 阶暖色带 → `lv_canvas` ~97×97（PSRAM）。
- DIMM：4×8=32 个 `lv_obj` 色块；BAY：2 个边框 + 2×16 色块；其余 label 同模拟器。
- 小人：200×200 RGB565 帧缓冲（PSRAM 80 KB），110 ms/帧循环播放；`idle`/`busy` 两组帧，busy 条件触发切换。

---

## 4. 内存预算（PSRAM / 内部 RAM）

- 心形 canvas 151×151×2 ≈ 45.6 KB（PSRAM）、火焰 ≈ 19 KB（PSRAM）、小人当前帧 80 KB（PSRAM）→ PSRAM 约 +150 KB（现有空闲充足，实测开机 PSRAM 大量空闲）。
- 控件对象约 130 个（DIMM 32 + BAY 32 + labels/canvas ~60）→ 内部 RAM 约 +10~15 KB（`ui_hf`/`ui_ai` 同量级）。
- `net_pcmon` 任务栈 5 KB + 4 KB 响应缓冲（`heap_caps_malloc SPIRAM` 也可）。
- 不进堆：LZ4 帧数据/flash。

---

## 5. Flash 预算（关键约束：实测小数）

当前：`build/p4_desktop.bin` = **5,773,920 B**；`ota_0` 分区 6,291,456 B（6 MiB）→ **余 517,536 B（505.4 KB）**。

| 新增项 | 估算 | 依据（实测） |
|---|---|---|
| 12~13 个字库（Silkscreen r8–12/b13–16 + s_48 + n_pct） | ≈ **35–45 KB** | 模拟器 13 个 .c 的 `glyph_bitmap` 合计 **26,608 B**；加 glyph_dsc/cmap 表与对齐 ≈ +10~15 KB（保留 ASCII 全集；若只留实际字符更小） |
| `ui_pc_page.c` + `net_pcmon` 代码/常量 | ≈ **15–25 KB** | 量级参照 `ui_hf_page.c`(605 行)+`hf_trend.c`(430 行) |
| 小人动图（LZ4，全部帧） | **333,706 B（326 KB）** | idle 7 帧=163,415 B，busy 8 帧=170,291 B，110 ms/帧（Pillow + lz4.frame 实测；busy 裁透明边可到 170,030 B） |
| **合计（方案 A：双态全动画）** | ≈ **385 KB** → 剩 **≈ 120 KB（1.9%）** | 能塞进 6 MiB，但余量很窄 |
| 方案 B（省）：idle 全动画 + busy 单帧 | 163 + 21 = **184 KB** → 剩 **≈ 270 KB** | busy 用 LZ4 首帧（≈21 KB） |
| 方案 C：双态各单帧 LZ4 | ≈ 44 KB → 剩 **≈ 410 KB** | 同模拟器现状（静态首帧） |

推荐：**先按 A 实装并看链接后真实 `idf.py size`**；若余量 <64 KB 或想留安全垫，切 B（busy 单帧）——对 UI 几乎无感（busy 只在 ≥70/86 高负载时出现）。LZ4 解压：自写 block 解压（≈50 行，不依赖 `LV_USE_LZ4=0` 的 LVGL 配置），每帧解码到 PSRAM 缓冲后 `lv_image_set_src`；`sprites/` 帧数据 `.c` 数组放 flash rodata（需在分区范围内）。

---

## 6. 实施顺序与验收

1. **PC 侧**：已就绪（`/metrics`、防火墙、PawnIO、p/e 核字段）。可选补：`disks` 盘符升序已保证。
2. **画出入口**：AiDoGUI 6 块重排 + `blkPC`/`lblPC`（监控）字符池 + 导出改名 + main 绑回调；验收：首页 6 块对称、点击进空页（或日志）不崩、上滑返回首页。
3. **net_pcmon**：Kconfig + HTTP 任务 + 轻量 JSON 解析 + 离线计时；验收：串口日志每秒打印一次 `cpu/gpu/mem/disk`，拔 PC 脚本网线/停脚本 3s 后 offline 置位。
4. **ui_pc**：静态稿（对齐模拟器 freeze 画面）+ 数据绑定 + 离线变暗/保留值 + 上滑返回；验收：真机截图与 `design/sim_pcmon_jersey75b_freeze.png`（或 silk48）逐像素对照；断脚本 3s → 整页变暗、数字保留；恢复 → 自动回 ONLINE。
5. **小人动图 + 亮色微调**：LZ4 帧烘焙 + 110ms 定时器 + busy 条件切换；验收：画面流畅、无撕裂、固件体积达标。
6. 烧板验证（`idf.py build/flash`，版本指纹确认跑的是新版；真机截图 `tools/fb_capture.py` 或串口 dump）。

## 7. 待确认（不阻塞开工）

- 首页新方块底色：候选 `#22c8d8`（青）— 见第 2 步截图可调。
- 小人动图预算方案：A（双态全动画，剩 ~120 KB）/ B（busy 单帧，剩 ~270 KB）；默认先 A，超预算自动降 B。
- VRAM 总量显示：按设计稿写 `16.0 GB`（实际 15.9 GiB）；若要严格写 `15.9 GB` 也行。
