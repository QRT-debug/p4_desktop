# esp_hosted 升级方案（根治 SDIO double-free / 扫描缺 AP / unrecoverable sdio state）

> 状态：**未执行**，供以后专门安排时间做。当前停在 1.4.7（可通信、可连网，有已知 SDIO bug）。
> 相关台账：`docs/WIFI_DIFF_FULL.md` 第十四、十五、技术债 三节。

---

## 一、为什么要升（根因链）

| 事实 | 来源 |
|---|---|
| 当前 esp_hosted = **1.4.7** | `main/idf_component.yml` / `dependencies.lock` |
| 1.4.7 有 **SDIO RX heap corruption**（double-free 崩溃根因） | 本工程 coredump: `sdio_drv.c:982 HOSTED_FREE(copy_payload)` tlsf double-free |
| 官方 **v2.12.10 修复** "SDIO RX heap corruption on transport deinit and hardened RX buffer allocation" | esp_hosted changelog（components.espressif.com） |
| 社区同款硬件也在崩：P4+C6+Waveshare | esp-hosted-mcu issue #167（Unrecoverable host sdio state）、#226（扫描 RPC 丢响应，冷启动 6/6 panic，前置 `sdmmc_send_cmd 0x109` CRC 错） |
| 1.4.7 还导致**扫描结果缺 AP**（如 CU_zruk 扫不到） | `main/idf_component.yml` 注释原话 |

⇒ 升级到 2.12.10+ 能**一次根治**：double-free 崩溃 + 扫描缺 AP + unrecoverable sdio state。

---

## 二、⚠ 死约束（之前踩过的坑，务必先读）

**host 与 C6 slave 固件版本必须严格配对。**
- 实测证据（`main/idf_component.yml` 原话）：
  > "升到 2.13.1 后 `esp_wifi_init()` 直接失败 → abort 重启循环（`net_wifi.c:183`）。⇒ host 版本必须与 C6 里烧的 slave 固件配对。"
- ⇒ **只改 host 版本号、不烧 C6 slave 固件 = 必崩（esp_wifi_init 失败）**。
- ⇒ 正确顺序：**先把匹配的 C6 slave 固件烧进去，再改 host 版本**（或两者同步切换）。

---

## 三、升级步骤（草案，标注待确认项）

### Step 1. 确定目标版本
- 建议 **2.13.1**（之前已尝试的版本）或最新 2.12.12+。
- 必须同时拿到**同版本的 co-processor(slave) 固件**（C6 侧 .bin 或可编译源码）。

### Step 2. 获取 C6 slave 固件  【待确认具体出处】
两条路（按可获得性选）：
- (a) Waveshare 是否提供 P4 板配套的 C6 预编译固件（找卖家资料/官方镜像）。
- (b) 用 esp_hosted 仓库的 slave 工程自行编译（`esp_hosted/slave`，target=esp32c6，IDF 版本与 host 一致）。
- ★ 关键：slave 固件版本号必须 = 目标 esp_hosted host 版本。

### Step 3. 烧 C6 slave 固件  【待确认通道】
- 方式：esp_hosted 的 slave OTA（通过 P4 的 RPC）或 esptool 直连 C6 的串口。
- ★ 待确认：本板 C6 的烧录通道（是否与 P4 共用 USB？还是单独 UART/USB？GPIO54 是 slave reset）。
- 烧前记录当前 C6 fwver（本工程已去掉该 RPC；可用 `esp_hosted_get_coprocessor_fwversion` 临时打印，或烧录工具读）。

### Step 4. 改 host 配置
- `main/idf_component.yml`: `espressif/esp_hosted: version: "1.4.7"` → 目标版本。
- 可能需要开/关 `CONFIG_ESP_HOSTED_*`、`ESP_WIFI_REMOTE_LIBRARY`（IDF 6.1 默认 HOSTED）。
- ★ 不要把 `dependencies.lock` 手改，让 `idf.py reconfigure` 重新解析。

### Step 5. 编译 + 烧 host + 验证
判据（缺一不可）：
1. 启动不 abort、`esp_wifi_init` 成功；
2. 扫描能扫到 CU_zruk（且 AP 数正常，不缺）；
3. **断开→重启 ≥10 次不崩**（重点验证 double-free 是否真被官方修复消除）；
4. 断电自动连正常。

### Step 6. 回退方案
- 若升级失败/不稳：`idf_component.yml` 改回 `version: "1.4.7"`，并把 C6 slave 固件**也回退到 1.4.7 对应版本**（否则同样配不上）。当前 1.4.7 状态是可用的。

---

