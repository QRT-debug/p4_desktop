# 2026-12-13 开工：WiFi 扫描漏 AP（CU_zruk）——明天从这里查

## 现在的结论（不要再重复今天做过的试验）

板子能扫到的 AP 是稳定的 7~9 个，但**用户的 CU_zruk（电脑实测 92% 信号、802.11n、2.4G，BSSID 8c:02:cd:f0:f4:b6）永远扫不到**；
同一路由器的 `CU_zruk_5G`（...:b7）扫不到是正常的（C6 只支持 2.4G）。

### 今天已经排除的（别再试一遍）

| 假设 | 试验 | 结果 |
|---|---|---|
| 结果被 `get_ap_num` 截断 | 改用缓冲区容量做入参 | 修好了"数量只有 2 个"的问题，但仍漏 CU_zruk |
| 返回数组里混着空槽 | 过滤 `rssi==0 && ssid 空` | 修好了"全是隐藏网络"，仍漏 |
| 国家码只扫 1~11 | `esp_wifi_set_country(CN, 1..13)`，读回 `cc=CN nchan=13` | 生效，仍漏 |
| 主动扫描 probe 发不出去 | 改 `WIFI_SCAN_TYPE_PASSIVE` + 300ms/信道 | **AP 数 2~4 → 9**（明显改善），仍漏 |
| `show_hidden=true` 有帮助 | 打开 | **副作用：C6 把所有 SSID 返回成空**，已回退 |
| 扫描覆盖取决于"STA 是否已配置" | 配 SSID=CU_zruk、密码留空、不连接 | 状态对（`configured, NOT connecting`），**仍漏** |

**上午能扫到 CU_zruk 的那次**（`scan got 9 ap(s), first='CU_zruk' rssi=-47`）是**已配 SSID 且正在连接**的状态，
但那次的扫描参数是默认值（主动、120ms）——所以"配置与否"这条也不成立。

## ★★★ 硬数据（2026-12-12 17:4x 从用户电脑 netsh 抓的，字段名是"频道/波段"不是"信道"）

```
SSID 4 : CU_zruk
  身份验证   : WPA2 - 个人
  加密       : CCMP
  BSSID 1    : 8c:02:cd:f0:f4:b6
  信号       : 92%
  无线电类型 : 802.11n
  波段       : 2.4 GHz
  频道       : 5
```

**结论：信道 5（在 1~11 内）、标准 WPA2-CCMP、92% 信号、802.11n。**
⇒ **三项全部排除**：不是 12/13 信道、不是 WPA3/PMF、不是信号太弱。
⇒ 同一个扫描里 CMCC-CcPm（频道 11 / 16%）、CU_H36c（频道 9 / 65%）板子都能扫到，
   唯独 92% 的 CU_zruk 扫不到 ⇒ **C6 的扫描通道丢了它**。

## 明天的排查方向（C6 侧，不是 host 参数）

1. **C6 协处理器固件版本**：`esp_hosted` 的 slave 固件；
   老版本有扫描结果不全的已知问题，先看版本号再决定要不要升。
2. **C6 的扫描信道掩码**：host 侧 `esp_wifi_get_country` 读回 13，但 C6 内部实际扫的信道可能没跟着变。
   验证办法：`esp_wifi_set_channel(12/13)` 后读 RSSI，或在 C6 侧打印扫描的信道列表。
3. **`esp_hosted` 的 remote scan 实现**：`host/drivers/rpc/core/rpc_req.c` 里 scan 相关的 RPC 是否有结果条数上限/丢包。
4. **对比法**：把 C6 单独烧一个官方 wifi_scan 例程（不经 esp_hosted），看它能不能扫到 CU_zruk。
   这一步能**一刀切**地判定是"C6 芯片/固件"还是"esp_hosted 传输层"的问题 —— 建议先做这个。

## 目前固件状态（commit bdb2093）

