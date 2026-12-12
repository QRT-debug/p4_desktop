# 微雪 WiFi 实现 vs 我们 —— 完整差异对照（2026-12-13 03:1x 通读后）

> 通读范围（逐行）：board_wifi.c(428) + scan.c(499) + selector.c(1688) +
> esp_wifi_service.c(1011, 关键函数) + WlanPage.cpp(1032) ≈ 4658 行。
> 这份文件是"以后遇到难复现 bug 时能查每一处为何不同"的依据台账。

---

## 一、微雪 WiFi 的完整运行时模型（通读后总结）

### 1. 生命周期：默认关 + 持久化开关
- `board_wifi.c:291` `s_wifi_enabled = wifi_enable_load()` 从 NVS `storage/wifi_en` 读，**出厂=0(关)**。
- 开机 `board_wifi_service_init()` 只 create service（内部起 netif/event_loop/wifi driver），
  **`if (s_wifi_enabled) wifi_service_apply_enabled(true)→esp_service_start`**。关着就什么都不跑。
- 用户打开 WiFi 开关 → `board_wifi_service_set_enabled(true)` → **写 NVS wifi_en=1** + 启动 service。
- ⇒ 断电后 wifi_en 仍是 1，下次开机自动 start。

### 2. 连接：先存 profile 再连（"断电不丢失"的真身）
- `esp_wifi_service_request_connect`(901-974)：
  1. `profile_mgr_add(ssid, password)` **写 NVS(wifi_svc 命名空间)**
  2. stop_all_agents → 确保 selector started
  3. `selector_request_connect(ssid)`
  4. (可选)等 GOT_IP
- ⇒ 凭证存 NVS，下次开机 `has_enabled_profile`=true → selector 自动连。
- 我们：**没有任何持久化**（连接时只进内存）。

### 3. 空密码规则（核心，已验证）
- `selector.c:257 wifi_selector_profile_ap_compatible`：
  `if (password[0]=='\0') return ap_auth==WIFI_AUTH_OPEN;`
  ⇒ 空密码 profile 只连 OPEN，**绝不连 WPA2/WPA3**。
- 我们：已加守卫（密码空不 set_config、不 CONNECTING、DISCONNECTED 不重试）。

### 4. 断开处理：绝不直接 esp_wifi_connect
- `selector.c:1206` WIFI_EVENT_STA_DISCONNECTED：
  - 先 handle_disconnected(切换场景)
  - direct_connect 相关事件吞掉
  - `if (has_enabled_profile)`：`if (connect_retry_exhausted) break;` 否则 `request_reeval(false)`
  - **重连走 request_reeval → 扫描 → 选 AP，不是裸 connect**
- 重试上限 `max_connect_retry`（board_wifi 设 3）。
- 我们：原来直接 esp_wifi_connect 重 6 次（已加空密码守卫，但非空密码时仍是裸重连）。

### 5. 扫描：开机就扫 + 队列化 + 退避重扫
- **开机就扫**：`selector_start`(1455) 末尾 `if (has_enabled_profile) request_reeval`
  ⇒ WiFi enabled 时，开机后台扫一次，**页面还没打开就有结果**。
- **扫描参数=驱动默认**：`begin_scan`(543) `scan_request(scan_agent, NULL, ...)`
  NULL ⇒ `esp_wifi.h:542` 明载默认 `active.min=0, active.max=120ms, passive=360ms`。
- **队列化防打断**：`scan_request`(scan.c:421) `should_start=!inflight && !dispatching`，否则排队；
  `request_reeval`(661) `reeval_inflight` 时只标 `reeval_pending`。
- **退避重扫**：`schedule_reeval_scan_retry`(727) 用 `{1000,5000,10000,20000,30000}ms`；
  触发条件(909/919/937)：`ap_count==0` 或 `!aps` 或 **`pick_best_candidate`false(扫到了但没有能连的profile)**。

### 6. 页面：读缓存 + 异步更新
- `WlanPage::run()`(97)：`if (is_enabled) { setUiState(Scanning); requestScan(); }`
- `requestScan`(623)：`if (link_is_joining) defer;` 否则 `scan_request(handle, NULL, wifi_scan_done_cb, this)`
- `wifi_scan_done_cb`(885)：**只存 records + 置 PENDING_SCAN_DONE**（在事件循环线程）
- `processPendingEvents`(790)→`applyScanRecords`(746)：LVGL timer 里做去重(同SSID取最强)/按RSSI排序/截断MAX。

---

## 二、逐点差异台账（微雪 | 我们 | 状态）

