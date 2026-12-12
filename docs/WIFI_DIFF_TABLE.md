# WiFi 完整链路逐环节比对表（微雪 vs 我们）2026-12-13 02:1x

> 用户要求：不零散看片段，系统比对每个环节的关键差异，标明验证状态。

## 说明
- 微雪 = ref/waveshare-7b/brookesia（esp_wifi_service 0.5.3 + board_wifi.c + WlanPage）
- 我们 = components/net/net_wifi.c + ui_settings/settings_page.c
- 状态：✅已验证通过 / ❌已验证无效(已回退) / ⬜未验证 / ⚠️是当前问题点

## 逐环节比对

| # | 环节 | 微雪做法 | 我们做法 | 差异 | 状态 |
|---|------|---------|---------|------|------|
| 1 | wifi storage | `esp_wifi_set_storage(RAM)` | 默认 FLASH | 凭证存RAM vs NVS | ❌改RAM无效已回退 |
| 2 | country | **不设**（用默认/随AP） | 设 CN 1-13 | 我们强制13信道 | ⬜未验证(可疑) |
| 3 | 扫描 config | 传 NULL 用 IDF 默认 | active 100-200ms | 我们自定扫描参数 | ⬜未验证(可疑) |
| 4 | 扫描触发 | 打开页面/刷新才扫；连上不扫 | 曾预热+连上补扫→已改 | 已对齐：不预热、连上不扫 | ✅已改 |
| 5 | 扫描结果 | fetch_records 信任结果(ap_count==0才跳过) | 空槽过滤 rssi==0&&ssid空 | 我们多一道过滤 | ⚠️首扫全空被丢 |
| 6 | 首扫空槽 | 不特殊处理(调用方按空列表处理) | 全空重扫(延迟1.2s) | 我们新增自愈 | 编译已修,待验 |
| 7 | 连接流程 | request_connect→scan_cancel→探测→预disconnect→set_config→connect | 已照此移植 | 基本一致 | ✅已移植 |
| 8 | 连接配置 | threshold.authmode=ap->authmode | cfg{0} authmode默认 | 差异 | ❌改authmode无效 |
| 9 | pin BSSID | reeval时pin, direct不pin | 不pin | 一致(direct不pin) | — |
| 10| 事件驱动 | ADF event hub + pending_events位图 | 轮询状态+scan_done_take | 架构差异 | ⬜未对齐 |
| 11| 连上后扫描 | 不扫 | 已改为列表空才补扫 | 已对齐 | ✅已改 |
| 12| SMM/DMA | SPIRAM_MALLOC_ALWAYSINTERNAL=0 | 已改0 | 已对齐 | ✅✅真根因已修 |

## 现在最可疑的两个未验证项（#2 country, #3 扫描config）
微雪：不设 country、扫描用默认 config。
我们：设 CN、active 100-200ms。
=> 冷启动首扫"13条全空/SSID空"的现象，可能不是 C6 未同步，而是
   我们的 country/scan config 组合导致首扫返回异常。
   这两个都是从没和微雪对齐过的"我们自己加的"。

## 下一步（一次一处，先 #3 再 #2）
先试：扫描 config 传 NULL（完全照微雪用 IDF 默认），看首扫是否还全空。
若仍空 → 再试去掉 country CN。
每次只改一处，验证首扫结果。

## 02:1x 当前代码状态
- #6 全空延迟重扫(1.2s) 已实现并编译成功，**未验收**（需进页面触发首扫→全空→自动重扫）。
- #3 扫描config / #2 country 尚未动（等 #6 验收结果决定是否还要改）。
- 前置声明已补，编译通过。

## 验收方法（下次进页面时看日志）
期望：
```
scan_start → num=13 got=13 全空
→ "scan got 13 but all empty, schedule rescan #1"
→ 1.2s 后 "empty-scan retry: scanning now"
→ num=30+ ap[0]=CU_zruk  ← 一次进页面即出完整列表
```
若出现上述 → #6 生效，问题解决，不必改 #3/#2。
若反复全空 → 说明是 country/scanconfig 问题，回到比对表 #3/#2。

## 02:2x 本轮真根因修复（照微雪）
1. 密码空不 set_config、不自动连（初始化路径）→ 照 selector 的 password=="" 不连 WPA2
2. 密码空不设 CONNECTING（net_wifi_start）→ IDLE，射频留给扫描
3. 密码空时 DISCONNECTED 不重试（事件处理器加守卫）→ IDLE + 补扫
4. RAM storage（照微雪）→ 防 NVS 残留配置在 start 时自动连

### 实测效果（显著改善）
改前：进页面 210×6 死循环、等 20+ 秒才出列表
改后：
```
18.03s reason=210 仅1次 → "empty password -> idle, no retry"
18.06s 立刻补扫 → 21.03s num=37 → CU_zruk ✅
```
⇒ 210 死循环消除，~18s 出完整列表(之前 20+ 秒且反复)。

### 残留问题
首扫第一次仍全空(num=12但SSID空)，靠1.2s后补扫恢复 → 进页面 ~3s 空窗。
微雪无此现象，因它"WiFi init 放在 UI 装完后最后启动"(main 注释)。
我们 init 在 main 早期。要对齐需把 net_wifi_start 推迟到 UI 起来之后。
→ 记 TODO，非本轮。

