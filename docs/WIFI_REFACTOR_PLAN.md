# WiFi 重构规划（基于代码实读，2026-12-12 23:45）

> 已读：net_wifi.c(536) / net_wifi.h(73) / settings_page.c(1194) 关键路径。
> 对照：docs/WIFI_FULL_ANALYSIS.md（微雪整套设计）。本文只规划，不动代码。

## 我们代码现状（实读）

### net 层（net_wifi.c）
- 架构：**状态轮询式**。对外只有 net_wifi_state / scan_get / scan_done_take / scan_is_deferred。
  没有事件总线、没有 profile、没有 selector。
- **P0  bug 已定位**：`net_wifi_start()` 重连路径第 384 行
  ```c
  wifi_config_t cfg = { 0 };   // authmode 没设 = WIFI_AUTH_OPEN
  ```
  而初始化路径第 329 行设了 `authmode = (pl>0)? WPA2_PSK : OPEN`。
  ⇒ 从列表选网络（走重连路径）用 OPEN 去连 WPA2 的 CU_zruk = 连不上最直接原因。
- 事件处理 `wifi_event_handler`（176-265）：直接改状态 + `atomic_store(s_scan_done)`。
  没有 pending_events 位图，UI 靠轮询标志。
- 重试：`WIFI_MAX_RETRY`（今晚被我从5改成2，无依据）。

### UI 层（settings_page.c）
- `scan_tick`（676 起，500ms）一个函数揉了：弹层判断、连接超时计数(40×500ms)、
  deferred 补扫、scan_done_take 取结果、状态变化重建。靠一堆静态变量协调。
- `scan_refresh_ui`（523 起）手动判断 st/has_ip/状态重建列表，多个分支各自 lv_obj_clean。
- 键盘/弹层：页面对象建在 lv_layer_top，预创建复用，但和确认弹层的变量关系复杂（今晚修过一次错乱）。
- 字体 settings_18/22 是自定义字库，写没收录的字就方格。

## 对照微雪的差距（按优先级）

| 项 | 微雪 | 我们 | 影响 |
|---|---|---|---|
| 重连 authmode | 从扫描结果取 ap->authmode | cfg={0}=OPEN | **连不上（P0）** |
| 事件→UI | pending_events + 单 timer | 轮询标志 + 多功能 tick | 时机错乱/卡 |
| 对象重建 | lv_async_call 推迟 | 事件回调里直接改 | use-after-free 风险 |
| 列表 | lv_list + 图片信号 | 自绘 label 拼文字 | 卡顿/方格 |
| 键盘 | 页面级预创建+HIDDEN | layer_top 弹层复用 | 错乱过 |

## 修改规划（分阶段，每阶段单独验证）

### 阶段 0：止血（最高优先，一次一处）
1. **还原 esp_hosted 6 处厂商补丁**（git 不跟踪，手动）：
   sdio_drv.c 4 处、transport_drv.c 2 处、mempool.c/h 诊断 → 全部改回厂商原样；
   main.c 去掉 mempool_diag_dump extern+调用。
   验证：编译烧录，看是否回到"连不上就明确失败"而不是"卡死/崩"。
2. WIFI_MAX_RETRY 恢复 5。
   验证：连 CU_zruk，看断连 reason（已加日志）。

### 阶段 1：修 P0 连接 bug（一处）
3. `net_wifi_start` 重连路径设 authmode：
   `cfg.sta.threshold.authmode = (strlen(s_pass)>0) ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;`
   （更优：从扫描缓存按 ssid 找真实 authmode，但需要 net 层存 authmode 字段）
   验证：输密码连 CU_zruk，看 got ip。

### 阶段 2：事件→UI 单入口（结构性，最后做）
4. net 层加 `net_wifi_event_take()` 位图（参考微雪 pending_events），
   把 scan_done / connected / disconnected / got_ip 都变成位。
5. UI 的 scan_tick 改成：一次 take 位图 → 按位处理，去掉散落的静态标志。
6. 点击导致重建的地方加 lv_async_call。
   验证：滑动列表 fps、反复开关密码页无错乱。