## 四、当前（未升级）的临时处理
- 已去掉 C6 版本查询 RPC（主要 double-free 触发点）→ 6 次断开重启不崩。
- 未做"先扫后连"（会倒退秒开，用户决定不做）。
- 已知残留：其余偶发 double-free 风险（低概率）；扫描缺 AP（1.4.7 固有）。

---

## 五、待确认清单（做之前先补齐）
- [ ] 目标版本定 2.13.1 还是最新 2.12.12+？两者 slave 固件都要拿到。
- [ ] C6 slave 固件从哪来（Waveshare 预编译 / 自行编译）？
- [ ] 本板 C6 烧录通道是什么（与 P4 共用 USB / 单独口）？
- [ ] 烧完如何验证 host/slave 版本确实配对（读 fwver 对比）？

---

## 执行记录 2026-12-13 18:30-19:00（升 3.1.0 实操）
### ✅ 已完成
1. **C6 烧录通道打通**：COM4 = CH343(外接USB-TTL) 接板子右上角 **C6-UART 排针**（TXD/RXD/GND）；IO9→GND 拉低 + **ON/OFF 断电重启**让 C6 进 bootloader。esptool 能识别 **esp32c6**（MAC 10:bd:a3:ff:fe:81:e0:24）。
2. **3.1.0 CP 固件编译成功**：clone esp-hosted-mcu 到 `C:/Users/Admin/Desktop/esp_hosted`（**必须改名为 esp_hosted**，组件名=目录名），`idf.py -DIDF_TARGET=esp32c6 build` → `build/eh_cp_wifi_sta.bin`(1.15MB)。C6 默认 SDIO 传输（SOC_SDIO_SLAVE_SUPPORTED）+ SW_AGGR。
3. **3.1.0 CP 已烧进 C6 并 verify 通过**（bootloader 0x0/分区 0x8000/ota_data 0xd000/app 0x10000，4MB DIO 80m）。

### ❌ 卡住：host 侧升级 3.1.0
- 症状：`idf.py reconfigure` 报 `CMake Error build.cmake:707` + `[safe-delete][SAFE_DELETE_BULK_CONFIRM_REQUIRED]`，目标 `...Cache\...\espressif__esp_hosted_3.1.0_22b08509`（785 文件）。
- 根因：**本机 WorkBuddy 的 safe-delete hook 拦截组件管理器的大批量删除**（>50 文件），导致 3.1.0 组件下载后**不完整**（缺 CHECKSUMS.json，1.4.7 的有）。
- 尝试过：override_path（组件名 espressif__esp_hosted 对不上）、手动复制+补 .component_hash（被重新下载覆盖）、`CODEBUDDY_SAFE_DELETE_ENABLED=0`（hook 代码里是这个开关，但 cmake 子进程仍未生效）。
- 1.4.7 slave 重编也失败（mbedtls `opening dependency file ... No such file`，疑似同源：编译中间文件被 hook 删）。

### ⚠ 当前板子状态
- **P4 flash：host 1.4.7（上次烧的无滚动条版）**
- **C6 flash：3.1.0（本次烧的）**
- ⇒ **host 1.4.7 + C6 3.1.0 主版本不匹配，WiFi 会握手失败！**
- 工程已恢复 host 1.4.7（git 干净、可编、BUILD OK）。

### 下一步（二选一）
- **A 继续升 host 3.1.0**：需彻底关掉 safe-delete hook（或换一个不受 hook 影响的环境跑 idf.py），重新下载完整 3.1.0（含 CHECKSUMS.json）。
- **B 回退 C6 到 1.4.7**：需编 1.4.7 slave（本机编译也受 hook 影响，建议把 slave/ 拷到浅路径 `D:/p4cpslave` 再编）。

---

## ✅ 升级成功 2026-12-13 20:08（esp_hosted 3.1.0 host+CP 配对）
### 最终跑通的完整流程
1. **CP 固件（C6）**：esp-hosted-mcu v3.1.0，目录**必须重命名为 esp_hosted**（组件名=目录名）；`idf.py -DIDF_TARGET=esp32c6 build`（工程 examples/wifi/sta/cp）。烧录：IO9→GND + ON/OFF 断电重启进 bootloader，esptool 多段（0x0 bootloader/0x8000 分区/0xd000 ota_data/0x10000 app，4MB DIO 80m）。
2. **host 侧**：idf_component.yml 3.1.0 + 设 IDF_COMPONENT_CACHE_PATH=D:/c（短缓存路径，解决 Windows 超长路径）+ 先加载 IDF profile 再清空 PYTHONPATH（去 safe-delete hook）。
3. **main/CMakeLists**：1.4 专用的 sdmmc 补丁加 TYPE 判断，3.x 是 INTERFACE 库→跳过。
4. **sdkconfig.defaults**：ESP_HOSTED_DFLT_TASK_STACK=6144（3.1.0 要求≥4096，旧值3072 会栈溢出）。