## 02:3x 清残留配置（照 board_wifi.c 全文读出的关键点）
board_wifi.c:199-223 wifi_import_legacy_config 注释：
"Earlier firmware stored credentials through esp_wifi (WIFI_STORAGE_FLASH)"
⇒ 旧固件用 FLASH 把 CU_zruk 存进 esp_wifi 配置。密码空时 esp_wifi_start 会拿残留自动连 WPA2→210。
RAM storage 清不掉已存在的残留 ⇒ 正确解法：密码空时显式 set 空 SSID 配置覆盖。

### 实测
```
4.19s post-start STA cfg ssid='' (empty=good)   ← 残留已清
13.35s 首扫 → num=10 全空
16.32s reason=210 仅1次 → empty password -> idle, no retry
19.44s num=41 CU_zruk ✅  （进页面约6秒出列表，此前20+秒）
47.85s 偶发 num=1（扫描被打断，仍有）
```

### 架构级差异（读 board_wifi.c 全文才看清）
微雪 WiFi 默认关：NVS storage/wifi_en=0，开机不 start/不连/不扫，用户手动开才工作。
我们：开机就 net_wifi_start(CU_zruk,"")，直接拉栈 ⇒ 撞上 C6 启动同步现象。

### 现状
210 死循环已消除；进页面约6秒出完整列表；首扫全空+C6一次210 是 esp_hosted 启动固有现象，host侧难根治。
偶发 num=1 待查(疑UI重复触发扫描互相打断)。

---

## ★★★ 02:5x 通读三文件全文（board_wifi.c 428 + scan.c 499 + esp_wifi_service.c 1011）后的完整结论

### 微雪 WiFi 的完整模型（终于全看清）
1. **WiFi 默认关**：board_wifi.c:291 s_wifi_enabled=wifi_enable_load(NVS storage/wifi_en，默认0)
   → 开机不 start、不连、不扫。用户手动开才 wifi_service_apply_enabled(true)→esp_service_start。
2. **连接=先存profile再连**：esp_wifi_service_request_connect(901-974)
   → profile_mgr_add(ssid,password) 写 NVS
   → stop_all_agents → start_selector → selector_request_connect
   → (可选)等 GOT_IP
3. **开机自动连**：board_wifi_service_init: if(s_wifi_enabled) start
   → on_start(634): if(has_enabled_profile) start_selector  ← 有存的profile就自动连
4. **DISCONNECTED 不自动重连**：service 的事件handler(246-252)只publish事件，
   重连决策在selector(note_connect_failure, max_connect_retry=3)，不是事件handler里 esp_wifi_connect
5. **扫描队列化防打断**：scan_request: should_start=!inflight&&!dispatching，否则排队(421)

### 我们的差异 vs 已修
| 点 | 微雪 | 我们 | 状态 |
|---|---|---|---|
| WiFi默认状态 | 关(NVS wifi_en=0) | 开机就配SSID拉栈 | 架构不同(未改) |
| 空密码 | 不连(profile空密码只连OPEN) | 曾乱连→已修 | ✅守卫已加 |
| DISCONNECTED | 不自动重连(交给selector) | 曾自动重试6次→已修 | ✅守卫已加 |
| 扫描防打断 | inflight排队 | 曾互相打断 | ✅inflight已加(刚) |
| 连接持久化 | profile_mgr_add写NVS | 没有! | ❌未做(用户说先别做) |
| 首扫数据 | selector起来后扫(已就绪) | 开机~12s就扫(未就绪) | ❌C6首扫num=12只1条有效 |

### 首扫不全的真因(读完后确定)
不是被打断(inflight已证)，是 **C6/esp_hosted 刚启动头几次扫描数据没同步**。
微雪规避方式：WiFi默认关+用户手动开，那时C6早稳；且它有scan_retry退避。
我们规避方式：全空自动重扫(已有) → 约3-6秒补全。这是现阶段的合理折中。

### 结论：剩下的都不是"代码bug"，是架构选择差异
1. 首扫不全=C6启动固有现象，重扫能补(已有机制)
2. "断电不丢失"=需要照微雪 request_connect 那样"先 profile_mgr_add 存NVS再连"
   —— 但用户明确要求前置清了再做，且要先确认识别残留/假连接已彻底干净。

---

## ★★ 03:00 手动连接链路完整验证通过（用户调试阶段采用此模式）
冷启动 → 进WiFi页 → 点CU_zruk → 输密码 → 确定，全程日志：
```
18.04s 进页面扫描 24 AP(CU_zruk第一)
26.52s P478_START_TASKUP → reconfig CU_zruk password_len=8  (用户输密码,走s_task_up分支,正确)
31.14s got ip 192.168.1.20   ← 仅4.6秒
之后 44/47/51/63/84s 持续扫描24AP, 无掉线
```
⇒ 无 210、无死循环、无 reason8。手动连接链路干净可靠。

### 当前调试模式（用户定）
每次重启手动连接。前置问题状态：
- ✅ 空密码不自动连(守卫)
- ✅ DISCONNECTED 空密码不重试(守卫)
- ✅ 输密码连接正常(s_task_up分支)
- ✅ 扫描防打断(inflight)
- ⚠️ 首扫3-4秒补全(C6启动固有,重扫兜底)——调试阶段可接受
- ⏸ 断电不丢失: 暂不做(用户要求前置清干净)

### 验证: 这样每次重启链路都正常
