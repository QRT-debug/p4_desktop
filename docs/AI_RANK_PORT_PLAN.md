# 国内 AI 产品榜（AICPB）：S31 → P4 移植规划（2026-12-21）

> 口径：本文指 S31 工程 `sample_project` 的 **国内 AI 产品榜（AICPB · China AI Rankings）**
> （`components/netapp/src/ai_rank.c` + `components/ui/src/scene_ai_rank.c`，站点 `aicpb.com`）。
> 同一天刚落地的 HF 开源热榜（`docs/HF_TREND_PORT_PLAN.md`）的骨架直接复用。
>
> **2026-12-21 更正**：初版 §3.2 做成了「5 行×4 页」翻页——**作废**。S31 这页是**整页竖向滚动**
> （2 分节头 + 20 行、原生惯性滚动 + 右侧滚动条），现按 S31 原样改回滚动显示。

---

## 1. S31 现在这页是什么（源码事实）

| 项 | 值 | 出处 |
|---|---|---|
| 接口 | `https://www.aicpb.com/ai-rankings/products/china-ai-rankings`（可直连） | `ai_rank.c:42` |
| 返回 | gzip 27KB / 解压 121KB；完整榜单只在 SSR HTML 的 `<script type="application/ld+json">` 里 | `ai_rank.c:1-20` |
| 数据 | **两份 ItemList**：`by Website Visits`（网站榜，按访问量）与 `by App`（App 榜，按 MAU），各 10 条；每条只有 **position + 中文产品名**，**没有访问量数值** | `ai_rank.c:181-229` |
| 解析 | 零 JSON 库：锚点 `"position":` → 其后首个 `"name":"…"`；gzip 用 `esp_rom` 自带 `miniz`（`tinfl_decompress_mem_to_mem`），解压失败自动回退普通请求 | `ai_rank.c:118-311` |
| 中文名 | S31 面板字库只有 ASCII ⇒ 内置 20 条「中文→英文」映射表（未命中 → `AI PRODUCT #N`），**英文当主行、中文原名当副行** | `ai_rank.c:57-98`、`scene_ai_rank.c:331-364` |
| 刷新 | WiFi 就绪后等 6s 首拉；成功 **24h** / 失败 30min；NVS 缓存 `data_cache("ai")`（~2.7KB）；成功后 `gen++` 让 UI 感知 | `ai_rank.c:315-399` |
| **页面** | **800×480 单页垂直滚动**：2 个分节头（WEBSITE / BY VISITS、APP / BY MAU）+ 20 行（行高 104 = 序号框 60 + 英文 24 + 中文 18 + 口径 20）+ 右侧滚动条；左上返回、右上刷新、底部 `AICPB.COM / SWIPE TO SCROLL` + `UPD`；**无分页、无翻页钮、无进度方块** | `scene_ai_rank.c:217-321` |
| 配色 | 深色终端绿：底 `#0E1412` 字 `#B9D4C0` 暗 `#6E8577` 线 `#24342A` 框 `#151D18` 强调 `#4FD08A` | `scene_ai_rank.c:61-70` |
| 踩过的坑 | 刷新只改文字不重建；`build` 时 `lv_obj_clean` 后必须清空静态指针（否则野指针崩溃）；中文按 UTF-8 边界截断；`font_covers()` 判缺字降级 `-` | `scene_ai_rank.c:117-169, 223-230` |

**2026-12-21 PC 端实测**（`curl -H "Accept-Encoding: gzip"`）：

```
HTTP 200 / 27,308 B(gzip) → 121,722 B / 1.37 s
Edition: China AI Rankings by Users — Jun 2026 Edition
dateModified: 数据集 2026-07-08 ; 两份 ItemList "Jun 2026"
页面正文: "updated monthly" 出现 12 次  ← ★ S31 注释写的「季度更新」今天已变「月度」文案
```

今天解析出的 20 条（最长 21 字，`腾讯元宝-「DeepSeek+」智能新体验`）：