- `sdkconfig`: `CONFIG_APP_WIFI_SSID="CU_zruk"`、`PASSWORD=""`（**故意留空**）
  ⇒ 开机后 STA **已配置但不连接**（日志 `SSID set but no password -> configured, NOT connecting`），
  这样扫描覆盖最好，又不会因为空密码反复重试把 C6 SDIO 打崩。
- **要真正连上 CU_zruk**：在 `idf.py menuconfig` → p4_desktop config → WiFi password 里填密码，
  然后 `idf.py build flash`。填了密码就会自动连接。
- 扫描：被动模式、300ms/信道（约 4 秒出结果）；列表已无空槽、SSID 正常、行间有分隔线。
- 卡顿：已修（`net_wifi_state` 去掉了会阻塞 UI 的互斥锁，共享变量改 C11 atomic，
  列表只改字不重建）——用户确认"不卡了"。

## 注意

- **`esp_wifi_scan_get_ap_records()` 在 C6 上不返回实际条数**（传容量就回容量），必须过滤 `rssi==0 && ssid[0]==0` 的空槽。
- **`show_hidden=true` 在 C6 上会让所有 SSID 变空**，别再开。
- **空密码 + 自动连接 = C6 `transport_drv_sta_tx` assert 崩溃**（今天凌晨踩过两次）。

---

## 2026-12-12 晚 补充（重要，别再走弯路）

### 已确认为事实的几件事
1. **微雪 7B 原版工程写死 `idf: '>=5.5,<6.0'`** —— 它是 **IDF 5.x** 的工程。
   在 IDF 6.1 上强行编译要填的坑（已填 4 个，仍卡第 5 个）：
   `esp_wifi_remote` 版本冲突 / `esp_hosted` 按 IDF 版本选 2.x / `esp_hosted` 缺 esp_driver_sdmmc /
   esp-boost 的 C++26 警告；最后卡在 `esp_board_manager` 的设备支持开关（需跑它的 YAML 生成流程）。
   ⇒ **要跑微雪原版对照实验，装一个 IDF 5.x 环境最干净**。
2. **`esp_hosted` 版本必须 1.4.7**（板里 C6 的 slave 固件是 1.x 协议）。
   升到 2.13.1 → `esp_wifi_init()` 失败 → abort 重启循环。
3. **C6 固件版本查询（`esp_hosted_get_coprocessor_fwversion`）在 1.4.7 下失败**
   （日志 `read C6 fw version failed`），且这个调用**必须放在 `esp_wifi_start()` 之后**，
   放到最前面会把整个 wifi 初始化卡死。

### 待确认的异常（明天第一件事）
恢复版固件（bin 18:05，hosted 1.4.7 + 诊断日志）烧回后：
**第一次启动在 2.65s 崩一次（rst:0xc SW_CPU_RESET），第二次起正常**（14.6s alive、heap 26.8MB）。
需要 `idf.py coredump-info -p COM7` 看崩在哪；如果每次上电都崩一次，说明恢复版也有问题。

### 诊断日志（已加，排查用）
`scan_start:` 打印 scan_type / active min-max / passive / show_hidden；
`scan_ctx:` 打印 state / chan / ready / country(cc, schan-nchan)。

---

## 2026-12-12 晚 22:2x · 烧录与时钟的坑（血泪）

### ★★★ P4 的 bootloader 在 0x2000，不是 0x0
`build/flash_args` 里写得很清楚：
```
0x2000  bootloader/bootloader.bin   ← 必须这里
0x8000  partition_table/partition-table.bin
0xf000  ota_data_initial.bin
0x20000 p4_desktop.bin
```
我按 ESP32 老习惯烧到 `0x0`，导致 `0x2000` 为空 → ROM 报
`invalid header: 0xffc55097` 并无限重启。**教训：烧写前先读 `build/flash_args`，
不要照抄别的芯片的偏移。** 判断依据：串口反复打 `invalid header`，而回读 `0x0`
却是有效的 `e9` 头 —— 说明 ROM 读的根本不是 0x0。

