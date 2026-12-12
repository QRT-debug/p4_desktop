# WiFi 完整分析 · 微雪整套 vs 我们（2026-12-12 23:44）

> 本文整合三份笔记：WIFI_CONNECT_STATUS / WAVESHARE_WIFI_CHAIN / WAVESHARE_LVGL_WIFI_UI。
> 现状、差距、根因一处在。不含代码改动。

---

## 一、微雪整套架构（服务层 + UI 层，逐文件通读结论）

### 完整链路
```
WlanPage.cpp (UI，LVGL 任务)
   │  点击 → lv_async_call 推迟；订阅事件 → pending_events 置位
   │  100ms lv_timer → processPendingEvents → 在 LVGL 任务内改 UI
   ↓ board_wifi_service_request_connect(ssid, pwd, prio, 0)
board_wifi.c (board 层，独占一个 service，管理 netif/event loop/driver/NVS)
   ↓ esp_wifi_service_request_connect()
esp_wifi_service.c
   → 存 profile 到 NVS → 停 agent → 启 selector → selector_request_connect
esp_wifi_service_selector.c
   → 从扫描结果取 authmode / pin BSSID+channel
   → dispatch STA_CONFIG 事件 → esp_wifi_set_config() → esp_wifi_connect()
   ↓
事件经 ADF event hub 回传 → board 更新 link 快照 → UI timer 消费 pending_events
```

### 服务层 7 条设计
1. **连接不是裸 esp_wifi_connect**：request_connect → profile → selector → connect，
   selector 管重试(3次)、扫描退避(1/5/10/20/30s)、失败 profile 回滚。
2. **threshold.authmode 从扫描结果取**（selector.c:482），必要时 pin BSSID+channel。
   我们重连时 `cfg={0}` → authmode=OPEN、不 pin → 很可能就是 CU_zruk(WPA2) 连不上之因。
3. **事件驱动非轮询**：CONNECTED/DISCONNECTED/GOT_IP/STA_CONFIG 经事件总线；
   UI 的 timer 只处理事件队列。我们靠 net_wifi_state 轮询 + 自己数超时。
4. **事件处理器三铁律**（board_wifi.h:36-39）：不阻塞、不碰 LVGL、不调会发事件的 WiFi API。
5. **扫描是带回调的共享 agent**：回调直接收 ap_records；同 cfg 多请求合并一次 driver scan；
   连接中 defer、连完补扫。
6. **协处理器版本校验**：esp_hosted_get_coprocessor_fwversion() 读 C6 固件版本
   （微雪代码里当前被注释，但整套是围绕 hosted 协处理器设计的）。
7. **失败 profile 回滚**：密码错时恢复旧 profile 或删除，避免拿错密码无限重试。

### UI 层 6 条设计
1. **后台回调只置位**：service 回调 / scan_done_cb 只加锁拷贝数据 + pending_events.fetch_or()，
   绝不碰 lv_obj_t*。UI timer(100ms) exchange(0) 一次性取走在 LVGL 任务内统一处理。
2. **数据严格隔离**：LVGL-task state（ui_state/ap_list/lv_obj* 只有 LVGL 碰）vs
   Shared（atomic pending_events / mutex scan_records）。
3. **lv_async_call**：点击会导致对象重建的，推迟到下一轮，不在自己事件里删自己（use-after-free）。
4. **状态机单一入口**：setUiState() 统一管所有显隐（Off/Scanning/Idle/Password/Connecting）。
5. **键盘/输入框页面级预创建一次 + HIDDEN 切换**；列表用 lv_list + 图片信号；
   rebuild 保持 scroll_y；只在 link 状态真变时 rebuild。
6. **全用内置 montserrat 字体**，永不方格。

### 一句话
微雪把 WiFi 做成**带状态机、事件总线、profile、selector 的服务 + 单入口 LVGL 消费**；
我们做成**几个裸 esp_wifi API + 多处回调直接改 UI + 轮询标志**。

---

## 二、我们的现状（诚实版）

### 已经做对、保留的
- 扫描结果在 SCAN_DONE 当场取全（CU_zruk 稳定 ap[0]，漏扫已解决）
- 删掉 scan_refresh_ui 开头的无条件 lv_obj_clean（滑动 6→22-38fps）
- 列表文字合并、ASCII 信号格（无方格）

### 今晚我造出来、还没清的烂摊子
- **esp_hosted 第三方驱动 6 处本地补丁**（git 不跟踪，手动改的）：
  sdio_drv.c 4 处 assert→容错、transport_drv.c 2 处、mempool.c/h 诊断计数。
  把厂商"分配失败即崩"改成丢帧/继续 → 掩盖错误、连接卡死不回报。
- WIFI_MAX_RETRY 5→2（无依据）
- LVGL 任务优先级 6→10/绑核1（照搬微雪但版本/环境不同）
- 一堆诊断日志（internalDMA、mempool 计数、断连 reason）

### 当前板子行为
输 CU_zruk 密码 → `reconfig -> CU_zruk, connecting` → 无 DISCONNECTED、无 got ip → 显示失败。
之前会被 coredump assert 崩溃；打了补丁后变成"卡住不回报"。

---

## 三、根因判断（标注等级）
- **崩溃根因 = 我改的 esp_hosted 补丁**（推断，但 coredump 崩点正是我改的文件；
  mempool 实测 outstanding=0 已推翻我自己先前的"DMA 泄漏"说法）。
- **CU_zruk 连不上 = 老问题**（一手：日志显示连接路径今天一行没改，
  今天第一个提交前就已记录连不上）。最可能技术因：threshold.authmode=OPEN 去连 WPA2（推断）。

---

## 四、收敛方向（待用户决定，本文不动代码）
1. 撤销我造的：还原 esp_hosted 6 处补丁 + 无依据改动 → 回到厂商行为。
2. 保留我修对的：扫描取全、去 clean、ASCII 信号。
3. 在当前 LVGL9.6/IDF6.1/hosted1.4.7 组合内，照**设计思想**（不是抄代码）补齐：
   - 连接配置从扫描结果取 authmode / pin BSSID
   - 后台回调→UI 改成 pending_events + 单 timer（现在还散着）
   - 会重建对象的点击用 lv_async_call

以上仅为分析，代码未动。