| # | 网站榜（by Website Visits） | App 榜（by App MAU） |
|---|---|---|
| 1 | DeepSeek | 豆包 - 字节跳动旗下 AI 助手 |
| 2 | 纳米AI搜索 | 千问 - 阿里最强模型官方AI助手 |
| 3 | 豆包｜抖音 | 夸克-阿里AI旗舰应用 |
| 4 | 纳米AI | DeepSeek - AI 智能助手 |
| 5 | AI 搜索｜百度 | 腾讯元宝-「DeepSeek+」智能新体验 |
| 6 | 千问 qianwen.com｜阿里 | 百度网盘 |
| 7 | Kimi｜月之暗面 | 即梦AI - 抖音旗下AI图片和视频工具 |
| 8 | Qwen.ai｜阿里 | Kimi |
| 9 | 百度文库 | 可灵AI - AI图片&视频创作工具 |
| 10 | 腾讯元宝 | 纳米AI - 首创多智能体蜂群 |

---

## 2. P4 侧现状（对照 2026-12-21 已上板的 HF 页）

| 项 | P4 现状 | 对本次移植的含义 |
|---|---|---|
| TLS 串行闸 | `components/net_gate` 已落地，bili + hf 共用 | ai 直接接进同一把闸（第 3 个 HTTPS 任务），首拉错峰 **5s / 10s / 15s** |
| 数据层模板 | `components/net_hf`（PSRAM 缓冲 + 静态快照 + 互斥 + **NVS blob 缓存** `namespace "hf"` + 任务栈 8192） | `net_ai` 照它写；缓存 blob 从 S31 的 `data_cache("ai")` 换成同样的 NVS 写法（namespace `"ai"`） |
| 页面模板 | `components/ui_hf`（`lv_layer_top` 全屏页、槽预建、`set_text_if_changed`、`lv_timer` 500ms 轮询、底滑返回、左上返回、右上刷新） | `ui_ai` 外壳照抄；**内容区按 S31 改成滚动容器**（HF 的分页/翻页钮/进度方块不搬） |
| **中文字库** | `ui_fonts` cn18 链共 **3,879 个码位**（GB2312 一级 + 标点），16px 池 `glyphPool16` 已有「榜」 | ★ 实测今天 20 条中文名**缺字 0**（含 `｜` `「」` `&`）⇒ **不需要 S31 的映射表当主行**，中文原名可直接显示；`font_covers()` 仍留作保护 |
| 页面字号 | 中文字库只有 **18px** 一档（cn18）；英文有 Montserrat 14/16/18/20/22/24（28 未启用） | 中文主行只能是 18px；英文副行用 Montserrat 16；序号用 Montserrat 24 |
| gzip | P4 IDF `components/esp_rom/include/miniz.h` 提供 `tinfl_decompress_mem_to_mem`（`REQUIRES esp_rom`） | S31 的 gzip 逻辑可原样搬；失败仍自动回退 plain（160KB 缓冲在 PSRAM，随便放） |
| 触摸 | P4 是电容触摸 + LVGL 9.6 原生滚动（惯性 + 滚动条） | 与 S31 同为 LVGL 9，`lv_obj_set_scroll_dir(VER)` + `LV_SCROLLBAR_MODE_ACTIVE` 直接照搬 |
| 首页入口 | 画布 `Screen1` 现在 **4 块**：音乐 236 / 开源榜 380 / 热搜 524 / 设置 668（120×120 @y=326，gap 24，居中） | 加第 5 块要重排为 **164 / 308 / 452 / 596 / 740** + 改 AiDoGUI 画布 + 重导出；详见 §3.3 |
| 固件/内存基线 | 固件 **3,557,648 B**（app 分区 6MB）；`internalDMA` 26KB / min 5KB；PSRAM 余 ~25MB；NVS 分区 24KB（bili 1.1KB + hf 1.3KB） | 增量估算见 §5 |

---

## 3. 移植设计

### 3.1 数据层 `components/net_ai/`（照抄为主，约 400 行）

`ai_rank.h` / `ai_rank.c`（命名沿用 S31：`ai_rank_data_t` / `ai_rank_start()` / `ai_rank_refresh_now()` / `ai_rank_get()`）：

