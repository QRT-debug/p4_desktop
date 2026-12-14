# B 站热搜界面：S31 → P4 移植规划（2026-12-15）

> 结论先说：**UI 层能几乎原样搬（同为 LVGL 9.6.0），数据层和"入口"必须重做。**
> 真正的工作量在字库入固件、网络可达性、和首页没有宫格这三件事上，不在画界面。

---

## 1. 两端现状对照（都是查过的实数，不是印象）

| 项 | S31（`sample_project`） | P4（本仓 `p4_desktop`） | 移植影响 |
|---|---|---|---|
| 芯片 / 目标 | `esp32s31`（RISC-V） | `esp32p4` | 无关 |
| 屏 | 800×480 RGB | 1024×600 MIPI DSI（EK79007） | **布局要重算** |
| LVGL | 9.6.0（`components/lvgl` 内置 + `lv_conf.h`） | 9.6.0（managed component，走 Kconfig） | ✅ 控件 API 完全一致，代码可直搬 |
| 页面框架 | `scene_*()` 函数，主循环每帧调，`lv_obj_clean(lv_screen_active())` | 无 scene 框架：AiDoGUI 生成屏 + 手写页挂 `lv_layer_top()`（`settings_page.c` 58KB 是范本） | **入口/生命周期要重写**，绘制代码不用改 |
| 中文字库 | `ui_font_cn18` 全套（GB2312 一级 3755 字） | `components/ui_fonts/` **已在树里、但没人引用 ⇒ 不进固件**；设置页另有一套只含 340 字的 `settings_18/22` | **必须把 cn18 拉进构建** |
| 中文全量字库体积 | —（在 S31 上已跑通） | **实测：3980 字形 / 位图 319KB / ROM ≈ 366KB** | 固件 2.52MB → ≈2.9MB，6MB 分区无压力 |
| 数据源 | `bili_hot.c` → **PC 中转** `http://<PC>:port/api/bili.txt`（纯文本 `词\|热度`） | 没有任何 HTTP 客户端代码（只有 HTTP **服务端** `web_portal`） | **数据层从零写**，源可复用 |
| WiFi | `wifi_sta_connected()` | `net_wifi_state() == NET_WIFI_CONNECTED`（P4+C6 走 esp_hosted） | 改一行 |
| 首页 | 宫格 9 个 App，「B站」图标进入 | 大时钟 + 音乐 + 设置 + 状态图标，**没有宫格、没有"热搜"二字** | **入口要新开**（见 §4） |
| 主题 | `ui_theme_is_dark()` 两套配色 | `ui_theme_get()` 深/浅两套，`settings_load_dark()` 当前**恒 true** | 第一版只做深色即可 |
| 热更新策略 | 行槽预建，只改文字（`set_text_if_changed`） | 设置列表页已用同一套经验（HANDOFF_2026-12-13 第 46 行） | ✅ 照搬 |

---

## 2. 拆成 5 个模块（按依赖顺序）

```
[E 入口]  首页/设置 → ui_bili_show_from_cb()
                │
[ B 页面层 ] components/ui_bili/  ← 照 scene_bili.c 画，套 settings_page.c 的壳
                │  读快照（无锁拷贝）
[ A 数据层 ] components/net_bili/ ← 照 bili_hot.c 逻辑，源换成 P4 的 WiFi + HTTP
                │
[ C 字库 ]  components/ui_fonts ← 已存在，REQUIRES 即可
[ D 布局 ]  800×480 坐标 → 1024×600（§3 表）
```

### A. 数据层 `components/net_bili/`（新建，约 300 行，照抄为主）

直接搬 `sample_project/components/netapp/src/bili_hot.c` 的骨架，改动点只有 4 处：

| 改动 | S31 原样 | P4 要改成 |
|---|---|---|
| 线程等待 WiFi | `while(!wifi_sta_connected())` | `while (net_wifi_state() != NET_WIFI_CONNECTED)` |
| 任务创建后延时 | 22s（避开 weather/AQI 抢 TLS） | 无需错峰（P4 目前只有 SNTP），改 5s |
| 配置来源 | `app_cfg_get()->pc_host/pc_port` | 先写死 `CONFIG_APP_BILI_RELAY_HOST`，或用板子自己的配置页 |
| 缓存 | `data_cache_save/load("bili")` | 第一版**不做**（NVS 频繁写有寿命成本，10 分钟一次没必要） |