### 时钟显示 UTC（比北京时间少 8 小时）
`TZ=CST-8` 原来写在 `net_time_start()` 里，而它要联网后才调用 ⇒ 没网时从未执行。
已挪到 `app_main()` 开头（`setenv("TZ","CST-8",1); tzset();`）。

### 微雪出厂固件里的关键对照数据（已实烧验证）
```
WIFI_SEL: Scan done: got 23 AP(s)
BS:WlanPage: Wi-Fi scan done: 23 records, 12 networks
BS:WlanPage: Selected SSID: CU_zruk     ← 列表里有
WIFI_SEL: IP event: got IP               ← 连上
```
⇒ C6 硬件完全没问题，能扫 23 个、能连 CU_zruk。
**我们的实现只拿到 7~12 个，`get_ap_num` 返回 2（微雪返回 23）**。
⇒ 明天改：把取结果从 `scan_tick`（延迟 500ms）搬到 `WIFI_EVENT_SCAN_DONE`
事件回调里立即执行，和微雪 `wifi_scan_handle_done()` 一致；
并让 UI 只在结构变化时重建行，键盘做独立图层。

---

## 2026-12-12 21:1x · ★★★ 扫描漏 AP 已解决（实机验证）

### 根因（终于定死）
**把取结果放在 UI 的 500ms tick 里 = C6 上拿到的是残留/滞后数据**
（get_ap_num 实测 2，只回 7~12 个 AP，CU_zruk 必丢）。
微雪是在 `WIFI_EVENT_SCAN_DONE` 回调里**当场**取，get_ap_num=23、全拿到。

### 修法（net_wifi.c + settings_page.c）
1. `wifi_scan_fetch_to_cache()`：**SCAN_DONE 回调里立即** get_ap_num + get_ap_records，
   结果存进 `s_ap_cache[32]` / `s_ap_cache_n`。SDIO 只在事件任务里跑一次，不卡 LVGL。
2. `net_wifi_scan_get()`：**只读缓存 memcpy**，绝不再调 get_ap_records
   （重复调用会拿到被清空的底层——这正是之前 9→11→5→1→0 自己掏空列表的原因）。
3. 启动后 1.5s 预热扫描一次（`initial warm-up scan`），进设置页立刻有列表。
4. `scan_page_build()` 先读缓存显示，再发一轮扫描刷新；
   `scan_tick` 去掉 `s_ap_n==0` 条件，扫描完成照样能刷新（刷新按钮不失效）。

### 实机判据（2026-12-12 13:14 UTC，最后一次烧录）
```
10.61s  initial warm-up scan
13.70s  SCAN_DONE: get_ap_num=ESP_OK num=38
13.72s  ap[0] CU_zruk  rssi=-48 auth=1        ← 全场最强，第一
14.67s  settings: scan page: showing 24 cached ap(s), first='CU_zruk'  ← UI 读缓存成功
```
`get_ap_num` 从 2 → 38；取回 32 条（缓存上限，38 条里取最强的 32 条，够用）。
15.23s 又出现 num=0 但 get_records 回 32 条 —— 连接中触发扫描时 num 会暂时 0，
fallback 用容量取回，逻辑正确。

### 顺带解决
- WiFi 列表滑动/键盘卡顿：UI 线程不再做 SDIO 远程调用（只读内存缓存）。
- 页面切换流畅度接近微雪：结构只在必要时重建。

---

## 2026-12-12 21:2x · 卡顿优化（列表）

### 数据（抓日志确认，不是猜）
- `render: avg 1.00ms max 1.29ms` —— 单次渲染极快，**不是渲染慢**
- 静止 `fps: avg=0` —— LVGL 按需刷新，静止不刷属正常（不可用静止 fps 判断卡顿）
- `lvgl CPU 1.4%` —— 静止几乎不占 CPU

### 列表卡顿的根因（有对照）
微雪 `WlanPage.cpp` 每行 = **1 个 `lv_list_button`**（信号图标是按钮内的 image）。
我们的 `scan_row()` 每行 = 行容器 + name + 右容器 + badge + **3 个信号点对象** + 加密 label = **8 个对象**；
24 行 ≈ 200+ 对象，滚动时 LVGL 遍历/裁剪这些对象 ⇒ 卡。