- 缓冲：`s_rx` 32KB（gzip）+ `s_txt` 160KB（解压），`heap_caps_malloc(MALLOC_CAP_SPIRAM)`，首次用时分配（同 S31）。
- 解析函数原样搬：`gz_payload()` + `parse_list()` + `parse_page()`；锚点 `by Website Visits` / `by App`（今天实测各 1 次）+ `"position":` → 其后首个 `"name":"`。
- **两处小改**：
  1. `month`：S31 取全文首个 `dateModified`（= 数据集的 `2026-07-08`，S31 日志里 `cache hit: 2026-07-08` 就是这么来的）；改成从 `by Website Visits` 之后再找 `"dateModified":"`，拿到 `Jun 2026`，页面显示 `DATA Jun 2026`。
  2. 结构保留 `name[32]`（英文映射，副行用）+ `cn[96]`（中文原名，主行用）⇒ 20 条映射表继续保留（只作英文副标；副标可留空）。
- 缓存：`ai_cache_save/load` 照 `hf_trend.c`（NVS namespace `"ai"`，key `"snap"`，~2.7KB blob），`ai_rank_start()` 先读缓存再起任务（开机 2s 内出旧榜）。
- 周期：成功 24h / 失败 30min；首拉等 **15s**（排 bili 5s、hf 10s 之后）；fetch 外套 `net_gate_take(120000)` / `net_gate_give()`（与 bili、hf 共用）。
- 任务栈 8192，`s_tmp` 等大结构放静态（`net_hf` 同款）；`REQUIRES esp_http_client mbedtls net net_gate nvs_flash esp_rom`。

### 3.2 页面层 `components/ui_ai/`（新建，约 450 行；**按 S31 原样：整页竖向滚动**）

**版面（1024×600，终端绿）**——上方线框即按此画：

```
固定头部（不随滚动）：
y6     [<] 返回 46×28 @32
y36    AI PRODUCTS / CN (Montserrat 24)     DATA Jun 2026 (14, 右对齐到 992)   OK/ERR (14 @888)   [↻ 44×30 @948]
y108   分隔线 32→992

滚动视口（x=0, y=112, w=1024, h=436 → 到 548；pad_right 14 留给滚动条）：
  分节头 1  y=0   (高 52)：WEBSITE / BY VISITS（Montserrat 20, #4FD08A） + 细线
  10 行     行高 92，共 920：
      [62×62 框 @x32, #151D18，框内 #01 Montserrat 24 #4FD08A]
      x=112：主行 中文产品名（cn18 18px, #B9D4C0） @+8
             副行 英文映射名（Montserrat 16, #6E8577） @+34（空则不写）
             标签 WEB / VISITS 或 APP / MAU（Montserrat 14, #6E8577） @+58
      行末细线 32→980
  分节头 2  APP / BY MAU + 10 行（同样 920）
  ⇒ 内容总高 ≈ 1956，一屏约 4.7 行（底部露出半行当滚动提示）
  右侧滚动条：宽 8，色 #6E8577（opa 80），圆角 4，ACTIVE

固定页脚（不随滚动，位于手势带之上）：
y560   AICPB.COM / SWIPE TO SCROLL（14, #6E8577）@32     UPD MM-DD HH:MM（14，右对齐到 992）
       （底 20px 是 ui_back_gesture 的手势带：底部上划返回）
```

- **容器**：`lv_obj_create(root)`，`lv_obj_set_scroll_dir(VER)`、`LV_SCROLLBAR_MODE_ACTIVE`、透明底、无边框、pad 0、`pad_right 14`（滚动条画在 padding 区，同 S31 `scene_ai_rank.c:281-295`）；子对象手动 `lv_obj_set_pos` 定位（不依赖 flex，同 S31）。
- **全部预建**：2 分节头 + 20 行（22 组）在 `page_build()` 一次建完；`fill_list()` 只改文字（`set_text_if_changed`）；`timer 500ms` 轮询 `count/state/gen` 变化才 `fill_list()`；**数据变化绝不清空/重建，滚动位置自动保留**。条数不足 10 时 `clear_row()` 清文字（同 S31 `scene_ai_rank.c:389-407`）。
- 头部 `DATA Jun 2026`、状态 `OK | ERR <http> | .. | --`、`UPD MM-DD HH:MM`（本机时刻）。
- 左上返回、右上刷新（`ai_rank_refresh_now()`）、**底部上划返回**（`ui_back_gesture_attach(root, cb)`，随 root 删除）——与 HF 页同款。
- 缺字保护：中文名先 `utf8_trunc` 再 `font_covers`，不覆盖则显示 `-`（今天实测 0 缺字，纯保险）。
- 和分页版的差别（已删）：没有翻页钮、没有左右滑翻页、没有 10 个进度方块——S31 本来就没有。
- `CMakeLists.txt`：`REQUIRES lvgl net_ai ui_fonts ui_back_gesture espressif__esp_lvgl_adapter`。

