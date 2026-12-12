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