数据源两档（Step 0 决定了用哪档）：

- **① 直连**：`GET https://api.bilibili.com/x/web-interface/search/square?limit=10`
  需要：`CONFIG_MBEDTLS_CERTIFICATE_BUNDLE=y`（**当前未开**，`sdkconfig` 里查不到）+ `esp_crt_bundle_attach`。
  风险见 §6 第 1 条 —— S31 在同一网络上就是死在这一步。
- **② PC 中转**（兜底，已验证可用）：`sample_project/tools/pc_monitor_server.py` 已有
  `/api/bili.txt`（`fetch_bili()` 第 325 行，5 分钟缓存，输出 `词|热度` 每行一条）。
  板子只发 HTTP，不碰 TLS —— 代价是 PC 要开机。

### B. 页面层 `components/ui_bili/`（新建，约 400 行）

**壳**照 `settings_page.c`：`lv_layer_top()` 上建一个全屏容器，`page_build()` / `page_destroy()` 成对，导出
`ui_bili_show()`（带锁）和 `ui_bili_show_from_cb()`（回调内用，不再加锁 —— 这条是 HANDOFF 第 57 行踩过的坑）。

**里子**照 `scene_bili.c`：`bl_row_t s_row[10]` 行槽预建 + `set_text_if_changed()` + `sanitize()`（缺字换 `?`）
+ `fmt_heat()`。这三个函数可以**一字不改**直接搬（它们只依赖 `lv_font_get_glyph_dsc`，P4 同版本）。

**唯一要换的机制**：S31 靠 `frame % 25` 轮询，P4 没有主循环 ⇒ 用一个常驻 `lv_timer`（200ms）：
读 `bili_get()` 快照 → 比 `gen/state/count` → 变了才 `fill`。timer 在 `app_main` 建一次，页面不可见时直接 return（同
`player_spec_tick` 的写法），避免页面开关反复建删 timer。

### C. 字库（零代码，但必须做对）

`components/ui_fonts/` 已经有全套 `cn18 / cn18b / cn18c / cn18d / cn_punct`，靠 `fallback` 链起来，
**五份必须一起编**（`ui_fonts.h` 头注释写明了，少一份会缺一段字 + 链接报 undefined）。
新组件加 `REQUIRES ui_fonts` 即可把它拽进固件。

实测代价：3980 字形 / 位图 319KB / 含 dsc+cmap 估算 **≈366KB ROM**。

### D/E 见 §3、§4。

---

## 3. 布局换算（800×480 → 1024×600，逐项给数）

S31 原稿：行高 34、10 行、正文 18px、词最多 26 字、热度右对齐 x=660。

P4 上 600 高有富余，**不加行数**（接口就 10 条，加行=空行），改成**拉开行距 + 右移热度列 + 词放宽到 32 字**：

| 元素 | 坐标 / 尺寸（1024×600） | 依据 |
|---|---|---|
| 返回按钮 | 46×26 @ (32, 6) | 与 S31 同尺寸，与 P4 设置页返回键一致 |
| 主标题 `BILI / HOT SEARCH` | x=32, y=36, 32px, B站粉 `0xFB7299` | 字号需在 Kconfig 开 `LV_FONT_MONTSERRAT_32`（P4 现在只开到 24） |
| `UPD 12-15 01:2x` | x=700, y=44, 14px 弱色 | 时间取 `net_time_get_hhmm()`，不自己 `strftime`（P4 的 TZ 在 `app_main` 已设 CST-8） |
| 状态 `OK / ..` | x=880, y=44, 14px 粉 | 同 S31 |
| 刷新按钮 | 44×30 @ (940, 40) | S31 是 748（贴右 8px），等比换算到 940 |
| 副标题 `TRENDING NOW / TOP 10` | x=32, y=84, 14px 弱色 | 不变 |
| 分隔线 | x=32, y=108, w=960, h=1 | 右边距 32 |
| 行区起点 | y=130，行高 **42**，10 行 → 到 y=550 | 42×10=420，600-550=50 留给页脚 |
| 序号 `#01` | x=32, y+12, 18px, 粉 | — |
| 热搜词 | x=80, y+6, **cn18 18px**, 最多 **32 字** | (880-80)/18≈44，留余量取 32（S31 是 26） |
| 热度 `39.4M` | **右对齐 x=960**, y+12, 18px 弱色 | S31 是左对齐 x=660；P4 面板宽，右对齐更整齐 |
| 行分隔线 | x=32, 宽 960，`y + 40` | 只画 9 条（末行不画） |
| 页脚 `BILIBILI.COM / HEAT SCORE` | x=32, y=566, 14px 弱色 | — |