| # | 项 | 微雪 | 我们 | 状态 |
|---|----|------|------|------|
| L1 | WiFi 默认态 | 默认关(NVS wifi_en) | 开机就配SSID拉栈 | ❌架构不同(调试阶段不改) |
| L2 | 凭证持久化 | profile_mgr_add 写NVS | 无 | ❌未做(用户:先别做) |
| L3 | 空密码 | 只连OPEN | 已守卫不连WPA2 | ✅已对齐 |
| L4 | DISCONNECTED | request_reeval(走扫描选AP) | 裸 esp_wifi_connect 重试 | ⚠️空密码已守卫,非空密码仍裸重连(与微雪不同) |
| L5 | 扫描重试上限 | max_connect_retry=3 | WIFI_MAX_RETRY(需查,疑6) | ⚠️值可能不同 |
| S1 | 开机扫描 | selector_start 即 request_reeval | 曾删除→**刚恢复(vTaskDelay 2000 后扫)** | ✅方向对齐(待验证) |
| S2 | 扫描参数 | NULL=默认 active.min=0/max=120 | 曾 min=100/max=200→**刚改回 0/120** | ✅已对齐(待验证) |
| S3 | 扫描防打断 | should_start=!inflight 排队 | 已加 s_scan_inflight+pending | ✅已对齐 |
| S4 | 退避重扫间隔 | {1000,5000,10000,20000,30000} | empty_retry 1.2s×2 | ⚠️简化(可接受,但不等价) |
| S5 | 重扫判定 | 无profile匹配AP才重扫 | 结果空才重扫 | ⚠️我们没profile,判定basis不同 |
| U1 | 进页面 | is_enabled→requestScan | net_wifi_scan_start | ✅基本等价 |
| U2 | 扫描回调 | 只存records+置事件位 | fetch_to_cache(事件里取) | ✅等价 |

---

## 三、"微雪快、我们慢"的完整归因（读全后确定）
1. **微雪开机就在后台扫**（enabled→selector_start→request_reeval），页面打开时缓存已有 → 秒开。
2. **微雪扫描用驱动默认 0/120ms（13信道~1.5s）**；我们曾用 100/200ms（~2.6s），慢约1秒。
3. 微雪进页面再 requestScan 一次，叠加最新结果。
⇒ 我们慢 = ①删了开机扫描(已恢复) + ②扫描参数偏慢(已改0/120)。**这两处修完应接近微雪速度。**

---

## 四、本轮已改但【未烧录验证】的两处（方向有据，待确认）
- S2：net_wifi.c 扫描参数 100/200 → **0/120**（照 esp_wifi.h 默认，两处：主扫描+重扫任务）
- S1：net_wifi.c 任务结尾恢复开机扫描（vTaskDelay 2000 后 net_wifi_scan_start）
  ※ 之前"删预热"是错的；微雪是"开机即扫"，但要在 C6 就绪后。

---

## 五、仍存在、未处理的架构差异（需产品决策）
1. L1+L2：WiFi 默认关 + 凭证持久化 —— 做了才能"断电不丢失"。用户：前置清完再做。
2. L4：DISCONNECTED 我们仍是"裸 connect 重试"，微雪是"request_reeval 重新扫描选AP"。
   影响：若连上后掉线，我们的重连方式与微雪不同（微雪会重扫、可能换AP；我们死磕原AP）。
3. L5：重试上限值需核对（微雪3，我们 WIFI_MAX_RETRY=?）。

---

## 六、结论
- 我们"慢"的两个硬原因(S1/S2)已定位且有据修正，**建议只烧这一版验证**（不动L1/L2/L4）。
- L1/L2/L4 是架构级差异，调试阶段用户接受"手动连"，可暂不动；但**记录在此**，
  以后若出现"掉线重连行为异常""断电丢失"类 bug，先回来查这几条。

---

## 七、补读后新增的关键发现（之前跳过、现在补全）

### N1. 微雪 init 时【完全不 set_config】
esp_wifi_service.c:353 wifi_service_init_wifi_default：
```
esp_netif_init → event_loop_create_default → create_default_wifi_sta
→ esp_wifi_init(&WIFI_INIT_CONFIG_DEFAULT())
→ esp_wifi_set_storage(WIFI_STORAGE_RAM)
→ esp_wifi_set_mode(WIFI_MODE_STA)
→ esp_wifi_start()      ← 到此为止，没有 set_config
```
⇒ 微雪起 WiFi 时是"白纸"，靠 selector 连接时才 set_config。
我们：初始化路径会 set_config（配SSID或清残留）——思路不同，但目的(清残留防野连)已达到。