**修法**：把 信号("强/中/弱")、加密("加密")、状态("已连接/连接中/失败") 全合并进
**一个 label 的文字**，每行只剩 行容器 + label = 2 个对象。对象数 200+ → ~50（和微雪同级）。
已烧录验证：扫描仍正常，`ap[0] CU_zruk rssi=-45`。

### 键盘卡顿（未修，下一轮）
微雪 `WlanPage.cpp` 的键盘是**页面级预创建**（`lv_keyboard_create` 一次 + HIDDEN 标志切换，
见 WlanPage.cpp:263/484），我们是每次弹窗 `lv_keyboard_create` / 关闭 `lv_obj_delete`
（settings_page.c 的 `sim_open_pw` / `pw_close`），每次开关创建销毁 40+ 按键对象。
**下一轮照微雪改成预创建 + 显隐切换。**

---

## 2026-12-12 21:3x · 键盘卡顿优化（照微雪预创建）

### 根因
微雪 `WlanPage.cpp:263` 键盘是**页面级创建一次** + HIDDEN 标志切换显示
（`showPasswordInput` 里 `lv_obj_remove_flag(kb, HIDDEN)`）。
我们是 `sim_open_pw()` 里 `lv_keyboard_create`、关闭时 `pw_close()` → `lv_obj_delete(s_pw_modal)`
连键盘 40+ 按键一起销毁 → 每次开关密码页都创建/销毁几十个对象。

### 修法
1. `pw_close()`：**不 delete**，改 `lv_obj_add_flag(HIDDEN)`，清空 textarea/hint。
2. `sim_open_pw()`：弹层已存在则只改标题、清空输入、去掉 HIDDEN 显示复用。
3. 新增 `s_pw_kb` / `s_pw_title` 静态句柄缓存键盘与标题对象。
4. **`scan_tick` 的弹层判断改成看 HIDDEN 标志**（原来判断 `s_pw_modal != NULL`，
   现在对象常驻，那样会让 tick 永远停住）。

### ⚠️ 待用户交互验证（我无法在无人在场时测）
- 点加密网络 → 键盘弹出、输入密码 → 连接
- 取消/关闭 → 再点另一个加密网络 → 键盘再次弹出（复用路径）
- 若复用路径有异常，回退方法：`pw_close()` 改回 `lv_obj_delete` + `s_pw_modal=NULL`，
  并把 `scan_tick` 判断改回 `s_pw_modal != NULL`（git show 上一个提交可恢复）。

### 开机自检（已验证）
`board init done: 6 ok` / `get_ap_num=29` / `ap[0] CU_zruk -45` / 无 Guru/assert。

### 21:3x 补充：键盘复用引入的变量冲突（已修）
改动后发现 `on_cur_click()`（断开确认弹层）和 `sim_open_pw()`（密码层）**共用 `s_pw_modal`**。
原来 pw_close 会 delete + 置 NULL 所以无害；改成"隐藏复用不置 NULL"后，
点一次"当前网络"再点加密网络，`s_pw_modal` 会指向确认层 → 复用错乱。
已修：断开确认层改用独立的 `s_confirm_modal` + `confirm_close()` + `confirm_mask_click_cb()`；
`scan_page_destroy()` 离开页面时真删弹层（释放键盘），避免孤儿对象。

### ⚠️ 偶发崩溃（非本次键盘改动，需持续观察）
13:28 一次抓日志出现 `Guru Meditation: Store access fault` @1.57s（board init done 之前，
设置页尚未创建 ⇒ 与本次 UI 改动无关），复位后正常，之后连续两次抓日志均无崩溃。
coredump-info 栈解析失败（frame did not save PC），拿不到行号。
现象与 12-12 白天记录的"恢复版第一次启动崩一次、第二次正常"一致 ⇒ 疑似既有偶发问题。

---

## 2026-12-12 21:3x · 真正照搬微雪的两处（用户指出我没真照搬，对）

