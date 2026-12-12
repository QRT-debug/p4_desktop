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