### 阶段 3：可选优化（非必须）
7. 列表改 lv_list + 图片信号（需图片资源，收益主要是观感）。
8. 字体改内置 montserrat（需画布字体配套，工作量大）。

## 原则（这次必须守）
- 一次只改一处，改完编译烧录验证一处，再动下一处。
- 不跨版本抄代码，只照设计思想。
- 不动第三方驱动（esp_hosted）除非有确凿证据且记录原样。
- 每个改动前写清因果和判据，判据不成立就回退。

## 状态：等用户确认从哪个阶段开始。

---

## 阶段 0 执行结果（2026-12-12 15:50，已烧录验证）

### 做的（仅撤销我的破坏）
- 还原 esp_hosted 6 处补丁（sdio_drv.c 4 / transport_drv.c 2 / mempool.c+h）
- main.c 去 mempool_diag_dump extern+调用
- WIFI_MAX_RETRY 2→5
- 编译烧录成功

### 判据验证（实机日志）
```
45.44s reconfig -> CU_zruk
47.85s STA DISCONNECTED reason=210 ssid='CU_zruk' → retry 1/5
... 6 次全是 reason=210 ...
59.93s connect failed after 5 retries
```
**结论 1：还原后行为正常** —— 从"卡死不回报"恢复为"明确失败 + 5 次重试"。
我打的补丁就是"卡死"的元凶，确认。

**结论 2：连不上 = 密码错** —— reason=210 = WIFI_REASON_AUTH_FAIL（4-way handshake 失败）。
6 次全 210。我猜的 authmode=OPEN **是错的**（没改，幸好）。
⇒ 阶段 1 的 P0 authmode 修复**取消**，无依据。

**结论 3：厂商驱动自己的 assert 仍在** —— 最后 `transport_drv_sta_tx:239 assert(copy_buff)`
（连续失败后 DMA 紧张）。这是还原厂商代码后它自身的既有问题，
不是今晚补丁。要治需另案，不在本计划内。

### 教训再验证一次
我规划的"P0 authmode bug"是没验证的猜测，实测直接推翻。
**幸好这次先验证再动手了**——这就是正确纪律的价值。

## 当前状态
阶段 0 完成。板子：连接明确失败(reason=210 密码错)、无我造的卡死、仍有 1 个厂商 assert。
下一步待定：
- 若用户换正确密码 → 应该能连上（待验证）
- 厂商 assert 问题 → 另案，需先确认是否只在"连续失败>5次"时发生

---

## ★ 阶段 0 结论修正（15:52）—— reason=210 我解读错了

我刚才写"reason=210 = AUTH_FAIL = 密码错"，**这是错的，已核实头文件**：
```
esp_wifi_types_generic.h:179
WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY = 210  // 找不到安全等级兼容的 AP
WIFI_REASON_AUTH_FAIL = 202
WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT = 204
```
⇒ 不是密码错，是**安全等级不兼容**。用户当然知道自家密码，是我误判。

这把 authmode 问题请回来了，但机制和我原先猜的不同：
- 初始化路径(329)：authmode = WPA2_PSK（有密码时）
- 重连路径(384)：cfg={0} → authmode = WIFI_AUTH_OPEN
- CU_zruk = WPA2-CCMP → reason 210 = 安全等级不匹配

两条路径 authmode 不一致本身就是 bug。修正动作：让重连路径与初始化路径一致。
**这是有依据的改动（不是猜），但仍需验证 reason 是否从 210 变化。**

## 阶段 1（修正版，待执行）
只改一处：net_wifi.c 重连路径补 authmode，与初始化路径同逻辑：
`cfg.sta.threshold.authmode = (strlen(s_pass)>0)? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;`
判据：连 CU_zruk 后 reason 不再是 210（或 got ip）。若仍是 210 → 说明不是这里，回退再查。

---

## 阶段 1 结果：判据失败，已回退（15:56）
改重连路径 authmode 与初始化一致后，连 CU_zruk 实测：
```
reason=210 × 5 次（和改之前完全一样）
```
判据"reason 不再是 210"**不成立** ⇒ authmode 不是原因，改动已撤销。
（第二次证明：先验证再动手，避免了我又留一个无效改动。）