### 3.3 入口：首页第 5 块（AiDoGUI 画布 `D:\p4\ui`）

- 五块重排（120×120 @y=326，gap 24，整体居中）：

| 顺序 | 方块 | x（旧→新） | 内容 |
|---|---|---|---|
| 1 | `blkMusic` | 236 → **164** | 现有 |
| 2 | `blkHF` | 380 → **308** | 现有（`symHF`/`lblHF` 跟着移） |
| 3 | **`blkAI`（新）** | **452** | 底 `#4C9AFF`（S31 AI 方块的蓝）、圆角 36；`symAI` 白色 "AI" 60px（`prepare_font_assets` 用同一 `arialbd` 源、`characters:"AI"` 新出一个 60px 资源）；`lblAI` 16px "AI榜" |
| 4 | `blkBili` | 524 → **596** | 现有（`imgBili` 533 → **605**，保持 +9 偏移） |
| 5 | `blkSet` | 668 → **740** | 现有（`lblSet`/`symSet` 跟着移） |

- `glyphPool16` 文本补 **"AI"** 两字 → `音乐设置热搜开源榜AI`（「榜」已有）。
- 新增 canvas 事务 → 用户接受 → `project_export(c)` → 同步 `generated/ui_p4`（`ui.h`→`aidogui_ui.h` + sed）→ `aidogui_objects.h` 应新增 `blkAI / lblAI / symAI` 与新字体资源文件。
- `main/main.c`：`ai_open_cb` → `ui_ai_show_from_cb()`；`blkAI` 绑 `LV_EVENT_CLICKED` + 按压反馈；`ai_start()` 放 `hf_start()` 之后；`main/CMakeLists.txt` REQUIRES 加 `ui_ai net_ai`。

### 3.4 模拟器 `p4_sim_ai`

`sim/main_ai.c`（假数据 = 今天实测 20 条）+ `sim/CMakeLists.txt` 新目标 `p4_sim_ai`（编 `ui_ai_page.c` + `ui_back_gesture.c` + cn18 五件套），`--shot` 出 BMP → 转 `design/ai_page_sim.png` 供看版面（首屏应看到分节头 1 + 4.7 行 + 滚动条）。

---

## 4. 分步实施

1. **页面 + 模拟器**（假数据）：`ui_ai` + `p4_sim_ai`，`--shot` 看首屏（分节头/行距/字号/滚动条/半行提示），再滚到 APP 分节确认第二段。
2. **数据层**：`net_ai`（gzip+解析+NVS 缓存+net_gate），先只做编译验证。
3. **画布**：AiDoGUI 改 5 块 → 用户接受 → 导出同步 `generated/ui_p4`。
4. **接线**：`main.c` 绑定 + `ai_start()` + CMake。
5. **构建 + 烧录 + 串口验证**：`ai_rank: gzip 27308 -> 121722` → `parsed web=10 app=10, #1 … / …`；复位看 `cache hit`；页面 `ui_ai: page built / hidden`；`net gate timeout` 不出现；读 `internalDMA`；真机滑动确认惯性滚动、底滑返回、滚动位置在刷新后不被重置。
6. 更新 `docs/UI_BACK_GESTURE.md`（接入清单）、本文档补实施记录、写 `.workbuddy/memory/2026-12-21.md`、提交。

---

## 5. 风险与数值预算