### ★★★ 根因1：LVGL 任务优先级/绑核（列表+键盘**都卡**的共同原因）
我之前只盯着 UI 对象数，错了。读微雪 `board_display.c:151` 才看到它明确配置了：
```
adapter_cfg.task_stack_size = 16*1024;
adapter_cfg.task_priority   = 10;
adapter_cfg.task_core_id    = 1;
adapter_cfg.stack_in_psram  = true;
```
其注释："app switching can otherwise starve the GUI task"。
我们用的是 `ESP_LV_ADAPTER_DEFAULT_CONFIG()` = 优先级6 / 8KB / 不绑核 / 栈不在PSRAM。
**判据支持**：实测单次 render 只要 1.00ms（不是渲染慢），但滚动/键盘时掉帧 ⇒
调度优先级不够，GUI 任务被别的任务抢占。已按微雪改 `board_display.c`。

### ★ 根因2：方格 = 字库缺字（我自己引入的）
我合并列表文字时用了"强/弱"，而 `tools/_settings_chars.txt` 里**没有这两个字** ⇒ 方格。
已改成 ASCII `[|||]` / `[||]` / `[|]`（信号格数），零缺字风险。
**铁律复习**：字库只含画布出现过的字，运行时写任何新字必须先补进字库再导出。

### 微雪真正流畅的完整配方（供以后参考，别再只改一半）
1. LVGL 任务：优先级10 / 绑核1 / 16KB栈在PSRAM（board_display.c:151）
2. 页面只 build 一次；键盘+textarea 页面级预创建 + HIDDEN 切换（WlanPage.cpp:263）
3. 列表每行 1 个 `lv_list_button`（不是我们原来的 8 个对象）
4. timer 100ms 只处理事件队列，UI 只在 setUiState 状态变化时 rebuild（WlanPage.cpp:108/308）
5. SCAN_DONE 回调里当场取全部扫描结果（前面已照做）
6. **全用 LVGL 内置 montserrat 字体**，不依赖自定义字库 ⇒ 永不方格

### 当前状态
已烧录验证：`board init done 6ok` / `get_ap_num=28` / `ap[0] CU_zruk -40` / 0 崩溃。
**卡不卡最终仍需用户上手实测**（我无法在无人在场时模拟触摸滚动）。

---

## 2026-12-12 21:3x · 帧率日志（用户要求加）

### 日志格式（board_diag.c 的 fps_task，每 2 秒一行）
- `IDLE (no refresh for N ms)` = 静止休眠，正常
- `instant=X fps` = **交互时真实帧率**（用帧间隔算，不是帧数/时间）
- `avg gap / max gap` = 平均/最大帧间隔 ms（max gap 是卡顿尖峰）
- `worst=X fps` = 最差瞬时帧率

### 首次抓到的数据（无人操作，仅开机+自动扫描）
```
8.00s  fps: 9 frames/2s | instant=7 fps (avg gap 142ms, max gap 511ms | worst=1 fps)
       render: avg 20.57ms max 73.19ms
10.00s fps: instant=4 fps (max gap 1187ms)
之后 IDLE
```
⇒ **刷屏（扫描结果出来那一刻）渲染耗时从静止的 1ms 涨到 20~73ms，瞬时掉到 4~7fps**。
这是"卡"的直接量化证据：不是渲染逻辑慢（静止 1ms），而是**一次性重建大量对象时脏区爆炸**
（47行×8对象旧版；新版虽降到2对象/行，但重建 24 行仍触发大量 layout+draw）。
⇒ 下一步若仍卡：照微雪把列表改成 `lv_list` 控件 + 避免整表 rebuild（只更新变化行）。

---

## 2026-12-12 21:4x · ★★★ 卡的真正元凶：scan_refresh_ui 开头无条件 clean