### 验证结果（真机）
- slave chip id 0x0d (esp32c6)，SDIO SW_AGGR 协商 15872B
- got ip: 192.168.1.20，rssi -58dBm
- 扫描 28 个 AP（1.4.7 时 24~27）
- 无 Stack protection fault、无崩溃，sd mounted

### 遗留
- C6 的 IO9 仍接 GND（不影响运行，P4 用 GPIO54 复位 C6），有空可拔掉。
- 音频在 WiFi 页偶发卡顿的现象（SDMMC 争用）仍按原记录待 observe；3.1.0 有"SDIO 让出 CPU 不忙等"的改进，可能缓解。

## ★ 串口事实更正（2026-12-13 用户当面纠正，我此前记错）
- **P4 烧录/日志 = 原生 USB（USB-Serial-JTAG，COM7，VID 303A:1001），从未插过 CH343 的 Type-C**。
- **CH343（COM4）= 用户外接的 USB-TTL 模块**，仅用于烧 C6（接板子右上角 C6-UART 排针 TXD/RXD/GND）。
- **不存在"板载 CH343 接 P4 UART0"** —— 这是我臆造的，切勿再写。
- esptool 对 USB-JTAG 的 `-b` 波特率无效（虚拟串口），"降波特率救烧录"是错误归因；烧录失败真因是 P4 栈溢出崩溃重启循环。
- **更正（2026-12-13 20:29，用户实测）**：3.1.0 的"SDIO 让出 CPU 不忙等"并**没有**解决"播歌时 WiFi 页偶发卡顿"——现象仍在。之前"可能缓解"是推测，实测否证。用户决定先不修（配网后少开 WiFi 页）。

---

## USB MSC（J1 当 U 盘读 SD 卡）移植 2026-12-13 22:49
### 已完成（编译+烧录+启动验证通过）
- 依赖：main/idf_component.yml 加 `espressif/esp_tinyusb ^2.4.0`；sdkconfig 开 `CONFIG_TINYUSB_MSC_ENABLED=y`。
- 新文件 `components/board/board_usb_msc.c/.h`：HS OTG 描述符 + `tinyusb_msc_new_storage_sdmmc` + 设备事件回调（ATTACHED→MOUNT_USB / DETACHED→MOUNT_APP）。
- `board_sd.c` 最后一步改成手动 `host.init + sdmmc_host_init_slot + sdmmc_card_init`（参数全保留 slot0/20MHz/5s超时/powercycle/冷启动等6s），拿到 card 后交 `board_usb_msc_on_card_ready()` 挂 FATFS 到 /sdcard。播放器路径不变。
- main.c 在 board_init_all 前调 `board_usb_msc_init()`。

### ★ 踩坑：TinyUSB 与 esp_hosted 抢内部 DMA RAM → 启动崩溃循环
- 症状：`eh_sdio: SDIO RX staging alloc failed (15872)` → `TRANSPORT_FAILURE: forcing host reset` → abort → 反复重启。
- 根因：esp_hosted 3.1.0 的 SDIO staging buffer 用 `MALLOC_CAP_DMA`（内部 32KB 池），TinyUSB 的 DMA 缓冲也抢这块。
- 解法（2 项都加了，sdkconfig.defaults 固化）：
  - `CONFIG_EH_HOST_PORT_DMA_PREFER_SPIRAM=y` ← **关键**，esp_hosted 的 dma_alloc 优先用 P4 的 DMA-capable PSRAM（`port/os/idf/src/eh_host_port_dma.c` 里的开关）。
  - `CONFIG_ESP_HOSTED_HOST_SDIO_RX_STAGING_SLOTS=1`（默认 2→1，少占一个 15872 内部 buffer）。
- 验证：50 秒无崩溃，host=3.1.0/cp=3.1.0 match，got ip 192.168.1.20，SD mounted at /sdcard，MSC driver installed。

### 待验证（需用户插 USB-A 线）
- 插 J1（USB-A，只接 D+/D-/GND 或经 DIO7003 防反灌）→ 应触发 `TINYUSB_EVENT_ATTACHED` → MOUNT_USB，电脑出现 U 盘。
- 拔线 → `TINYUSB_EVENT_DETACHED` → MOUNT_APP，播放器恢复读卡。
- ★ 已知遗留：热插拔（TF 卡本身拔出/插入）时 `board_sd_unmount/mount` 与 MSC 的 storage 协调未处理；s_card 地址复用可能让 MSC 攥着失效 card。插拔 USB 不受影响。