| 项 | 预估 | 依据 / 对策 |
|---|---|---|
| TLS 并发 | 3 个 HTTPS 任务（bili / hf / ai）共用 `net_gate`；错峰 5 / 10 / 15s | 实测单次握手 internalDMA min 掉到 5KB（加 HF 后）；串行后峰值不叠加 |
| 内部 RAM | 新增任务栈 **8192** → 稳态 `internalDMA` 26KB → **约 17~18KB**（估，待实测） | hf 任务 8192 栈上线时稳态 39→26KB；若实测偏低可降到 6144（本任务无大栈变量） |
| PSRAM | 数据缓冲 +32KB +160KB = **+192KB**；页面对象约 22 组（~130 个 LVGL 对象，同 S31） | 余 25MB，无压力 |
| Flash | 新增代码 ~10–14KB，**无新字库**；3,557,648 → **≈3.57MB** | app 分区 6MB，余 ~2.4MB |
| NVS | +~2.7KB（namespace `"ai"`） | 24KB 分区：bili 1.1 + hf 1.3 + ai 2.7 ≈ 5.1KB + 开销，够 |
| gzip | P4 `esp_rom` 有 miniz；若 ROM 不提供 → 自动回退 plain（121KB，PSRAM 缓冲 160KB 已备） | `ai_rank.c` 自带 `s_use_gzip=false` 回退分支 |
| 站点改版 | 纯字符串锚点；锚点消失 → parse fail → 保留旧缓存并标 `ERR` | 今天实测锚点各命中 1 次；解析失败不影响已有缓存 |
| 滚动与手势 | 滚动容器占 y112–548；底部 20px 手势带在其下方，互不重叠；从列表里拖动=滚动，从底边 20px 上划=返回 | 同 S31 的 `SWIPE TO SCROLL`；`ui_back_gesture` 层在 `lv_layer_top` |
| 语种/长度 | 最长 21 字（cn18 18px ≈ 378px），行文字区宽 ~860px 足够；仍留 `utf8_trunc` | — |

**工作量**：0.5~1 天（HF 页同款外壳，界面层基本照抄，主要时间在画布 5 块重排与上板验证）。

---

## 6. 明确不做 / 待你定

不做：
- **访问量数值**：JSON-LD 只有排位+名字，数值在正文表格里；S31 没抓，这里也不抓。
- AICPB 的其他榜（全球榜等）/ 详情页跳转。
- 不做 10 条以外的数据、不做 AICPB 的月度历史对比。
- 不做翻页/进度方块（S31 没有，初版规划里的分页方案已作废）。

待你定（3 件，定了就开工）：
1. **主行用中文还是英文**：P4 有全量中文字库，我建议 **中文原名当主行（18px）+ 英文映射名当副行（16px）**；要 1:1 照 S31 就反过来（英文 24 主行 + 中文 18 副行，映射表照搬）。
2. **标签**：`AI榜`（S31 首页同款）还是 `国内榜`；它放在「开源榜」和「热搜」之间（顺序 音乐 / 开源榜 / AI榜 / 热搜 / 设置）。
3. 页脚/页头口径写 `AICPB.COM / SWIPE TO SCROLL` 与 `DATA Jun 2026`（今天的站点文案是 monthly，S31 当时写 QUARTERLY 的 `/ QUARTERLY` 后缀我就不加了）—— 可以吗？


---

## 7. 实施记录（2026-12-21 已上板实测）

### 结果