### N2. 微雪 kb_event_cb 密码 <8 位直接拦截（不发起连接）
WlanPage.cpp:1005-1013：`if (password_len < 8) { 提示; return; }` 才 startConnect。
我们：kb_key_cb 只判空(==0)，8 位以下不拦（WPA2 最少8位，短密码必连不上）。
⇒ 差异：我们缺"<8位拦截"，用户输 6 位会白连一次。

### N3. 微雪连接失败会回滚 profile
WlanPage.cpp finishConnect(false)：restore_profile_on_fail 时还原旧profile，否则
profile_mgr_delete(connecting_ssid) —— **不保留没连上的密码**。
我们：无 profile 概念，自然没有回滚（调试阶段手动，影响小）。

### N4. link_is_joining = CONNECTING | ASSOCIATED
WlanPage.cpp:64：**已关联(ASSOCIATED)也算 joining**，此时 requestScan 要 defer。
我们：只在 NET_WIFI_CONNECTING 时 defer，CONNECTED 时是"列表空才补扫"。
⇒ 微雪更保守：ASSOCIATED(没拿IP)时也不扫。我们 CONNECTED 后仍会扫(但已改为列表空才扫)。

### N5. selector_request_connect 连之前 scan_cancel_all
selector.c:1670 esp_wifi_service_scan_cancel_all —— 点连接时先取消所有扫描。
我们：net_wifi_start 的 s_task_up 分支已有 esp_wifi_scan_stop（早期加过? 需核对是否还在）。

### N6. applyScanRecords 去重/排序/截断
WlanPage.cpp:746：同SSID取最强(rssi)、按rssi降序、截断 MAX_AP_NUM。
我们：net_wifi_scan_get 直接读缓存（缓存里已排序? 需核对 cmp_rssi 是否用于缓存）。

### N7. selector 的"重扫"判定是 pick_best_candidate==false
即"扫到的AP里没有任何一个能匹配已存profile" 才退避重扫，**不是按数量**。
⇒ 印证我之前"n<8就重扫"是错的自造阈值（已撤回），微雪根本不按数量。

---
## 八、最终结论（全部读完、无跳过）
全部差异已列于上。**我们 vs 微雪** 关键未对齐项：
- L2 凭证持久化（断电不丢失）—用户暂缓
- L4 DISCONNECTED 用 request_reeval 而非裸connect —架构差异
- N2 密码<8位拦截 —小缺口，可补
- N4 ASSOCIATED 也算joining —小差异
- N5 连接前 scan_cancel_all —需核对我们在s_task_up分支有没有
其余(S1 开机扫/S2 扫描0-120/S3 inflight)已对齐。

---

## 九、补读 probe/throughput/blacklist（true 全读，共 908 行）
### probe.c(389)：连上后链路质量探测
独立 worker task + 队列 + esp_timer 周期（check_period_min 分钟级）：
定时 esp_http_client GET policy.url → 状态码/耗时。
- 失败 或 延迟>latency_max_ms 连续 latency_degraded_consecutive 次
  → 回调 WIFI_SEL_PROBE_EVENT_ACCESS_FAILED / LATENCY_DEGRADED
  → selector 收到后 blacklist_current(当前AP, blocked_seconds) + request_reeval
**启用条件：policy.probe.url 非空。微雪 board_wifi.c probe.url=NULL ⇒ 不启用。**

### throughput.c(408)：连上后吞吐探测
独立 task + 队列 + 周期定时：
esp_http_client 下载 max_bytes → 算 kbps；< min_kbps 连续 N 次 → THROUGHPUT_DEGRADED
→ selector blacklist + reeval。**微雪未配 ⇒ 不启用。**

### blacklist.c(111)：BSSID 临时黑名单
16 槽，每槽 {bssid, until_us}，esp_timer 毫秒级过期。配 probe/throughput 用。

### ★ 重要旁证（解答"掉线行为"差异）
微雪有"连上后持续检测链路质量→差/失败就拉黑当前AP+换更好的AP"的完整机制。
⇒ 印证差异 L4：微雪掉线/变差会自动 re-scan 换 AP；我们目前 DISCONNECTED 是裸 connect 死磕原 AP。
⇒ 这是架构差异（我们没 selector/probe/blacklist 这套），调试阶段手动连时可不管，
   但**若以后要"自动选最优AP/自动漫游"，必须回来参考这套设计**。

## 十、最终确认：8 文件 5666 行全部逐行读完，无任何跳过。