### 发现
`scan_refresh_ui()` 函数开头第 526-527 行：
```c
lv_obj_clean(s_cur_box);
lv_obj_clean(s_ap_box);      // ← 无条件清空整表！
```
**后面每个分支（WiFi关/启动中/空列表/need_rebuild）本来就会自己 clean，
而"数量不变只改字"的快速路径根本不该 clean。**
⇒ 我前面做的"每行8对象→2对象""信号合并进一个label"等优化**全部被这一行废掉**：
每次 refresh 都先把 24 行 × 2 对象全销毁再重建。
这就是用户反复说"还是卡"的真正原因（我之前几轮都没抓到，一直在改对象数和键盘）。

### 修法
删掉开头那行 `lv_obj_clean(s_ap_box)`，只留 s_cur_box（只有1条，便宜）。

### 实测对比（我自己读串口，用 touchprobe 坐标确认用户在滑动）
**修复前**（21:38 抓）：点 WiFi 页 → `render avg 19.47ms max 44.82ms`, `instant=6fps worst=1fps`
**修复后**（21:42 抓）：用户连续滑动列表（touchprobe x 615→492→505→563, y 持续变化）
```
18.31s  fps: 74 frames/2s | instant=22 fps
20.31s  fps: 65 frames/2s | instant=38 fps (avg gap 26ms | worst=10fps)
```
**滑动帧率 6fps → 22-38fps**，确认这行是主因。
仍有尖峰（25.98s render max 165ms），疑似点进密码弹层/连接触发，已加
`pw modal CREATE/REUSE cost=N ms` 埋点待下次复现定位。

### 结论：卡顿优化的正确顺序（给未来的我）
1. **先查有没有无条件 clean/重建**（这次的元凶）——用 `grep lv_obj_clean` 数调用点
2. 再看对象数（微雪每行1个 lv_list_button）
3. 最后才是 LVGL 任务优先级/键盘预创建（这些是小头）

---

## 2026-12-12 21:4x · ★★★ "扫不出来/列表被清空"根因（用户报"半天扫不出来怎么点"）

### 实机日志（我自己读串口抓到）
```
16.49s  scan page: showing 20 cached ap(s), first='CU_zruk'  ← 列表正常
17.67s  reconfig -> CU_zruk, connecting                      ← 用户点连接
17.72s  SCAN_DONE: get_ap_num=ESP_OK num=0                   ← 连接中假扫描
17.75s  get_records got=32(全空槽) → 过滤后 n=0
18.02s  scan_get: from cache n=0                             ← 缓存被清零 ⇒ 列表消失
```
**根因：连接过程中 C6 那次扫返回 num=0/全空槽，`wifi_scan_fetch_to_cache()`
无条件 `atomic_store(&s_ap_cache_n, 0)` 把之前好的 20 条缓存清空。**
用户一连 CU_zruk 列表就没了，所以"扫不出来、没法点"。

### 修法
`wifi_scan_fetch_to_cache()`：**只有 n>0 才覆盖缓存**；空结果保留上一次，
并打 `keep previous cache (N)` 警告。

### 验证（修复后，我读串口）
```
14.26s  no valid AP (num=0 got=32), keep previous cache (2)  ← 假扫描不再清缓存
38.65s  scan got 16 ap(s), first='CU_zruk' rssi=-50           ← 真扫描恢复列表
42.52s  pw modal CREATE cost=3ms
45.9~53.5s pw modal REUSE cost=0ms ×5                         ← 键盘复用生效
```

---

## 2026-12-12 21:5x · 键盘放大（用户问"是不是微雪键盘更大"）

### 数据（同分辨率 1024×600）
- 微雪：content_width=960，键盘高 = 页面高×38% 限幅 260~420 ⇒ 约 **960×420**，
  且密码态 `lv_obj_add_flag(list1, HIDDEN)` 把列表藏了，键盘占满整页。
- 我们原来：卡片 700×450、键盘固定 250 ⇒ 约 **664×250**，按键挤。
- 改为：卡片 **860×560**、键盘 **380**、pad 8/6/6 ⇒ 约 824×380，接近微雪。