## reason=210 的新解读（仍需验证）
210 = NO_AP_FOUND_W_COMPATIBLE_SECURITY。这个码在 ESP-IDF 里出现在
**扫描/关联阶段选不到匹配的 AP**。差异线索：
- 微雪能连 CU_zruk（其固件有完整 selector，会从扫描结果 pin BSSID+channel+authmode）
- 我们裸 esp_wifi_connect，cfg.channel=0、bssid_set=false

**下一步候选（未验证，先不动）**：微雪 selector.c:475-479 会
`cfg.sta.channel = ap->primary; cfg.sta.bssid_set = true; memcpy(bssid, ap->bssid)`。
若 CU_zruk 有多个 BSSID/隐藏 SSID，不 pin BSSID 可能导致选不到兼容的 AP。
但这需要 net 层缓存里存 bssid/channel/authmode（当前 net_wifi_ap_t 只有 ssid/rssi/auth bool）。
要动就是结构性改动，先规划再动。

---

## 阶段 2 功课（00:4x，未改代码）

### 扫描现状：已确认正常（本次抓日志）
```
SCAN_DONE num=31, ap[0] CU_zruk rssi=-44 auth=1
```
"扫不出来"早已解决。31 个 AP 全在，CU_zruk 满信号排第一。

### 安全兼容判定（微雪 selector.c:257 profile_ap_compatible）
```c
if (password == "") return ap_auth == OPEN;   // 空密码只能连 OPEN
// 有密码：要求 ap_auth != OPEN && != WEP（即必须是 WPA/WPA2/WPA3）
```
我们 CU_zruk 走 UI 输密码路径，s_pass 非空，所以不是"空密码连 WPA2"的问题。

### reason=210 仍未定位到根因
- 已排除：authmode 设置（阶段1改了没用，已回退）
- 已排除：密码空（UI 路径 s_pass 非空）
- 未验证：是否 mesh 多 BSSID（扫描里有 CU_zruk / CU_ZQRC / CU_H36c 等 CU_ 前缀多个）
- pin BSSID 需要 net 缓存存 bssid+channel（当前 net_wifi_ap_t 只有 ssid/rssi/auth bool）

### 关键约束
当前缓存**不打印也不存 bssid**，所以连接失败时看不到到底连的哪个 BSSID。
在拿到"失败时的 bssid"这个事实前，不改代码（避免又一次猜测）。

### 下一步（需要用户操作）
用户连一次 CU_zruk，抓 DISCONNECTED reason + bssid。若仍是210，
则加一个诊断：在 STA_CONNECTED 事件里打印 bssid（只读，不改行为），
确认是否连到了错误的 BSSID，再决定要不要 pin。

---

## ★ 阶段 2 关键事实（00:45，AP-DUMP 诊断，纯只读改动）
```
AP-DUMP 'CU_zruk' authmode=3(WPA2_PSK) bssid=8c:02:cd:f0:f4:b6 ch=5 rssi=-46
```
- authmode=3 = WPA2_PSK，扫描看到的没问题
- 单一 BSSID（排除 mesh 多 BSSID 猜测）
- ch=5
- 但连接仍 reason=210（NO_AP_FOUND_W_COMPATIBLE_SECURITY）

已排除：authmode 设置、空密码、多 BSSID。
诊断改动本身：net_wifi_ap_t 加了 authmode/bssid/channel 字段 + AP-DUMP 打印（不改行为）。

## 阶段 2 正式改动（下一步，有依据）
微雪 selector.c:475-482：连接时 pin 扫描结果的 BSSID + channel，并从扫描取 authmode：
```c
cfg.sta.channel = ap->primary;
cfg.sta.bssid_set = true;
memcpy(cfg.sta.bssid, ap->bssid, 6);
cfg.sta.threshold.authmode = ap->authmode;
```
我们数据齐备（缓存已存 bssid/channel/authmode）。改重连路径：按 ssid 从 s_ap_cache 找到该 AP，
pin 这些字段。判据：reason 不再是 210 / got ip。若仍 210 → 回退。
一次只改这一处。

---

