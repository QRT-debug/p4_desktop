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
