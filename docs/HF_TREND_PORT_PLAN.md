# 开源 AI 热榜（HF Trending）：S31 → P4 移植规划（2026-12-21）

> 口径：本文"开源 AI 热榜"指 S31 工程 `sample_project` 的 **HuggingFace Trending Top 10**
> （`components/netapp/src/hf_trend.c` + `components/ui/src/scene_hf.c`，走 `hf-mirror.com`）。
> S31 里另有一页 `ai_rank`（AICPB 国内 AI 产品榜）不属于本次范围；要的话同法再搬一份。

---

## 1. S31 现在这页是什么（源码事实）

| 项 | 值 | 出处 |
|---|---|---|
| 接口 | `https://hf-mirror.com/api/models?sort=trendingScore&direction=-1&limit=10` （huggingface.co 国内不可达） | `hf_trend.h` |
| 字段 | `id` / `pipeline_tag` / `likes` / `downloads` / `createdAt` | `hf_trend.c:170-207` |
| 解析 | **零 JSON 库**：以 `"id":"` 为锚点切条目，条目范围内 `range_str/range_int` 取字段（不受字段顺序和 tags 影响） | `hf_trend.c:62-103` |
| 刷新 | WiFi 就绪后 2.5s 首拉；成功 **1h** / 失败 5min；缓存 NVS（`data_cache "hf"`）；成功拉取后对比上次榜单给 `is_new`（`+`/`=`） | `hf_trend.c:230-313` |
| 页面 | **3 行/页 × 4 页**，左右滑（位移 >40px 且横向为主）或底部按钮翻页；行 = 序号框(74×74) + 模型名(24px, >33 字截断加 `~`) + task(20) + 迷你钟+创建时间 + ♥ likes + ↓ downloads；底部 10 个进度方块 + 页码 | `scene_hf.c:54-57, 404-496` |
| 配色 | 深色终端绿系：底 `#0D1117` 字 `#B9D4C0` 暗 `#6E8577` 线 `#24342A` 框 `#1B2733` 心红 `#E0443E` | `scene_hf.c:66-75` |
| 踩过的坑 | 翻页/刷新**禁止 clean+重建**（indev 引用已删对象 → panic）；必须预建行槽只改文字；翻页回调绑在本页 root 而非常驻 screen | `scene_hf.c:16-20, 321-350` |

**2026-12-21 PC 端实测接口**（`curl`）：HTTP 200 / **5189 B** / 2.0 s；Top1 `deepseek-ai/DeepSeek-V4.1-Flash-1214`；当前 10 条里
**最长 `id` 43 字符**、最长 `pipeline_tag` 18 字符、`downloads` 最大 38,873,202（要 M 缩写）、存在 `downloads=0`、无 `null` task。

---

## 2. P4 侧现状（对照 2026-12-15 已落地的 B 站热搜页）

| 项 | P4 现状 | 对本次移植的含义 |
|---|---|---|
| 页面框架 | `components/ui_bili` 已有完整范本（`lv_layer_top` 全屏页、`page_build/page_destroy`、`lv_timer` 500ms 轮询、`set_text_if_changed`、底滑返回 `ui_back_gesture`） | **外壳直接照抄**，只换内容 |
| 数据层 | `components/net_bili`（直连 HTTPS + 24KB PSRAM 缓冲 + 互斥快照 + 5s 错峰）| 接口层同构，可照抄骨架 |
| **TLS 并发** | ★ 实测 bili 直连握手时 `internalDMA` **min 掉到 1 KB**；目前全机只有 bili 一个 HTTPS 任务 | **必须串行化**：先搬 S31 的 `net_gate`（36 行），bili + hf 两个任务共用一把"一次只准一个 TLS"闸；首拉错峰（bili 5s、hf 10s） |
| NVS 缓存 | P4 **没有** `data_cache`（bili 页也没做缓存）| HF 榜单 1h 才变，缓存价值比 bili 大；建议 v1 一起做（1 个 NVS blob，~1.3KB）或至少标为可选项 |
| 字体 | Montserrat 14/16/18/20/22/24 + `ui_fonts` cn18 全量中文（3980 字）**都已在固件** | 不需要新字形表，也不需要改 sdkconfig |
| **符号 ♥ / ↓** | ★ 实测 `lv_font_montserrat_22.c` 的 cmap：只有 ASCII + 62 个符号（°、•、LV_SYMBOL 私有区），**没有 U+2665 ♥、U+2193 ↓** | 不能照抄 S31 的 `"♥"`/`"↓"` 字面量（否则按 LVGL 占位符出方框/缺字）。方案见 §3.2 |
| 首页入口 | 画布 Screen1 现在 **3 块**：音乐 292 / 热搜 452 / 设置 612（120×120 @y=326，间距 40，标签 y=460） | 加第 4 块要重排 + 改 AiDoGUI 画布 + 重新导出；详见 §4 |
| 模拟器 | `sim/main_bili.c` + `p4_sim_bili` 目标可照抄 | 再加一个 `p4_sim_hf`，不烧板看版面 |