## 阶段 2 结果：pin BSSID 判据失败，已回退（00:51）
pin BSSID+ch+authmode 后实测：
```
不 pin: 每2.4s 一次 reason=210，5次后失败（明确）
pin 后: 54.84s 连接，之后直到110s结束——无 DISCONNECTED、无 got ip → 卡在 connecting
```
判据"连上"未达成，且引入卡住 ⇒ 已回退 pin 代码（诊断字段/AP-DUMP 保留，无害）。

## 已排除清单（全部实测，不要再猜）
1. 密码错 —— reason 210 不是密码错（204 才是）；用户确定密码对
2. authmode 设置 —— 阶段1改了，reason 仍 210
3. 多 BSSID/mesh —— AP-DUMP 显示单一 BSSID 8c:02:cd:f0:f4:b6 ch5 authmode=3(WPA2)
4. pin BSSID+channel —— 阶段2改了，卡住不连
5. 扫描 —— 31个AP，CU_zruk ap[0] -44dBm，完全正常

## 剩余唯一差异（事实）
微雪用完整 esp_wifi_service + selector + profile manager，**能连同一个 CU_zruk**；
我们用裸 esp_wifi_connect，reason 210 且穷尽了配置层手段。

reason=210 = NO_AP_FOUND_W_COMPATIBLE_SECURITY 由 **C6/esp_hosted 协处理器侧**产生
（reason 200+ 是 IDF 扩展码，走 remote 路径时由 C6 固件报）。
host 侧怎么设 cfg 都试过了，无效 ⇒ **问题在 C6 固件/协处理器连接栈**，host 层无解。

## 建议方向（不再在 host 层猜）
- 对照微雪固件的 C6 slave 与我们的 hosted 1.4.7 配套 slave 版本差异
  （微雪 board_wifi.c 有 get_coprocessor_fwversion，我们也有读但只是打印）
- 或直接验证：把 micro雪的 C6 slave 固件版本刷到我们的 C6（若不匹配则不可行）
- 这是硬件协处理器层的问题，不是 host 软件能靠改配置解决的

## 当前代码状态
阶段0(还原补丁)保留并已验证；阶段1/2 均回退；诊断字段+AP-DUMP 保留（只读无害）。

---

## ★★ 00:52 决定性对照（推翻"赖 C6"结论）
用户指出：C6 固件从没改过，两边都是出厂默认。
核实：
- esp_hosted 版本：两边都是 1.4.7
- component_hash：两边完全相同 `acda00d70be52c148b5f1c22e34c83fd182650c8e96ef83e81173627b1b13a0f`
- C6 固件：同为出厂默认

⇒ 之前"问题在 C6 固件/hosted 版本"的结论**推翻**。
⇒ 硬件、协处理器固件、host 驱动**完全相同**。
⇒ 唯一差异 = 微雪用 esp_wifi_service(0.5.3)整套组件，我们用裸 esp_wifi_connect。

## 整套引入可行性评估（只读）
微雪 esp_wifi_service 0.5.3 依赖（我们都缺）：
- espressif/adf_event_hub ^0.5
- espressif/esp_config_manager ^0.5
- espressif/esp_service ^0.5
- espressif/cjson
改造范围：拉4个组件 + 解决 IDF6.1 编译兼容 + 写 board 封装(board_wifi.c 428行)
+ UI 从轮询改为事件订阅(settings_page.c)。是结构性工程，非零散改动。

## 这是唯一剩下的路
host 层的参数手段已穷尽(阶段1/2都失败并回退)，
硬件/固件/驱动两边一致(本条)。
要复现微雪的"能连 CU_zruk"，只能整套引入它验证过的 esp_wifi_service。

## 建议
今晚收工。明天：先在一个干净分支/工程里试拉这4个组件能否在 IDF6.1 编译，
能编译再谈移植（照设计，不抄零件）。若编译不过再评估其它方案。

---

## ★ 01:2x reason 210 = IDF 已知 bug（已搜社区）+ hosted 架构的关键限制

### 搜到的权威结论
1. esp-idf 官方文档(commit 40c03f9)：reason 210 = NO_AP_FOUND_W_COMPATIBLE_SECURITY，
   列举场景：WEP密码不符/加密AP无密码/Open连secure/Enterprise未配/SAE-PK/H2E/HnP不匹配/
   AP要求PMF而station未配/station要求PMF而AP不支持/不支持的分组密码/OWE/无效RSNXE/IBSS