---

## 十一、A版验证通过（2026-12-13 03:16）
改动：S2 扫描参数 100/200→0/120 + S1 恢复开机扫描。
### 实测（冷启动）
```
9.21s  wifi init done
10.93s 开机扫描(active 0-120ms)
13.33s SCAN_DONE num=31        ← 2.4秒扫完31个(之前3-5秒)
15.51s 进页面 showing 24 cached first=CU_zruk ← 立刻有列表(之前首扫空/1条要等3-6秒)
16.44s 更新 scan got 24
26s/36s/54s... 持续正常，inflight pending 排队生效，无num=1、无210、无崩溃
```
⇒ 扫描速度对齐微雪，进页面秒开。**A版成功。**

---
## 十二、N2 补齐 + 5次重启稳定性验证通过（03:21）
改动：N2 密码<8位拦截（两处键盘确认：kb_key_cb + kb_event_cb，照微雪）。
### 5次重启实测
每次：wifi init→startup scan(~2s)→首扫1-2个→~3s补全24个(CU_zruk第一)→手动连→~4s got ip
- 5/5 全部成功 got ip，0 次 210，0 次崩溃
- 首扫仍1-2个(C6冷启动固有)→自动补扫3秒补全，进页面不空等
- N2生效：输3位密码 → "password too short (3) -> not connecting"，未白连、未打wifi状态
⇒ 链路稳定。当前调试模式(每次重启手动连)完全可用。

---
## 十三、L2 凭证持久化(断电不丢失) 实现并验证通过（03:28）
### 实现（照微雪 profile_mgr 数据模型，用IDF原生NVS不引入框架）
- NVS namespace "wifi_cred": key ssid/pass/en
- got ip 时 wifi_cred_save(ssid,pass)  ← 对应微雪 profile_mgr_add+set_last_working
- 开机任务里 若 s_pass 空 → wifi_cred_load() 读到就填入 → 自动连
  ← 对应微雪 has_enabled_profile→自动连
### 实测（3分钟多次重启）
```
第1次: no saved cred → 手动连 → cred saved → got ip
第3次起: 每次 loaded saved cred → auto-connect → 约7秒自动 got ip
4次重启全部自动连成功，0次210，0次崩溃
```
⇒ **断电不丢失完成**：连成功一次，之后每次开机自动连。
### 待优化(非阻塞)
- got ip 每次都写NVS(可改为"与已有相同则不写"减少flash磨损)。
- 若存的密码后来错了(路由器改密码)：会一直连不上，需用户手动连新的覆盖(微雪靠失败回滚profile，我们暂未做)。
### 03:3x 优化：cred_save 值相同不写 NVS
读现有 ssid/pass/en 逐字段比，完全一致直接返回不 commit，减少 flash 擦写。
实测：重启后 loaded=1/gotip=1/cred_saved=0（未重写），功能不受影响。

---
## 十四、崩溃根因定位与修复（03:43）—— 关键
### 崩溃现象
手动断开WiFi → 重启 → 偶尔崩。coredump: sdio_process_rx_task(sdio_drv.c:982) tlsf_free double-free。
崩溃时 net_wifi 任务卡在 net_wifi.c:498 `esp_hosted_get_coprocessor_fwversion` 等 RPC 响应。
实测另一次抓到: `rpc_core: Timeout waiting for Resp for Req[0x15e]`（就是该版本查询RPC）。

### 根因
C6 固件版本查询是 esp_wifi_start 后**第一个主动 RPC**，与"自动连+开机扫描"一起压 SDIO，
在 esp_hosted sdio rx buffer 管理上制造 double-free 竞态。它是**纯诊断**（只打印版本号）。

### 修复
去掉 C6 版本查询 RPC（net_wifi.c）。以后要看 C6 版本，在 UI 空闲时单查，别和开机连接/扫描抢。

### 实测（6轮 断开→重启）
```
6 次全部: loaded cred → auto-connect(~7s) → got ip → 扫描 → 断开 → 重启
0 次崩溃；无 RPC 超时；N6去重生效(仅一个305)；按RSSI降序
```
⇒ 崩溃解决。**注**: double-free 是竞态，6次不崩是好证据但不 100% 保证；
   若日后仍偶发，进一步降开机SDIO并发(延后开机扫描到连接稳定后)或做esp_hosted复位握手。

### 同期一起修复的
- N6: 先去重(同SSID取最强)再排序(照微雪applyScanRecords确切顺序)
- 扫描循环: inflight时清deferred + 连上后不自动补扫