---

## 3. 移植设计

### 3.1 数据层 `components/net_hf/`（照抄为主，约 360 行）

从 `sample_project/components/netapp/src/hf_trend.c` 搬，改动 5 处：

| 原 S31 | 改成 P4 |
|---|---|
| `wifi_sta_connected()` | `net_wifi_state() == NET_WIFI_CONNECTED` |
| `net_gate_take/give`（netapp 内） | 新组件 `components/net_gate/`（把 S31 的 `net_gate.c` 36 行搬来，`REQUIRES freertos`）；**`bili_hot.c` 的 `fetch_auto()` 也套上同一把闸** |
| `data_cache_load/save("hf")` | 新增 `hf_cache_load/save`（NVS blob，namespace `"hf"`，~1.3KB，`nvs_set_blob`，仅成功时写）——或 v1 先跳过 |
| `user_agent "s31-hf-trend/1.0"` | `"p4-desktop"` |
| 首拉延时 2500ms | **10000ms**（排在 bili 的 5s 之后，且过 net_gate） |
| 任务栈 10240 | **8192**（P4 内部内存紧，与 bili 一致；不够再观察 `internalDMA min`） |

保留不变：解析函数（锚点 + range_str/range_int + fmt_created）、1h/5min 周期、`is_new` 对比、`gen` 代号、`hf_data_t` 结构、
`HF_RX_MAX 12KB` 用 PSRAM。失败条件也照：`code!=200 || rx<100 || rx[0]!='['`。

### 3.2 页面层 `components/ui_hf/`（新建，约 500 行）

外壳照 `ui_bili_page.c`；内容照 `scene_hf.c`，但按 **1024×600** 重排成 **5 行/页 × 2 页**（10 条正好 2 页，翻一次看全，比 S31 的 3×4 页更适合 600 高）：