### 关于反复出现的 Guru Meditation（结论：旧 coredump 误读，非真崩溃）
- coredump 解析：崩在 `ipc0`、寄存器全 0（ra=0）⇒ IDF 启动早期，非 UI/WiFi 代码。
- 启动时日志 `Core dump data checksum is correct` ⇒ flash 里有历史 coredump 残留。
- **清除方法**（6.1 没有 coredump-erase）：
  `python -m esptool --chip esp32p4 -p COM7 erase-region 0x1ff0000 0x10000`
  注意要用 `C:/Espressif/tools/python/v6.1/venv/Scripts/python.exe`（托管 python 没有 esptool）。
- 清除后连续抓日志：`0 个 Guru`、board init 6ok、两次 alive 正常 ⇒ 确认是残留误读。

---

## 2026-12-12 21:5x · "点半天唤不出键盘"根因 + 键盘别扭

### 根因（串口埋点抓到）
```
13.53s  connecting in progress, ignore tap on idx=1   ← 点击被吞
```
`sim_open_pw()` 开头有"CONNECTING 时忽略所有点击"的保护，连接态持续很久时
点任何网络都没反应。**打开键盘本身不发起连接**（真正连接是在键盘 READY 回调），
所以这个拦截是错的。已删除。
验证：修复后 `17.61s pw modal CREATE cost=3ms`，一点就弹出，无 ignore。

### 键盘"别扭"
- 按键字体默认 montserrat_14，放大后的大按键里字很小很空 ⇒ 改用 montserrat_18
  （内置字体，永不缺字），照微雪；加了 LV_PART_ITEMS 的 radius/pad。
- 卡片 860→960 宽（整页宽，留32边距）。
- 键盘 380 高、pad 8/6/6。

---

## 2026-12-12 22:0x · ★★★ 完整读透微雪扫描服务后的架构对齐（不再读片段）

### 微雪 esp_wifi_service 完整机制（src/scan/esp_wifi_service_scan.c 499行全读）
1. `esp_wifi_service_scan_request(cb)`：扫描请求进队列，不立即丢弃
2. **`wifi_scan_handle_done()` 在 WIFI_EVENT_SCAN_DONE 回调里当场取结果**
   （`wifi_scan_fetch_records`: get_ap_num → calloc(num) → get_ap_records），
   然后通过 cb 把 (ap_count, ap_records) 送给调用方
3. WlanPage 的 `wifi_scan_done_cb` 只把 records 拷进 `scan_records` + 置 pending 事件
4. `processPendingEvents()`（LVGL timer 100ms）→ `applyScanRecords()`：
   **按 SSID 去重（留最强）+ 排序 + MAX_AP_NUM 截断**
5. **`requestScan()` 关键**：`link_is_joining()` 时不扫描，设 `scan_deferred=true`；
   `processPendingEvents` 里 `if (scan_deferred && !joining) requestScan()` 自动补扫

### 我们的差距（这就是"半天扫描不出来"的架构根因）
- 连接中 `scan_start` 返回 ESP_ERR_WIFI_STATE 直接丢弃，**永不重试**
- 实测日志：20.45s 连接中扫描 num=0 → 下一次扫描 34.93s，**14 秒空窗**
  ⇒ 用户进页面时若正好在连接，列表一直空等下一轮

### 本次改动（照微雪）
1. `net_wifi.c`: 加 `s_scan_deferred`；`net_wifi_scan_start()` 连接中改 DEFER（返回OK，不报错）
2. GOT_IP / connect failed → 自动补扫
3. 加 `net_wifi_scan_is_deferred()` 接口
4. UI `scan_tick`：**每 500ms 检查 deferred && 不在连接中 → 立即补扫**
   （对应微雪 processPendingEvents，补上 14 秒空窗）

### 状态
已编译烧录。无人操作时扫描正常 27 个 AP。defer 补扫链路需用户连接操作触发验证。

---

## 2026-12-12 22:1x · defer 补扫实机验证（用户操作全程抓日志）

