# 微雪完整 WiFi 链路 · 通读笔记（2026-12-12 23:4x）

## 目的
完整读懂整套怎么落地，不是找补丁。以下全部来自逐文件通读。

## 链路分层（4 层，3116 行已读完关键路径）

```
WlanPage.cpp (UI)
   ↓ board_wifi_service_request_connect(ssid, pwd, prio, 0)
board_wifi.c (board 封装，独占一个 service)
   ↓ esp_wifi_service_request_connect()
esp_wifi_service.c
   → 存 profile 到 NVS
   → 停掉所有 agent
   → 启动 selector
   → selector_request_connect(ssid)
esp_wifi_service_selector.c
   → 从 profile 取 ssid/password
   → 从扫描结果取该 SSID 的 authmode，必要时 pin BSSID+channel
   → dispatch STA_CONFIG 事件
   → esp_wifi_set_config()
   → esp_wifi_connect()
事件经 adf_event_hub 回传 → board 更新 link 状态 → UI 从事件队列更新
```

## 关键设计（我今晚全没照做）

### 1. 连接不是直接 esp_wifi_connect
微雪：`request_connect` → 存 profile → **selector** → set_config → connect。
selector 负责重试策略（max_connect_retry=3）、扫描退避(1/5/10/20/30s)、
从扫描结果取真实 authmode 和 BSSID。
我们：直接 `esp_wifi_set_config` + `esp_wifi_connect`，没有 selector、没有 BSSID pin。

### 2. 连接配置从扫描结果取 authmode（selector.c:482）
```c
cfg.sta.threshold.authmode = ap->authmode;   // 从扫描结果
if (pin_bssid) { cfg.sta.channel=ap->primary; cfg.sta.bssid_set=true; ... }
```
我们重连路径 `wifi_config_t cfg={0}` → authmode=0(OPEN)、不 pin BSSID。
**这可能是 CU_zruk（WPA2-CCMP）连不上的直接原因。**

### 3. 事件驱动，不是状态轮询
微雪：所有连接结果通过 ADF event hub（CONNECTED/DISCONNECTED/GOT_IP/STA_CONFIG）
同步分发；board 维护 link 状态快照；UI 的 timer(100ms) 只处理 pending_events。
我们：`net_wifi_state()` 轮询 + scan_done_take 标志 + 自己数超时 tick。

### 4. 事件处理器三条铁律（board_wifi.h:36-39）
- 不阻塞
- 不直接碰 LVGL
- 不调用会发事件的 WiFi service API
微观：UI 只在 timer 里根据 pending_events 更新，事件回调只置标志。

### 5. 失败 profile 回滚（WlanPage.cpp:finishConnect）
密码错时：若之前有该 SSID 的 profile 就恢复旧的，否则删除，
**避免拿着错误密码无限重试**。我们没有任何回滚。

### 6. 扫描是带回调的共享 agent
- `esp_wifi_service_scan_request(handle, cfg, cb, ctx)`：回调直接收 ap_records
- 多个请求共享一次 driver scan（同 cfg 合并）
- 连接中 defer，连完补扫
- UI 侧 100ms timer 只处理事件队列，不碰 SDIO

### 7. 协处理器版本校验（board_wifi.c:96-109）
`esp_hosted_get_coprocessor_fwversion()` 读 C6 固件版本（当前代码里被注释掉了）。
说明整套是围绕 esp_hosted 协处理器设计的，且明确知道版本要匹配。

## 我们与微雪的本质差异（一句话）
微雪把 WiFi 当作**一套带状态机、事件总线、profile、selector 的服务**来用；
我们把它当作**几个裸 esp_wifi API 调用**来用。这不是版本问题，是架构层次问题。

## 我没有再犯的做法
本文件只是通读记录，不含任何代码改动建议。下一步做什么由用户决定。