| 元素 | 坐标 / 尺寸（1024×600） | 说明 |
|---|---|---|
| 返回按钮 | 46×28 @ (32, 6) | 同 bili 页；**另挂 `ui_back_gesture_attach`（底滑返回）** |
| 主标题 `HF / TRENDING` | x=32, y=36，Montserrat_24，绿 `#B9D4C0` | S31 是 32px；P4 只开到 24（同 bili 页做法） |
| `UPD HH:MM` | x=620, y=44, w=250 右对齐，M14，暗绿 | 时间取 `hf_data_t.updated`（本地时区，`main.c` 已设 CST-8） |
| 状态 `OK / .. / ERR n` | x=888, y=44, M14，绿 | 同 bili 页 |
| 刷新按钮 | 44×30 @ (948, 36) | 点按 → `hf_refresh_now()` + 状态先置 `..` |
| 副标题 `MODEL INTELLIGENCE / TOP 10` | x=32, y=84, M14，暗绿 | — |
| 分隔线 | x=32, y=108, w=960, 1px，绿 | — |
| 行区 | 5 行 × **88px**，y0 = **116** → 116..556 | 每行容器 960×88 |
| 序号框 | 62×62 @ (32, y+12)，底 `#1B2733`，圆 è 2 | 数字：Montserrat_24 居中；状态 `+`(新进) / `=`：Montserrat_14 贴框底居中 |
| 模型名 | x=112, y+4，**Montserrat_22**，主绿 | **最多 42 字符**（实测最长 43，`>42` 截 42 加 `~`）；112+42×11≈574，不到点赞列 |
| task (`pipeline_tag`) | x=112, y+40，Montserrat_16，暗绿，`null`→`--`，最多 28 字 | 实测最长 18 字，放得下 |
| 创建时间 | 迷你钟(15×15)+ `MM-DD HH:MM`：钟 @ x=628,y+46；字 @ x=648,y+44，M16 暗绿 | 同 S31 `mk_clock` 的画法（圆+时针/分针两个小 obj，随行一起隐藏） |
| 点赞 | 图标 @ x=760, y+42，字号 20，红 `#E0443E`；数值 @ x=786, y+44，M18 主绿 | ★ **不用 ♥ 字形**：改 `ui_font_cn18` 的 `"赞"`（GB2312 一级，需在 sim 里确认字库有）；数字 `1.2k / 4.2k` |
| 下载 | 图标 `ui_hf_font_22` 的 `↓`（U+2193，同 S31 用的箭头）@ x=824, y+45，暗绿；数值 @ x=848, y+44，M18 主绿 | `38.9M / 121.8k / 0` |
| 行分隔线 | x=32, y+86, w=960, 1px，线绿 | 5 行都有（或末行不画） |
| 进度方块 ×10 | 12×12 @ (32 + i×17, 568)，1px 描边，当前页的 5 个填实 | 同 S31 |
| 页码 `1/2` | x=224, y=566, M14 | — |
| 页脚 `[HF] RECENT TREND / LIVE` | x=300, y=566, M14 暗绿 | — |
| 翻页钮 ‹ › | 44×30 @ (888, 560) / (936, 560) | 同 S31 按钮样式；点按切页 |
| 配色 | 沿用 S31 终端绿（`#0D1117/#B9D4C0/#6E8577/#24342A/#1B2733`） | 和 bili 粉页、设置深蓝页区分开 |

**交互**
- 翻页：左右滑（在页 root 上自己记 PRESSED/RELEASED，`|dx|>40 且 |dx|>1.5|dy|` —— **不用 LVGL GESTURE**，同 S31 经验）+ 按钮；**只改 5 个行槽的文字/显隐，绝不建删对象**。
- 定时刷新：常驻 `lv_timer` 500ms（照 ui_bili），比较 `count/state/gen` 变化才 `fill`；根销毁时删 timer、清静态指针。
- 底滑返回：`ui_back_gesture_attach(root, page_destroy)`（已有组件，一行）。

### 3.3 入口：首页第 4 块（AiDoGUI 画布）

现在 3 块居中（292/452/612，gap 40）。加第 4 块（推荐**开源榜**放最左或最右？建议顺序：**音乐 / 开源榜 / 热搜 / 设置**，或 音乐 / 热搜 / 开源榜 / 设置 —— 待定）：
- 重排坐标（120×120，gap 24，总宽 552）：**x = 236 / 380 / 524 / 668**，y=326 不变；标签 y=460 跟着移。
- 新块 `blkHF`：底色 HF 黄 `#FFD21E`，radius 36；图标两种做法：
  - (a) 复用 bili 小电视的做法：SVG→PNG→`create_image_asset` 导入，widget 必须写 **`imgId`**（★ 12-15 踩过：只写 `src` 画布显示缺图占位符）；
  - (b) 直接放白色 `"HF"` 字（Montserrat 60 同音乐/设置图标），零新资源。**推荐 (b) 先做**。