| 项 | 实测 |
|---|---|
| 画布 | 五块重排 **164 / 308 / 452 / 596 / 740**（音乐 / 开源榜 / **AI榜** / 热搜 / 设置，120×120 @326，gap 24）；`blkAI` 底 `#4C9AFF`、`symAI` 白 "AI" 60px（`prepare_font_assets` arialbd `characters:"AI"` → `custom:ai_ai_font_9e77165c..._ttf_60`）、`lblAI`「AI榜」；`glyphPool16` → `音乐设置热搜开源榜AI`；用户接受（rev 4）→ 导出 → 同步 `generated/ui_p4`（变动：`aidogui_objects.h` +blkAI/lblAI/symAI、`screens/ui_screen1.c`、16px otf 与 60px ttf 字体、`.aidogui-export.json`） |
| 新组件 | `components/net_ai`（`ai_rank.c/h`：gzip+JSON-LD 解析、NVS `"ai"` 缓存、net_gate、15s 错峰、24h/30min）；`components/ui_ai`（`ui_ai_page.c/h`：整页滚动 2 分节头+20 行预建、500ms 轻量轮询 `ai_rank_poll_meta`、底滑返回、刷新按钮、左上返回）；`sim/main_ai.c` + 目标 `p4_sim_ai`（`--shot` / `--scroll y`） |
| 固件 | 3,557,648 → **3,568,800 B（+11,152 B）**；`internalDMA` 静止 **30 KB / min 0 KB**（握手瞬间 <1KB，成功后恢复；加本页前 26 KB / min 5 KB）；`free heap` ≈ 25.5 MB |
| 上板①（复位后首拉） | COM7：`bili_hot: direct OK 10 items` @7.7s → `hf_trend: OK` @14.6s → **`ai_rank: gzip 27095 -> 121722 bytes` / `parsed web=10 app=10, #1 DeepSeek / Doubao (edition Jun 2026)` @20.7s**；手动刷新再次 27308→121722 @37.1s OK；无 `net gate timeout` |
| 上板②（复位看缓存） | 1.9s：`hf_trend: cache hit: 10 items` + **`ai_rank: cache hit: web=10 app=10 (Jun 2026, updated 12-21 02:39)`** → 开机即出旧榜 |
| 页面 | 串口见 `ui_ai: ai page built` / `hidden` 反复正常；模拟器截图 `design/ai_page_sim*.png`（含滚到 APP 分节） |
| 字号/坑 | ① `lv_font_montserrat_28` 在固件与 sim 均未启用 → 序号改 **24**；② `snprintf("%s", d->month)` 触发 `-Werror=format-truncation` → 用 `%.15s` |

### ★ 上板过程中修掉的两个内存/栈问题（都不是逻辑错，是资源）

1. **TLS + AES-DMA 抢内部 DMA 堆**（首次上板）：hf 报 `ESP_ERR_HTTP_INCOMPLETE_DATA`、ai 报 `ESP_ERR_HTTP_FETCH_HEADER`，底因 `esp-aes: Failed to allocate memory`（P4 AES-DMA 解密一条 TLS record 需要 `AES_MAX_CHUNK_WRITE_SIZE=8KB` 对齐内部 DMA 缓冲 ×输入/输出）。当时 `internalDMA` 19KB/min 0。对策（两件）：
   - 打开 `CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY=y`（本地 sdkconfig，**sdkconfig 被 git 忽略**，换机会话需保持该值）：把 7 个大静态快照挪 PSRAM（`EXT_RAM_BSS_ATTR`）：`bili s_snap`、`hf s_snap/s_tmp`、`ui_hf s_data`、`ai s_snap/s_tmp/s_infl`、`ui_ai s_data`；`.ext_ram.bss` 0x3224 → **0x5d14**。
   - 量栈水位后缩栈：bili 8192→**6144**（峰值用 4160）、hf 8192→**5120**（3132）、ai 8192→**5120**（3112）→ 内部堆回暖到 30KB。
2. **`tinfl` 的 10KB 状态结构在栈上**（缩栈后 ai 报 `Stack protection fault` in `ai_rank`）：S31 的 `ai_rank` 栈就是 **12288**（hf 10240 / bili 8192），因为 `tinfl_decompress_mem_to_mem` 把 `tinfl_decompressor`（~10.4KB）放调用者栈上。P4 给不起 12KB 栈 ⇒ 改为直接调底层 **`tinfl_decompress()`**（同 ROM 0x4fc000f8 实现）+ 状态结构 `static EXT_RAM_BSS_ATTR tinfl_decompressor s_infl` 放 PSRAM；封装 `inflate_raw()` 循环喂输入/输出（`TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF`）。之后 ai 栈稳定（水位 2008/5120，无 panic）。

### 已知边界

- `internalDMA min=0`：三次握手共用 `net_gate` 串行，但单次握手+证书验证仍会把内部 DMA 堆压到 <1KB（成功后回 30KB）。**再加第 4 个 HTTPS 任务就很可能复现 esp-aes 失败**；要加就先考虑 `CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP` 或把某些内部分配挪 PSRAM，再上。
- 缺字 0（今天 20 条名全由 cn18 覆盖）；若站点以后出现 cn18 没有的字，主行会降级成英文映射名，副行显示 "-"。
- 数据无访问量数值（JSON-LD 本来就没有）。
- `sdkconfig` 的 `CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY=y` 不在仓库里（被忽略），已在上面记录。