文字一律**左对齐像素定位**（`lv_obj_set_pos`），不用 flex —— S31 就是这么写的，改了要重新量一遍，不值得。

---

## 4. 入口（这一项要你拍板）

P4 首页是 AiDoGUI 画布生成的（大时钟 + 音乐 + 设置），**没有"热搜"两个字，也没有宫格**。三条路：

| 方案 | 做法 | 代价 | 我的判断 |
|---|---|---|---|
| **A. 设置页加一行「B站热搜」** | 手写 `settings_page.c` 里加一行 button（约 15 行） | 零画布风险；入口藏两层 | **v1 就这么干** |
| B. 画布加方块 | 回 AiDoGUI 改 `p4.aid` → 重导出 → 同步 `generated/ui_p4` | 动设计资产 + 字库要重出（"热搜"字）；导出会覆盖现有手工绑定 | v2 再做，先问你 |
| C. 首页双击时钟 / 右滑 | 运行时给 `lblTime` 绑事件 | 零画布改动，但**用户发现不了** | 只当调试后门 |

**建议：v1 走 A（设置页入口），B 等你决定要不要在首页给热搜留位置。**

---

## 5. 分步实施（含每步的验收物）

| 步 | 做什么 | 产出 | 预计 |
|---|---|---|---|
| **0** | **网络探针**：临时组件里开 cert bundle，`GET https://api.bilibili.com/x/web-interface/search/square?limit=10`，串口打 http code + 首 80 字节；同一次再打一次 PC 中转的 `/api/bili.txt` | 串口日志：**直连通不通** | 0.5h |
| 1 | 写 `net_bili`，按 Step 0 结论选数据源，任务 + 互斥快照 + 10 分钟周期 | `bili: OK 10 items, #1 xxx (heat 5720875)` | 2~3h |
| **2** | **PC 模拟器先出图**：照 `sim/main_settings.c` 加一个 `main_bili.c` 目标，喂假数据，`--shot` 出 BMP 迭代布局 | 1024×600 截图（不烧板） | 3~4h |
| 3 | 上板：页面挂 `lv_layer_top`、入口接设置页、timer 200ms、真数据 | 真机 framebuffer 截图 + 串口日志 | 2~3h |
| 4 | 打磨：断网态（`..` + 保留上次内容）、缺字统计日志、刷新按钮、返回键、主题色对齐 | 验收清单全绿 | 2h |

合计 **1~1.5 个工作日**。第 2 步在模拟器里做，是这仓的既有玩法（`sim/` + `--shot`），能省掉大半烧板来回。

---

## 6. 风险与对策（按会不会挡住进度排序）

| # | 风险 | 证据 / 判断 | 对策 |
|---|---|---|---|
| 1 | **P4 直连 B 站 TLS 失败** | S31 实测：`esp-tls select() timeout`，PC 上 `curl` 却 200；同一网络很可能复现 | Step 0 先测；不通就走 PC 中转（代码现成），**不在这上面耗** |
| 2 | 字库把固件顶爆 | 实测 +366KB，2.52MB→≈2.9MB，分区 6MB | 无风险，但要**实测一次** `idf.py size` 记进 HANDOFF |
| 3 | 页面重建导致整屏同步、掉帧 | HANDOFF 2026-12-13 第 46 行 + AI RANK 页脏区 22 块的实测 | 行槽预建 + `set_text_if_changed`，**不 `lv_obj_clean` 重建行** |
| 4 | LVGL 锁自锁（fps 归零 / WDT） | 2026-12-10 已踩：回调里再 `lock()` 自锁 | 入口提供 `_from_cb` 版本；页面内所有创建/销毁都在 `ui_lock()` 内 |
| 5 | 生僻字显示成方块 | 热搜词常有生僻字，字库只有 GB2312 一级 | 搬 `sanitize()`（缺字→`?`），并 `ESP_LOGI` 记缺字数 |
| 6 | 刷新时把温度/时钟任务饿死 | — | 数据任务优先级 3（低于 LVGL），单次 TLS 加 12s 超时 |