- 标签文字（16px OTF 字库只含画布出现过的字）：需在隐藏 `glyphPool16` 里补字（现有 "音乐设置热搜" → 加 "开源榜" 或 "AI榜"）。
- 导出 → 同步 `generated/ui_p4`（`ui.h`→`aidogui_ui.h` + sed include）→ 编译，照 12-15 流程。
- `main.c`：`hf_open_cb()` → `ui_hf_show_from_cb()`；`blkHF` 加 `ui_player_bind_add_press_feedback`；`hf_start()` 放 `bili_start()` 后。

---

## 4. 分步实施

| 步 | 内容 | 产出 / 验收 | 预计 |
|---|---|---|---|
| 0 | 核对字形：`ui_font_cn18` 有没有 `赞`（没有则改 "LIKE"/LV_SYMBOL）；确认 `LV_SYMBOL_DOWNLOAD` 可用（cmap 已判有） | 一行 `lv_font_get_glyph_dsc` 打印 | 10min |
| 1 | `net_gate` 组件 + `bili_hot.c` 套闸 + `net_hf` 数据层 + 可选 NVS 缓存 | 编译过；串口 `hf_trend: OK 10 items, first: ...`；bili 仍 `direct OK` | 半天 |
| 2 | `ui_hf` 页面 + `sim/main_hf.c` + `p4_sim_hf` 目标（假数据直接用 §1 那 10 条含 43 字长名） | 1024×600 截图（两页都截） | 半天 |
| 3 | AiDoGUI：4 块重排 + `blkHF` + glyphPool 补字 → 导出同步 → `main.c` 绑定 | 画布截图；固件编译通过 | 半天 |
| 4 | 上板：串口看两任务先后成功、无互抢 TLS；操作翻页/刷新/底滑返回 | 日志 + heap/internalDMA 记录 | 2~3h |

合计约 **1~1.5 个工作日**（与 B 站页那次同量级）。固件增量预计很小：代码 ~15KB + 可选缓存；**无新字库**（cn18 已在固件里）。

---

## 5. 风险与对策

| # | 风险 | 依据 | 对策 |
|---|---|---|---|
| 1 | **bili + hf 并发 TLS 抢内存** | 12-15 实测 bili 握手瞬间 `internalDMA` min **1 KB**（静止 39KB） | 必做 `net_gate` 串行；首拉错峰（5s / 10s）；上板记录 `min` 是否恶化 |
| 2 | ♥/↓ 缺字成方框 | Montserrat cmap 实测无 U+2665/U+2193 | 换 "赞"（cn18）+ `LV_SYMBOL_DOWNLOAD`；仍以 Step 0 实测为准 |
| 3 | hf-mirror 接口变动/限频 | 2026-11-21 与 2026-12-21 两次实测字段都在（5KB 左右），但非官方 SLA | 保留原失败判据与 5min 重试；域名放一个宏，必要时可换 huggingface.co；获取失败只置 ERR 不清旧数据 |
| 4 | 模型名过长撞列 | 当前最长 43 字 | 42 截断 `~`；sim 用真实 43 字样例验证 |
| 5 | 翻页/刷新崩（对象生命周期） | S31 11-21/22 两次崩溃实锤；P4 静态指针野指针风险同样存在 | 行槽预建 + NULL 守卫 + 回调绑本页 root + `page_destroy` 统一清指针（照 ui_bili 已验证写法） |
| 6 | 画布 4 块重排动到已接受的 3 块 | 需改 AiDoGUI `p4` 工程再导出（覆盖 `generated/ui_p4`） | 照 12-15 已跑通的流程；导出前 `git status` 确认干净，提交 savepoint |
| 7 | 无缓存时开机等得久 | 无 cache 时要等 WiFi + 10s 错峰 + ~2s 拉取 | 建议 v1 直接加 NVS 缓存（S31 有），开机立即显旧榜 |

---

## 6. 明确不做 / 待你定

- **不做**：AICPB 国内榜（除非点名要）、点条目打开网页（板子没浏览器）、模型自动下载、A/B 分页动画。
- **待定 3 件**：
  1. 首页第 4 块标签文字与顺序：`开源榜` 还是 `AI榜`？排在音乐/热搜/设置中间哪个位置？
  2. 页面版式：建议 5 行×2 页（终端卡片风，沿用 S31 样式）—— 若更想要像 B 站页那样 10 行单屏（每行 44px 压扁：序号/模型名/task/赞/下载/时间挤一行），也行但信息更挤。
  3. v1 是否连 NVS 缓存一起做（多 ~40 行）。