### ✅ 两个问题确认解决
```
87.93s  点连接 → scan_start DEFERRED
87.97s  假扫描 num=0 → keep previous cache (23)   ← 列表没被清空
88.35s  scan got 23 ap(s), first='CU_zruk' rssi=-37 ← 列表全程在
102.41s connect failed after 5 retries → 立刻 retry deferred scan
105.30s 补扫 num=22                                 ← 3秒内恢复，不是干等14秒
```
对比修复前：假扫描清空缓存→列表0，且要等 14 秒才有下一轮。
⇒ "半天扫描不出来可用网络"已解决（列表保住 + 失败后快速补扫）。

### ⚠️ 新问题（独立于扫描）：CU_zruk 连不上
两次连接操作都是 `connect failed after 5 retries`（28.61s / 102.41s）。
扫描正常（CU_zruk ap[0] rssi=-37 满格），是**密码验证/关联失败**，不是扫不到。
微雪出厂固件曾成功连上 CU_zruk（got IP），所以不是路由器问题。
可能原因：① 密码输错 ② C6 1.4.7 对 WPA2-CCMP 的关联问题 ③ 空密码/特殊字符。
下一步：抓连接失败的 specifics（WIFI_EVENT_STA_DISCONNECTED 的 reason code）。

---

## 2026-12-12 22:2x · ★★★ 崩溃根因彻底查清（SDIO DMA 耗尽）

### coredump 铁证（完整 backtrace）
```
Panic: assert failed: sdio_rx_get_buffer sdio_drv.c:670 (*buf)
  #3 sdio_rx_get_buffer(len=1536)  MEM_ALLOC=heap_caps_aligned_alloc(64,len,INTERNAL|DMA)
  #4 sdio_read_task  (esp_hosted)
第二个崩溃:
  assert failed: transport_drv_sta_tx transport_drv.c:239 (copy_buff)
    mempool_alloc(MAX_TRANSPORT_BUFFER_SIZE) → 也是 INTERNAL|DMA
```
**两者都是内部 DMA RAM（系统只预留 32KB）分配失败 → assert → 崩溃。**

### 决定性数据（我读串口 internalDMA 心跳）
```
静止55秒:      internalDMA 稳定 36-37KB   ← 静止完全正常，无泄漏
连接CU_zruk失败后: internalDMA 37→18→3→1→0KB，且永久不恢复
再连一次:      sdio/transport assert 崩溃
```
⇒ **泄漏只在连接 WiFi（尤其失败重试）时发生**，是 esp_hosted/C6 1.4.7
   在连接路径上分配 INTERNAL|DMA buffer 不归还。CU_zruk 在这套栈上连不上
   （反复失败），把 DMA 耗光 ⇒ 崩溃。微雪出厂固件能一次连上，所以不累积。

### 冷启动澄清
清掉 flash coredump（erase_region 0x1ff0000 0x10000）后冷启动：
**无 Guru、DMA 稳定 36KB**。之前的"启动即 PANIC ★"是残留 coredump/复位原因误读。

### 已做的容错（managed_components 本地补丁，重拉组件会覆盖）
1. `sdio_drv.c:670` MEM_ALLOC 失败 → 重试20×10ms，仍失败才 abort
2. `transport_drv.c:239` mempool_alloc 失败 → 返回 ESP_ERR_NO_MEM（drop frame）不 assert
3. `WIFI_MAX_RETRY` 5→2（减少连接重试 = 减少 DMA 泄漏次数）
4. `net_wifi.c`: SCAN_DONE num=0 直接 return（微雪同款，不调 get_ap_records）
5. heartbeat 加 internalDMA free/min 打印

### 效果
容错后：transport 不再 assert（改 drop frame），甚至一次 got ip 192.168.1.20；
但 DMA 一旦到 0 不恢复，sdio_rx 重试后仍 abort。**止血但未根治。**

### 根治方向（下一步）
- CU_zruk 连不上的真正原因还没拿到（reason code 日志已加，待复现）
- 或换用能连上的 WiFi 验证：泄漏是"连接失败"特有还是"所有连接"都有
- 或提升 esp_hosted 的 DMA 预留（menuconfig / 组件配置）