---

## 7. 明确不做的事

- **不手改 `generated/ui_p4/`**（重导出会覆盖，仓规）
- **不手往字库里加字**（HANDOFF 第 61 行：必须脚本提取 + 重生成）
- 第一版**不做**：动画切换、热度条形图、点击进 B 站（板子没浏览器）、PC 推送（只拉）
- 第一版**不动**：主题切换（现有 `settings_load_dark()` 恒 true）

---

## 8. 待你拍板的两件事

1. **入口**：v1 走"设置页加一行"可以吗？还是直接回 AiDoGUI 在首页画布上给热搜留个方块？
2. **数据源底线**：如果 Step 0 直连不通，接受"PC 上跑一个中转脚本"这个前提吗？（S31 现在就是这么跑的）

---

## 9. 实施记录（2026-12-15，已上板验证）

### 结果

| 项 | 实测 |
|---|---|
| 数据源 | **直连 HTTPS 通了**（不用 PC 中转）：`bili_hot: direct OK 10 items, #1 … (heat 455550)`，开机后约 11.5s 拿到 |
| 中转兜底 | 代码保留（`CONFIG_APP_BILI_RELAY="host:port"`，空则只直连；直连失败一次自动切中转并记 `s_direct_dead`） |
| 固件体积 | 2,556,064 → **3,519,104 B（+963 KB）** = cn18 五件套 + TLS 栈/证书包(200 张) + 新组件。app 分区 6MB，仍余 ~2.4MB |
| 内部 DMA 余量 | 静止 **39 KB**（历史基线 36~37KB 正常）；**TLS 握手瞬间 min 掉到 1 KB** 后恢复 —— 以后若同时开音乐(I2S DMA)要留意这 1 秒窗口 |
| 上板 | 点首页「热搜」→ `ui_bili: bili page built` → 返回键 `bili page hidden`，反复开合正常 |

### 实际落地文件

- `components/net_bili/{include/bili_hot.h, bili_hot.c, CMakeLists.txt}`：抓取任务（优先直连，失败切中转）；`REQUIRES esp_http_client mbedtls net`
- `components/ui_bili/{include/ui_bili_page.h, ui_bili_page.c, CMakeLists.txt}`：页面（`lv_layer_top()` 全屏页，照 `settings_page.c`）；`REQUIRES lvgl net_bili ui_fonts espressif__esp_lvgl_adapter`
- `main/main.c`：`blkBili` 点击 → `bili_open_cb()` → `ui_bili_show_from_cb()`；`bili_start()` 在 `net_wifi_start()` 后调用
- `main/Kconfig.projbuild`：新增 `APP_BILI_RELAY`
- `sim/main_bili.c` + `sim/CMakeLists.txt` 新目标 `p4_sim_bili`（假数据出图，`--shot out.bmp`，`--state ok|loading|fail`）

### 与 §3 表格的偏差（实测版面）

- 标题用 `lv_font_montserrat_24`（P4 只开到 24，没为 32 去改 sdkconfig）；序号/热度用 16；其余照表。
- 分隔线 / 行线从 C_LINE 取色（`#2B3240`），页脚 y=566；行区 y=130+42*i。

### 遗留

- 无缓存：重启后到首次抓取成功（约 12s）之间页面显示 `--` / 空行（S31 有 NVS 缓存，本版没做）
- 缺字统计只在 `sanitize()` 里替换成 `?`，没有逐条打日志（要看缺字时再加）