---

## 7. 实施记录（2026-12-21 已上板实测）

| 项 | 结果 |
|---|---|
| 画布 | 四块重排 **236 / 380 / 524 / 668**（y=326，120×120，gap 24）；顺序：音乐 / **开源榜** / 热搜 / 设置。`blkHF` 底 `#FFD21E`；`symHF` 白色 "HF"（prepare_font_assets 用 arialbd.ttf 出 60px，`custom:ai_ai_font_9e77165c..._ttf_60`，缺字 0）；`lblHF` 开源榜（16px OTF）；`glyphPool16` 文本补成 `音乐设置热搜开源榜` |
| 导出/同步 | `project_export(c)` → `D:/p4/ui/export` → 同步 `generated/ui_p4`（`ui.h`→`aidogui_ui.h` + sed）；新增 `fonts/ui_font_ai_ai_font_9e77165c..._ttf_60.c`；`aidogui_objects.h` 新增 `blkHF/lblHF/symHF` |
| 新组件 | `components/net_gate`（TLS 串行闸，照 S31）；`components/net_hf`（hf_trend.c + NVS `namespace "hf"` blob 缓存）；`components/ui_hf`（5 行×2 页终端绿，底滑返回）；`bili_hot.c` 套 `net_gate`；`main.c` 绑 `blkHF`→`hf_open_cb` + `hf_start()` |
| 字体坑 | ① `NAME_MAX` 与 `<limits.h>` 冲突（编译错）→ 改名 `HF_NAME_MAX`；② ♥/↓ 缺字（Montserrat 与 cn18 都没有 U+2665/U+2193）→ **照 S31 做法**：S31 的 `ui_font_28.c` 头部写着 `--font C:/Windows/Fonts/segoeui.ttf --size 28 --range …,0x2191,0x2193,0x2665`；这边用同一 `lv_font_conv` 生成 `components/ui_hf/fonts/ui_hf_font_22.c`（segoeui.ttf，22px bpp4，`--range 0x2665,0x2193`，仅 2 字形，源 4.2KB），页面上 `♥`(红 `#E0443E`) / `↓`(暗绿) 直接用该字体；sim 放大图已确认 |
| 模拟器 | `sim/main_hf.c` + 目标 **`p4_sim_hf`**，假数据=2026-12-21 curl 实测 10 条（含 43 字长名截断 `~`、0 下载、+ 新进标记） |
| 固件 | 3,519,104 → **3,557,360 B（+38,256 B）**；构建 20.3 s |
| 上板①（无缓存） | COM7 串口：`bili_hot: direct OK 10 items` @11.4s → `hf_trend: fetching` @16.0s → **`hf_trend: OK 10 items, first: deepseek-ai/DeepSeek-V4.1-Flash-1214` @18.1s**；无 `net gate timeout`；用户翻页日志 `ui_hf: page -> 1 / -> 0` 反复正常；40.1s 再次 fetch（点刷新）正常 |
| 上板②（复位看缓存） | `hf_trend: cache hit: 10 items (updated 01:48)` @2.0s → 开机即显旧榜 |
| 内存 | `alive, free heap = 25,686 KB`；**`internalDMA = 26 KB / min 5 KB`**（加 HF 任务前是 39 KB / min 1 KB；一升一降，峰值反而更稳，但稳态内少 13KB，后续还要加 TLS 类任务要留意） |

**已知边界**：`is_new` 只在"上次快照（含缓存）↔ 本次"之间比对，所以重启后首拉会把缓存里没有的都标 `+`；
`net_gate` 粗粒度串行，两个任务同时手动刷新时后者最多等 120s；hf 成功 1h / 失败 5min 与 S31 一致；AICPB 未做。