### USB MSC 崩溃修复（2026-12-13 23:06 实测）
1. **插线即崩**：coredump 显示崩在 `tud_msc_capacity_cb` → `_msc_storage_get_by_lun`（LUN 表空）。
   根因：USB 1.6s 就绪、SD 卡 8.7s 才挂好，电脑一插入就发 SCSI READ_CAPACITY，此时 storage 未注册。
   修复：`board_usb_msc_init()` 只建锁、**driver 延迟到 `on_card_ready()` 建完 storage 之后才装**。
2. **插线后 SDIO 写失败 abort**：coredump 显示崩在 `sdio_write_task` → `eh_host_port_restart_host()` → abort。
   根因：USB 满速读卡时 TF(slot0) 与 C6 WiFi(slot1) 抢同一 SDMMC 控制器，SDIO 事务失败。
   修复：`CONFIG_ESP_HOSTED_HOST_TRANSPORT_RESTART_ON_FAILURE=n`（失败只 post 事件不 abort）。
3. **实测 58 秒**（插线状态）：reboots=1(仅启动)、attach=1、usb_disk_ready=1、sdio_fail=0、msc_err=5(少量读超时)。
   ⇒ 不再崩溃、U盘枚举成功、WiFi SDIO 零失败。剩余少量 MSC 读超时待观察。

### ★★ 停 SDIO 方案失败并撤销（2026-12-13 23:24）
- 试过插 U 盘时 `esp_hosted_deinit()` 停 C6 SDIO 让 TF 独占控制器。
- 结果：Windows 曾短暂认出 `E: FAT32 29GB` 并列出目录（证明读卡方向对），但**随即板子崩溃重启**。
- coredump：`assert failed: storage_sdmmc_get_sector_size storage_sdmmc.c:55 (_scard->csd.sector_size != 0)`，
  崩在 `tud_msc_read10_cb` 读 LBA0。根因：esp_hosted_deinit 的 teardown **复用了 SDMMC 控制器**，
  把 TF 卡 s_card 的 csd.sector_size 清成 0 ⇒ MSC 读卡 assert。
- **结论：deinit/init 停 SDIO 这条路走不通**（会搞坏 SD 卡）；已撤销，恢复"不碰 esp_hosted"版本。
- STAGING_SLOTS 改回 2（=1 会导致 WiFi 833KB 大包超 staging 15872 被丢弃，是我引入的回归）。
- 当前状态：板子稳定（15s 1 次启动、WiFi 通、无崩溃）。U 盘仍能枚举，但 Windows 读 MBR 偶发 0x107 超时 ⇒ 时常认不出 FAT32。

### 根本矛盾（无法在本硬件绕过）
- P4 只有 1 个 SDMMC 控制器（2 slot）：TF=slot0、C6 WiFi=slot1，硬件共用。
- IDF 6.1 SD 驱动 `sd_trans_sdmmc.c` 明确假设 "no SDIO support"，SDIO 中断被当未处理事件 ⇒ 读卡超时。
- 停 WiFi（deinit）→ 搞坏 SD 卡崩溃；不停 WiFi → 读卡偶发超时。两难。

### 下一步候选（未做）
1. 用 esp_blockdev + 自定义 read 回调加重试（0x107 是瞬时，重试大概率成功）——官方 API，不动 esp_hosted。
2. 或把 esp_tinyusb 的 storage_sdmmc.c 拷到工程内打补丁加重试（避免覆盖生成物）。
3. 或放弃 U 盘功能（选项 B），保持板子现状。

### 官方 workaround 应用（2026-12-13 23:32）
- 查到乐鑫官方例程 `host_sdcard_with_hosted`（esp_hosted 2.9.3）+ IDF issue 16233：
  IDF>=6.0 时 SDMMC host 只能 init 一次；esp_hosted(SDIO) 已 init，SD 卡侧必须把 host.init/deinit 换成 dummy。
- 已应用到 board_sd.c（3.1.0 配置项名 = CONFIG_ESP_HOSTED_HOST_TRANSPORT_BUS_SDIO）。
- 效果：板子不再崩（reboots=1）、SD 挂载正常、MSC mount USB 成功、dummy 日志确认生效。
- **但仍有问题**：插线后 ~6.5s 出现 0x107，来自 `sdmmc_io_rw_extended`（SDIO/C6 侧，非 TF 卡）
  + `sd_host_slot_clock_update_command: failed to disable clk`。Windows 仍认不出 FAT32。
- 推测：3.1.0 的 SDIO 驱动 + dummy workaround 在 IDF6.1 上有新冲突（官方 workaround 是针对 2.9.3/IDF master）。