2. ★ IDFGH-13776 (issue #14636)：reason 210 **无法重连，直到 wifi 栈重启**，
   是 ESP-IDF 已知 bug。失败时协议栈把 WPA2 AP 误判成 Enterprise（"AKM mismatch: AP is not Enterprise"）。
   成功连接从 NVS 记住的信道开始扫(first chan=AP信道)，失败时全信道扫(first chan=1)。

### 已排除（实测）
- 密码：password_len=8 非空
- authmode 设置：改了仍 210，已回退
- pin BSSID/channel：卡住不连，已回退
- RAM storage：仍 210，已回退
- PMF：微雪也没设 PMF 却能连，排除

### ★ 关键限制：hosted 架构看不到 C6 底层日志
打开 esp_log_level_set("wifi", DEBUG) 后，host 串口**一行 wifi: 驱动日志都没有**。
原因：WiFi 协议栈在 C6 上跑，reason 210 / first chan / AKM mismatch 都发生在 C6 内部，
host 侧串口拿不到。⇒ 无法像 issue(纯ESP32本地wifi) 那样在 host 侧验证这个 bug。

### 下一步候选（唯一有依据的方向，来自 issue 的成功案例）
issue 成功连 = 从 NVS 记住的信道开始扫，失败 = 全信道扫。
⇒ 让连接明确指定 channel=AP所在信道(5) + bssid，强制它"定点扫描"而非全信道。
   之前 pin 过一次卡住，但当时没看到"卡住"的底层原因(C6侧看不到)。
   可试：set_config 里 channel=5 + bssid_set，配合日志观察是否 got ip。
   但注意：pin 后卡住(无reason无IP)本身是另一种异常，需先理解。

---

## 01:25 起始信道改动结果：判据失败，已回退
指定 channel=5 后：
```
44.35s set start channel=5 （生效）
44.41s reconfig -> 之后无 reason、无 got ip → 卡住
```
对比不指定信道：每2.4s明确 reason=210。
⇒ 指定信道让 C6 走了不同分支但卡住。判据未达成，已回退。

## ★★★ 综合判断（今晚全部实测汇总）
1. reason 210 = IDF 已知 bug IDFGH-13776：**开机首次连接能成，之后任何重连 reason 210，
   直到 wifi 栈重启**。
2. 我们现象完全吻合：编译期密码开机自动连 历史成功(got IP 7.5s)；
   从列表运行中重连 从来 210。
3. hosted 架构：wifi 协议栈在 C6，reason 210/first chan/AKM 都在 C6 内，host 串口看不到，
   无法在 host 侧进一步验证或修复。
4. host 侧能试的全试过全无效（authmode/pin BSSID/channel/RAM storage/PMF均排除）。

## 唯一可行的绕过方向（不是修 bug，是绕它）
既然"重连必 210、栈重启后首次连接能成"：
**用户从列表连新网络时 → 保存凭证到 NVS → 重启 wifi 栈(或软复位) → 开机自动连新网络。**
即：把"运行中重连"改成"存凭证 + 重启后自动连"。
代价：连一次要重启约几秒。但这是唯一有依据能绕开 IDFGH-13776 的办法。

## 待用户决定
A. 接受"连新网络=存凭证+重启wifi栈"，我实现这个 workaround。
B. 先用编译期密码验证"开机首次能连"坐实 bug（用户之前觉得白弄，但作为诊断有价值）。
C. 停在阶段0干净状态。

---

## ★★ 01:32 完整移植微雪连接流程结果：偶发成功，非稳定修复

### 移植内容（net_wifi.c 重连路径，一次写完）
按微雪 selector apply_direct_connect 完整流程：
① esp_wifi_scan_stop() 取消扫描
② esp_wifi_sta_get_ap_info 探测是否已连
③ 若已连先 esp_wifi_disconnect + 等150ms
④ set_config
⑤ esp_wifi_connect

### 实测结果（重要，如实记录）
```
11.56s connected=0 → 210 ×5（预热阶段自动尝试，失败）
38.82s connected=0 → **got ip 192.168.1.20  ← 成功！**
（板子重启后）16.57s connected=0 → 210 ×5（又失败）
```
⇒ **连接成功是概率性的**：同一条 connected=0 分支，有时 got ip，多数 210。
⇒ **不是稳定修复**。存活期间可能连上，但下一次尝试/重启后多半又 210。

### 判断
这符合 IDFGH-13776 的性质：协议栈连接状态机不稳定，属于 C6 侧 bug 的表现。
host 侧改配置只能提高偶发成功率，无法根治。
但这个移植（尤其②③先断再连）比原来纯 210 有一点改善（出现过 got ip）。

### 代码现状
本次移植**保留**（出现过成功，优于原来 100% 失败），但需标注"偶发成功，非根治"。
后续若用户要稳定，唯一可靠路径仍是：存凭证 + 重启栈后首次连接（issue 成功案例正是首次连接）。

---

## ★★★ 01:37 崩溃根因铁证：连接尝试泄漏内部DMA，耗尽后永久不恢复

### coredump（已完成）
连上后 DHCP 发 discover(350B) → transport_drv_sta_tx mempool_alloc 返回NULL → 厂商 assert 崩。
已把该 assert 改成 drop frame（有铁证），崩溃止住（复测 0 次崩溃）。

### ★ 决定性数据（drop frame 版实测，完整DMA轨迹）
```
11.83s internalDMA=36KB       启动正常
17s    连接CU_zruk → 210×5
21.83s internalDMA=9KB        一次连接尝试吃掉 ~27KB！
31.83s internalDMA=16KB
41.84s internalDMA=0KB        ★彻底耗尽，此后永久为0
45.91s sta_tx: no mem, drop frame len=350  （DHCP包一直发不出）
62.71s reason=8 (ASSOC_LEAVE)  发不出包被AP踢
```

### 因果链（铁证）
1. 每次 connect 尝试消耗内部 DMA RAM 约 27KB（esp_hosted 分配 SDIO buffer 未及时归还）
2. 5 次重试 ≈ 吃光 36KB → DMA=0，**永久不恢复**
3. DMA=0 后：DHCP/数据包全发不出（drop frame）→ 连上也用不了 → 被踢(reason 8)
4. 之前的 reason 210 失败，很可能是 DMA 在反复尝试中逐步耗尽的连锁后果

### 下一步（定位"每次connect泄漏27KB"）
需查 esp_hosted 在 connect/认证过程中分配的 SDIO buffer 在哪没归还。
候选：sdio_write_task 的 sendbuf、transport mempool、rx double_buf。
这是真根因，修好它 → DMA 不耗尽 → connect 和 DHCP 都可能恢复正常。

---

## 01:45 收尾状态（如实）

### 这轮做了什么
1. 防崩：transport_drv_sta_tx 的 assert(copy_buff) → drop frame。有 coredump 铁证(崩在 DHCP 发包含)。
   复测：**0 次崩溃**（对比之前每次连都崩）。
2. 连接移植：照微雪 apply_direct_connect 完整流程(scan_stop+探测+预disconnect+set_config+connect)。
   出现过一次 got ip 192.168.1.20，但**偶发，多数仍 210**。
3. 试加大 DMA 预留池(SPIRAM_MALLOC_RESERVE_INTERNAL 32K→128K)：**更糟**(启动internalDMA 36→17KB)，已回退。

### ★ 真正的根因（铁证，还没修）
**连接尝试持续消耗内部 DMA RAM 且不归还**：
```
启动 internalDMA=36KB → 连一次掉到 9KB → 数次后 =0KB → 永久不恢复
→ DHCP/数据包全发不出(drop frame len=350) → 被AP踢(reason 8 ASSOC_LEAVE)
```
mempool 静止时 alloc=free(outstanding=0)，但连接过程中 DMA 稳定流失。
⇒ 泄漏在 esp_hosted 连接/认证路径的某个 buffer，不是简单 mempool。
⇒ 这解释了全部现象：210(连接时DMA已紧)、连上后DHCP崩/发不出、reason 8。

### 当前板子
防崩版已烧。不会再因 DHCP 发包崩溃。但：连 WiFi 仍不稳(偶发210/连上后DMA耗尽发不出包)。
不是可用状态，但比"每次连都崩"强，且保住了诊断能力。

### 明天唯一该做的（真根因）
定位"连接过程吃 27KB 内部DMA 不还"的那个 buffer。方法：
开 CONFIG_HEAP_TRACING，连接前后 dump 内部DMA分配调用栈，找没 free 的。
这是 esp_hosted 内部问题，需在 host 驱动层查，不在 net_wifi.c。

---

## ★★★★ 01:51 真根因找到并修复：SPIRAM_MALLOC_ALWAYSINTERNAL

### 根因（不是 ESP bug，是我们的配置）
`CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=16384`（IDF 默认）：
"小于 16KB 的 malloc 强制放内部 RAM，不用 PSRAM"。
esp_hosted 的 SDIO buffer 是 1536 字节(<16KB) ⇒ 全塞进 32KB 内部DMA池 ⇒ 连接一次耗尽。

### 修复：改成 0（照微雪 sdkconfig 的值）
`CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=0`

### 实测对比（铁证）
| | 改前 | 改后 |
|---|---|---|
| 启动 internalDMA | 36KB | **71KB** |
| 连接后 | 掉 9KB → **0 永久** | **稳定 67-71KB 不掉** |
| 崩溃 | 崩 | **0 次** |
| 连接 | 全 210 | **45.02s got ip 192.168.1.20** |

⇒ DMA 耗尽问题彻底解决。今晚绕的所有弯(210/pin/scan/storage/池加大)都是被这个配置坑的。

### 剩余新问题
got ip 后 55.59s 出现 reason=8 (ASSOC_LEAVE)，连上又被踢。已非DMA问题(DMA充裕)。
需查：是我们代码主动 disconnect(如连接超时/状态机)，还是 AP 踢。

---

## ★★★★ 01:55 连接已稳定！三个真根因全部解决

### 最终解决的三层根因（全部实测）
1. **DMA 耗尽** → `SPIRAM_MALLOC_ALWAYSINTERNAL 16384→0`（照微雪）
   SDIO 1536B 小 buffer 不再被强制塞进 32KB 内部RAM，内部DMA 36→71KB 稳定。
2. **崩溃** → transport_drv_sta_tx assert→drop frame（coredump 铁证）
3. **连上后被踢(reason 8)** → 连上后不自动扫描（照微雪：扫描只在打开页/刷新/RSSI低触发）
   原来 UI tick 条件 `state != CONNECTING` 在 CONNECTED 也成立 ⇒ got ip 瞬间扫 ⇒ 打断连接。

### 最终实测（稳定）
```
43.29s 连接 → 48.10s got ip 192.168.1.20
51.84/61.84/71.84/81.84s 全程33秒无reason8、无断线
internalDMA 稳定 66-71KB
```
⇒ **从列表输密码连接，成功且稳定保持。**

### 教训（写给未来）
用户反复说的三点全对：
- "ESP 官方不可能写错" → 真是我们配置错(ALWAYSINTERNAL)，不是驱动bug
- "看微雪的，别一次一次试" → 微雪的扫描时机(打开页/刷新才扫)是关键，照它省了大量试错
- "换个名字封装一层" → 是移植原理不是抄代码

## 当前状态：WiFi 从列表连接 = 可用（连上+稳定）。今晚目标达成。

---

## TODO（2026-12-13 02:00 用户要求记后续做）
### P1 渲染速度回补
SPIRAM_MALLOC_ALWAYSINTERNAL=0 修了WiFi，但让 LVGL 对象/样式优先落 PSRAM，render avg 冲到 40-61ms。
更优解：LVGL 专属内存留内部RAM(小且要快)，只把 WiFi 大 buffer 赶 PSRAM。
需查 LVGL 用哪个分配器(LV_MEM/heap_caps)，针对性分配。方案未验证，待做。

### P2 扫描完整性问题（用户新报）
"复位后刚开始只扫到2个wifi，等半天才扫到家里的网络(CU_zruk -44强信号)"
用户疑问：强信号不是应该优先扫到？
待查：预热扫描是否太早/太快导致第一次结果不完整并被缓存。