---
## 十五、开放网络(无密码)连接修复 + 实测（04:01）
### 问题
"空密码不连"守卫(o'pen网络)挡住了用户手动连开放网络。
### 修复(不用全局标志，参数传递，无共享状态)
- net_wifi_start_internal(ssid,pass,allow_open)；外部两个入口:
  - net_wifi_start(ssid,pass) → allow_open=false（编译期自动连,密码空不连）
  - net_wifi_connect_open(ssid) → allow_open=true（用户连开放网络,密码空也连）
- UI 开放网络调用改 net_wifi_connect_open。
### 实测
```
connect open ssid=U-RFR9F1A → got ip 192.168.0.5   ← 开放网络连上
切回 reconfig->CU_zruk → got ip 192.168.1.20        ← 家WPA2正常
两者互不干扰，无死锁
```
### 发现副作用(记录,未改)
got ip 都存凭证 ⇒ 连开放网络会覆盖家网络凭证(NVS)。若连完不切回,下次开机连开放网络。
→ 可接受(单凭证策略固有);如需要可改:只在用户"主动标记为常用"时才存,或做多profile。
### 04:0x 开放网络不持久化(避免覆盖家凭证)
wifi_cred_save: 密码空(开放网络)直接return不写NVS。
实测: 连开放网络U-RFR9F1A(本次信号弱-83连不上,reason201/2/39) → 重启后
`loaded saved cred ssid='CU_zruk'` → got ip 192.168.1.20  ⇒ 家凭证保留✓,不再被开放网络覆盖。
待查: 开放网络连不上时 reconfig 出现9次(24~97s),疑反复重连;需确认是手动点还是自动重试。

---
## ★ 技术债：esp_hosted sdio double-free 本质缺陷（未修，记档）
### 根因（已精确定位，非随机竞态）
managed_components/espressif__esp_hosted/host/drivers/transport/sdio/sdio_drv.c:982
```c
copy_payload = malloc(len);
memcpy(copy_payload, payload, len);
H_FREE_PTR_WITH_FUNC(free_buf_handle, priv_buffer_handle);   // 977
ret = chan_arr->rx(chan, copy_payload, copy_payload, len);   // 979-980 第3参=copy_payload(让rx负责释放)
if (ret) HOSTED_FREE(copy_payload);                          // 982 ★ rx失败又free
```
⇒ 若 rx() 内部失败路径也已 free copy_payload(第3参), 982 再 free = double-free(tlsf_free block already free)。

### 现状处理(应用层规避)
已去掉 C6 版本查询RPC(主触发点)，6次断开重启不崩。未做"先扫后连"(用户:算了)。
### 本质修法(若日后复发或想治本)
1. 看 esp_wifi_remote 的 rx 实现: 失败时是否 free copy_payload(第3参)
2. 按"谁释放"二选一: rx失败自己free→删982; rx从不free→留982
3. 构造rx失败场景验证(难)
⚠ 改第三方组件,升级冲突需维护patch;改错方向→内存泄漏更难查。

---
## ★★ 根本解：升级 esp_hosted（官方已修 SDIO RX heap corruption）
### 社区反馈（确认不是个案）
- esp-hosted-mcu #167: ESP32-P4+C6+Waveshare 同款硬件 "Unrecoverable host sdio state" 崩
- esp-hosted-mcu #226: rpc_wifi_scan_get_ap_records 从NULL payload memcpy, 冷启动6/6 panic,
  前置 sdmmc_send_cmd 0x109(CRC) → SDIO链路失败致RPC响应丢失
### 官方修复
- esp_hosted v2.12.10: "fixed SDIO RX heap corruption on transport deinit and hardened RX buffer allocation"
  ← 正是我们遇到的 double-free/堆损坏
- v2.12.12: removed memory leaks caused by mempool
### 我们的现状
- 当前 esp_hosted = 1.4.7（差十几个大版本！前面 idf_component.yml 早记录"1.4.7 扫描缺AP"）
- 1.4.7 是"被迫"：升级2.x必须同时烧C6 slave固件到匹配版本
### 根治方案（大动作，需专门时间）
1. 升级 esp_hosted 到 2.12.10+（建议2.13.1或最新）
2. **同步烧 C6 slave 固件到匹配版本**（host/slave 必须严格对齐，否则通信异常）
3. 收益：一次根治 double-free + 扫描缺AP + unrecoverable sdio state 三个问题
4. 替代：若暂不升级，保持现状（已去C6版本查询RPC规避主触发点，6次断开重启不崩）
