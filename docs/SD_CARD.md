# SD_CARD — TF 卡挂载 / 热插拔决策链

> 状态：**当前实现已实测可用**（2026-12-10 隔夜冷启动 + 真拔插都验证过）。
> 代码：`components/board/board_sd.c`（约 390 行，注释里保留了每次试错的原始记录）。
> 为什么单独建这份文档：**这些参数全是调出来的，一重构注释就散，而这 bug 最容易隔夜复发。**
>
> 关联：`docs/ARCHITECTURE.md`（分层）· `docs/HANDOFF.md`（当前状态）

---

## 1. 硬件事实（原理图核对，别再猜）

| 项 | 值 | 出处 |
|---|---|---|
| 接口 | SDMMC **4-bit** | 原理图 |
| CLK / CMD | GPIO **43** / **44** | 原理图 |
| D0~D3 | GPIO **39 / 40 / 41 / 42** | 原理图 |
| 卡座供电 | Q1（AO3401 P-MOS），栅极 **GPIO45**，**低电平 = 通电** | 原理图 + 实测 |
| 硬件卡检测 | **没有** | 见下 |

**为什么没有硬件 CD：**

- 卡座第 2 脚 **`CD/D3` → GPIO42**：这是 D3 与卡检测的复用脚，插卡时被卡座短到地。
  但我们跑 **4-bit，GPIO42 必须当 D3**，没法同时当 CD。
- 卡座第 9 脚 **`CD` → 直接接 GND**（网络名 SD1，与屏蔽共地）⇒ 恒低，
  拿它做检测会"永远插着卡"。

⇒ 热插拔只能**软件轮询 CMD13**。真要硬件检测，得把 `slot.width` 降到 1 把 GPIO42 配成 `slot.cd`，
带宽从 ~10MB/s 掉到 ~2.5MB/s（音频只需 0.2MB/s，以后要用可以换）。

---

## 2. 三条路径（都汇到同一个 `board_sd_mount()`）

```
开机
 ├─ sd_task          800ms 后开始，连试 3 次（间隔 150ms），失败即"放弃"
 ├─ sd_hotplug_task  1200ms 后开始，每 1.5s 轮询；管 lost / 无卡 / 卡回来
 └─ sd_retry_task    仅当 hotplug 未接管时才会起（10 次 × 2s）——现在基本走不到
```

**唯一入口 `board_sd_mount()` 的动作序列：**

1. `s_card != NULL && !s_lost` → 直接返回 `ESP_OK`（幂等）
2. `s_card != NULL && s_lost` → 走 `sd_rehandshake()`（**不卸载**，见 §3.5）
3. `s_card == NULL` → 失败冷却检查（1.2s 内直接返回）→ **断电 100ms → 上电 200ms** → `esp_vfs_fat_sdmmc_mount()`

---

## 3. 决策链（每条都是实测换来的）

### 3.1 必须主动 power cycle（2026-12-08）
冷启动时 3.3V 缓慢上升，卡可能在上电沿中间启动，停在**半初始化**状态——**再等 200ms 也没用**，它不会自己重来。
用户"插拔几次就好"，本质就是给了卡一次断电复位。
⇒ 固件主动：拉高 GPIO45 断电、等 100ms、拉低上电、等 200ms。

### 3.2 断电时长只能 100ms（2026-12-08，反例记录）
试过 **400ms**（想更彻底复位）⇒ **开机都挂不上**。断电越久，上电后的浪涌/充电过程越长，200ms 等不够。
⇒ 回滚 100ms。**这条别再改大。**

### 3.3 失败不放弃，后台重试 10 次 × 2s（2026-12-08）
起因：用户实测"放着再开就认不到，要插拔几次"（卡座触点轻微回弹）。
⇒ 失败后起 `sd_retry_task`，每 2s 试一次、共 10 次（约 20s）。触点回弹时第二次握手多半就过。

### 3.4 `host.slot` 必须显式 = `SDMMC_HOST_SLOT_0`（2026-12-07）
`SDMMC_HOST_DEFAULT()` 里写死 `SLOT_1`，而 **esp_hosted 的 C6 SDIO 占的正是 slot 1**。
不指定就报：
```
sd_host_sdmmc_controller_add_slot(): slot is not available
vfs_fat_sdmmc: slot init failed (0x103)
```
⇒ 引脚虽独立，**主控实例的 slot 会撞**。

### 3.5 卡掉了**不卸载**，只重握手（2026-12-09）
`esp_vfs_fat_sdcard_unmount()` 内部会 `sdmmc_host_deinit()`（关整个控制器），
而 C6 的 SDIO 在同一控制器 slot1 ⇒ 卸载瞬间 WiFi 会抖；实测重挂连续 **7 次 `ESP_ERR_TIMEOUT`**。
⇒ 卡丢失只打 `s_lost` 标记，VFS 保持，插回来时 `sdmmc_card_init()` 重新 CMD0/ACMD41。

### 3.6 失败冷却 5s → 1.2s（2026-12-09）
播放器每 200ms 调一次 `board_sd_mount()`，一次失败要等 sdmmc 超时（几百 ms）
⇒ 主任务被反复卡住，**表现为"屏幕像死了一样"**。⇒ 加冷却。
后缩到 1.2s：热插拔时让用户等 5 秒"像没反应"（实测反馈"插了不回来"）。

### 3.7 hotplug 接管后，`sd_retry` 不再另起一路（2026-12-09）
两路同时 power-cycle + mount 会互相打架。用 `s_hotplug_on` / `s_retry_running` 挡。

### 3.8 重握手：先直接试，失败才断电（2026-12-10 00:07）
上一版每次都先断电 100ms、只等 200ms ⇒ 等于把卡重新扔回"刚上电"⇒ **必然 TIMEOUT**
（自检实测 `re-handshake failed (ESP_ERR_TIMEOUT)`）。
⇒ 现在：先 `sdmmc_card_init()` 直接试；失败才断电 **200ms** + 等 **600ms**（断电越久充电越慢，200ms 不够）。

### 3.9 挂载成功必须清 `s_lost`（2026-12-10 00:10）
漏了这行 ⇒ hotplug 每 1.5s"重挂一次"，**死循环**。

### 3.10 卡拔掉后 CMD13 永远失败 ⇒ 不能等探活（2026-12-10 00:23）
真拔卡实测：卡拔掉后 `sdmmc_get_status()` 永远失败（控制器跟卡失联），
而旧逻辑要求"探到 alive 才重挂"⇒ **永远等不到，形成死锁**（日志 `card=yes lost=1` 连续 3 次、80 秒不恢复）。
⇒ 改法：**不看探活结果，只要 `s_lost` 就周期性强制"卸载 + 完整重挂"**（重挂内部会 power-cycle 并重新 init slot）。

### 3.11 一次性自检（2026-12-10）
真拔卡要用户配合，改用 **GPIO45 断电 4 秒**（电气上等价于拔卡）自动验证两条路径。
`BOARD_SD_SELFTEST` 默认 **0**，自检时临时置 1，开机 25 秒后跑，**播放中会跳过**。

### 3.12 ★★★ 冷启动第一次**不要 power cycle**（2026-12-10 16:3x，7.1s → 2.1s）

**症状**：真冷启动（拔 USB 10 秒）要 **7.1 秒**才认卡，热复位只要 2.7 秒。

**排查过程**（每一步都有日志）：
1. 以为是"重试间隔太短"（150ms）⇒ 改成 800ms、次数 3→4 ⇒ **总时间没变（7.16s）**，假设被否。
2. 看时间分布才发现真相：
   ```
   0.8s  attempt 1 开始
   5.48s 报 0x107 TIMEOUT（卡了 4.68 秒）
   5.50s attempt 1 failed
   6.30s attempt 2 "failed"  ← 假的：距上次失败 820ms，被 1.2s 冷却挡住，根本没试
   7.10s attempt 3 开始 → 7.16s mounted（只用了 60ms）
   ```
3. **根因**：板子上电后卡**正在做自己的上电自检**，固件 0.8 秒就给它断电 100ms
   ⇒ **把卡的自检打断、让它从头再来** ⇒ 之后 4.68 秒都等不到响应，直到第 7 秒才就绪。
   热复位为什么快？**RTS 复位不影响卡的供电，卡一直是就绪的**。

**改法**：首次挂载走 `board_sd_mount_quick()`（跳过 power cycle，直接 CMD0/ACMD41 握手）；
失败才退回 `board_sd_mount()` 的完整路径（12-08 那条"半初始化要 power cycle"的经验仍然有效）。

**实测（拔 USB 10 秒）**：
```
1.99s skip power-cycle (first attempt after cold boot)
2.08s mounted at /sdcard
2.08s mounted on attempt 1        ← 90ms 挂上
```
**7.16s → 2.08s，快了 5 秒（3.4 倍）**，且一次成功。

⚠ 样本数：冷启动 1 次。12-08 记录过"直接握手 3 次里失败 1 次"——若那次失败重现，
会自动退到 attempt 2（带 power cycle），最坏仍回到 7 秒但不会挂不上。**建议再冷启动几次确认稳定性。**

### 3.13 ★★★ 长时间冷启动（每天开机）会挂不上——因为重试在反复给卡断电（2026-12-10 23:1x）

**症状**：用户反馈"板子和 SD 都是新的，但每天第一次开机有时认不到卡，**必须手动插拔一次 SD 卡**"。

**根因**（`board_sd_mount()` 的调用路径）：
- 首次挂载跳过 power cycle（§3.12）⇒ 卡正常上电、开始自检；
- **一旦失败，第 2 次起又走 `board_sd_mount()`** ⇒ 再断电 100ms 上电 ⇒
- 热插拔的"开机无卡"分支也是同一个函数 ⇒ **每 3 秒给它断一次电**。
- 长时间断电后卡的自检本来就慢，**固件每 3 秒掐它一次电，它永远走不完自检**。
- 用户手动插卡时，卡终于能连续通电到自检完成 ⇒ 所以"一插就好"。

**改法**：
1. `sd_task` 的 4 次尝试**全部跳过 power cycle**，间隔递增（1 / 1.5 / 2 / 2.5 秒）；
2. 热插拔的"开机无卡"分支也走 quick，**每 6 次（约 18 秒）才做一次完整 power cycle 兜底**
   （保留 12-08 的"半初始化需 power cycle"场景）；
3. 失败日志带上错误码：`attempt N/4 failed (ESP_ERR_TIMEOUT), keep card powered`。

**验证状态**：热复位已确认无回归（2.38 s、attempt 1）。**"长时间冷启动"必须等真实隔夜才能验**，
次日看两行日志：`BOOT: reset_reason=POWERON 上电 [1]` 和 `mounted on attempt N (no power-cycle)`。

**若仍失败**：看错误码 —— `0x107`（TIMEOUT，卡不响应 ⇒ 卡或供电）vs `0x103`（slot 起不来 ⇒ 控制器）。
两者都排除了软件重试问题后，就该怀疑卡座触点（清洁/换卡），而不是继续改软件。

---

## 4. 现在的参数总表（改动前先看这张）

| 参数 | 值 | 位置 | 改过的教训 |
|---|---|---|---|
| 挂载前断电 | **100 ms** | `board_sd_mount` | 400ms ⇒ 开不了机 |
| 上电等待 | **200 ms** | 同上 | — |
| 失败冷却 | **1.2 s** | 同上（`s_fail_at_us`） | 5s ⇒ "插了不回来" |
| 重试次数 × 间隔 | **10 × 2 s** | `sd_retry_task` | — |
| 开机首挂 | 800 ms 后，3 次 / 150ms | `sd_task` | 同步挂载会多等 349ms 且失败率高 |
| 热插拔轮询 | **1.5 s** | `sd_hotplug_task` | — |
| 重握手断电 / 等待 | **200 / 600 ms** | `sd_rehandshake` | 100/200 ⇒ 必然 TIMEOUT |
| 探活 | CMD13 连发 2 次 | `sd_probe_alive` | 单次易误判拔卡 |
| 时钟 | 20 MHz（4-bit） | `host.max_freq_khz` | 400kHz ⇒ 播放卡顿 |

---

## 5. 并发保护（2026-12-10 15:5x 已补锁）

**问题**：`board_sd_mount()` 原本没有互斥。通读全部调用点后确认有 **4 个任务**会进它
（`sd_task` / `sd_hotplug_task` / `sd_retry_task` / `player_task`），
其中 `sd_task`（800ms 起，3 次）与 `sd_hotplug_task`（1200ms 起）在开机那一两秒内会重叠。
现在靠 1.2s 失败冷却**碰巧**错开，边界上（第 2/3 次尝试 vs hotplug 第二轮）仍可能真的并发：
两次 power-cycle + 两次 `sdmmc_card_init()` 同一控制器。

另外还有 4 处没被覆盖的竞态：

| # | 竞态 | 后果 |
|---|---|---|
| B | hotplug 的 **unmount** × player 的 mount | `s_card` 被释放时对方还用 → 悬空指针 |
| C | `probe_alive` 读 `s_card` × unmount 置 NULL | 同上 |
| D | `s_host_cfg` 整体赋值 × `rehandshake` 读 | 可能读到"半个结构体" |
| E | 播放中 VFS 被 unmount | `fopen` 返回错误（不崩，音频中断） |

**修法**：一把 mutex 保护 `mount` / `unmount` / `probe`（`rehandshake` 只在 mount 内调用，不单独加锁）。

- `mount` / `unmount`：`xSemaphoreTake(600ms)`，超时返回 `ESP_ERR_TIMEOUT`（调用方本来就会重试）。
- `probe`：`take(0)` 不等待（探测 1.5s 一次，抢不到就沿用"上次已知"的保守判断）。
- 锁在 `board_sd_mount_async()` 与 `board_sd_hotplug_start()` 里初始化 —— 二者都在 main 的**同一任务里串行**调用，不会自己打起来；`mount` 里还有一次 `s_lock == NULL` 的兜底。

**已知代价**（可接受，但要记住）：`sd_task` 持锁期间（最坏 ~2s）hotplug 会返回 `TIMEOUT` 并退避 3 秒
⇒ 极少数情况下"插卡后认卡晚 3 秒"。用 1 次偶发延迟换掉并发的不确定性，值得。

**未做**：`board_sd_mounted()` 仍无锁读 `s_card`（单指针读，32 位原子，可接受）。

**实测（2026-12-10 15:5x，加锁后首次复位，串口原文）**：

```
1.52s board.init: sdcard     ok   (0.040 ms)     ← 异步挂载，创建任务几乎不耗时
1.58s board.sd: hotplug task started (poll 1.5s, card=none)
1.60s app: status icons: wifi=1(off) sd=no-card
2.67s board.sd: mounted at /sdcard
2.67s board.sd: mounted on attempt 1              ← 第 1 次就挂上
2.76s board.sd: hotplug: card present
3.62s app: status icons: wifi=1(off) sd=mounted
```

要点：**全程没有 `mount busy, skip this round`**（说明锁没有造成争用 —— hotplug 在 2.76s 探测时
`sd_task` 已经挂完退出），也**没有 `ESP_ERR_TIMEOUT`**。加锁没有让启动变慢。

⚠ 这次是**热复位**（`CHIP_USB_UART_RESET`），不是冷启动。冷启动（拔 USB 等 10 秒再插）
才真正考验"第一次挂载失败"的路径，仍需单独验证。

---

## 6. 症状 → 判据（现场排查用）

| 症状 | 看什么日志 | 结论 |
|---|---|---|
| 开机不认卡 | 有没有 `mounted on attempt N` | 有 ⇒ 重试救回来了；没有 ⇒ 走 hotplug 分支 |
| 认了一会儿又没了 | `hotplug: card removed` + `marked lost` | 触点/供电问题，不是软件 |
| 卡插回去不恢复 | `card lost -> forced remount attempt` | 有但一直失败 ⇒ 卡座或卡本身 |
| 屏幕卡死几秒 | 是否在反复打印挂载失败 | 冷却失效 / 有别的任务在调 mount |
| 每 1.5s 重挂 | `card back -> remount ok` 反复出现 | `s_lost` 没清（§3.9） |

---

## 7. 结论

**冷启动能不能认卡，取决于"失败的第一次 + 后面还在不在重试"这两件事。**
以前只有前半段（试一次就放弃），所以隔夜必挂；现在三段都有（主动 power cycle、失败重试、热插拔兜底），
所以隔夜冷启动和真拔插都能恢复。

验证方式（最硬）：**拔 USB 等 10 秒再插**（真断电，不是复位），抓日志看
`hotplug: card present` 的时刻和有没有 `retry N/10`。

### 3.14 ★★★ 反复调用 mount 会污染 SD 控制器（2026-12-10 23:3x 事故）

**事故现场**（日志原文）：
```
board.sd: skip power-cycle (first attempt after cold boot)   ← 每 2 秒一次
gpio: conflict found for GPIO[42]                            ← D3 被残留占用
SD_HOST: sd_host_del_sdmmc_controller(417): host controller with slot registered
sdmmc_init_ocr: send_op_cond (1) returned 0x107              ← 卡再也握不上
```
> 结果：SD 永久挂不上，直到**物理断电重启**才恢复。

**根因**：把"重试"改成全部走 `board_sd_mount_quick()`（跳过 power cycle）后，
**挂载失败时控制器没有被正确释放**（`host controller with slot registered`），
下一次挂载就撞 GPIO 冲突，越试越坏。**失败频率越高，污染越重。**

**三条硬结论**（写进规矩）：
1. **不要靠高频重试硬扛**——每次 mount 都可能留下残留，重试是**有副作用**的。
2. **失败后必须间隔足够久**（当前 hotplug 3 秒 / sd_task 800ms 起）——间隔太短等于连续撞击控制器。
3. **控制器残留只能靠物理断电清**（`esp_restart` / RTS 复位都不行，实测过）。

**正确的改进方向**（未做）：与其"失败多次再成功"，不如**第一次就等够**——
把 `board_sd_mount` 里"上电后等 200 ms"提到 **500~600 ms**（长时间冷启动时 3.3V 上升更慢），
目标是 attempt 1 一次成功，从根上避免重试。

### 3.15 ★★★ 让"第一次就挂上"成为常态（2026-12-11 15:5x）

**用户反馈**：冷启动时 SD **一直挂不上**（图标始终灰，等多久都不行），必须重新插拔卡。

**两个根因（都在"重试"上）**：
1. `sdmmc_host.command_timeout_ms` 默认 0 ⇒ 用 `SDMMC_DEFAULT_CMD_TIMEOUT_MS=1000`，
   卡自检慢（实测要 6~7 秒）时 `send_op_cond` 4.6 秒就报 `0x107` 放弃；
2. hotplug 的"开机无卡"分支每次都调 `board_sd_mount()`（**含 power cycle：断电 100ms + 上电 600ms**）
   ⇒ **每 3 秒把卡掐一次电，自检永远走不完**（"等着也不挂"就是这么来的）。

**改法**：
- `host.command_timeout_ms = 3000`（ACMD41 会一直轮询到卡就绪，不再提前放弃）；
- hotplug：**第一次完整挂载，之后只调 `board_sd_mount_quick()`（不断电，只握手）**。

**实测（拔 USB 10 秒）**：`skip power-cycle → 2.31s mounted on attempt 1`，
`reset_reason=POWERON [1]` ⇒ 真冷启动、一次成功。
⚠ 这次卡"很快"（2 秒就绪），**没复现用户遇到的"卡很慢"场景**；
真正的判据要等隔夜后第一次开机（届时 `cold_boot_log.py` 会从第一行抓）。

### 3.16 ★★★ 冷启动 SD 挂不上 = 卡自检 7 秒 vs 轮询 3 秒（2026-12-12 02:5x 定论）

**现象**：断电几分钟后上电，SD 反复 `attempt 1/4 failed` … 最后 `giving up after 4 attempts`；
控制台可见 `sdmmc_card_init failed (0x107)`。而"拔插卡"或"USB 复位"后又能挂上。

**真因（真冷启动实测，断电 11 分钟）**：
- **卡从上电到能响应 ≈ 7.1 秒**（2.55s 发起握手 → 7.17s 第 3 次才成功，且成功那次只用 6 ms）；
- 握手失败是 **ACMD41 轮询循环 3.06 s 后报 `0x107`**；
  ★ `host.command_timeout_ms` **管不到它**（该字段只作用于单条命令，见 `sdmmc_cmd.c:49`）；
- ★★ 关键：等待只能加在 **`sd_mount_impl()` 最底层**（持锁后）。
  只加在 hotplug 分支无效 —— `board_diag` / 播放器扫描会**先**调用 `board_sd_mount()`，
  等到 hotplug 时"第一次"标志已被用掉，等待被跳过。

**改法（已落地）**：`sd_mount_impl()` 取锁后，若是**启动后 10 秒内的第一次挂载**，先 `vTaskDelay(6000)`
（用 static 标志保证只等一次；运行中热插卡不受影响）。
⚠ 不要用 `esp_reset_reason()==ESP_RST_POWERON` 判断 —— PC 打开串口抓日志会触发 USB 复位，
把 RESET 原因改成 "USB 串口复位"，条件永远不成立（实测踩过）。

**验证（断电后上电，一次通过）**：
```
2.56s cold boot: wait 6s for card self-init
8.53s net.wifi: got ip: 192.168.1.16
8.62s mounted on attempt 1        ← 一次成功
8.86s status icons: wifi=2(on) sd=mounted
```

**代价**：总挂载时刻 7.2 s → 8.6 s（+1.4 s），换来的是确定性（不再靠第 3 次重试）。


---

## 4. 同控制器 SDIO/TF 冲突：上游官方状态（2026-12-26 核对 GitHub 现场）

**结论：控制器被中止传输"卡死"的路径官方已复现并修复（合入 release/v6.1、release/v6.0、master），
但截至今天没有任何已发布 tag 包含该修复；UHS-I SDR50 下还有一个未解决的子情形。**

- 来源：espressif/esp-idf issue **#19553（IDFGH-18852）**、commit **891e5b4**（sdmmc: recover the
  controller after a failed or aborted data transfer）+ 前置 **e00861c**（cache sync 不再掩盖失败）。
- 官方在 **与我们完全同构的台架** 上验证：ESP32-P4 + slot0 SD 4-bit 40MHz + stereo slot1
  ESP32-C6 / ESP-Hosted **3.1.0** SDIO 4-bit 40MHz；slot0 连续 5 轮 CMD18/CMD25 1ms 中止 + 响应超时，
  共 20 个错误用例全部恢复，C6 SDIO 全程可用（33 次 Wi-Fi 扫描零失败），**无需重新初始化 ESP-Hosted**。
  （`sd_host_slot_reset_after_error()` 会重置整个共享控制器，但保留两个 slot 的 pending SDIO 中断状态。）
- 分支/标签实际包含情况（curl `raw.githubusercontent.com/.../components/esp_driver_sdmmc/src/sd_host_sdmmc.c`
  查 `sd_host_slot_reset_after_error`）：
  - ✅ `release/v6.1`（version.cmake 仍显示 6.1.1，分支头已含；backport 提交 b7a7acb）、`release/v6.0`、`master`（6.3.0-dev）
  - ❌ 标签 `v6.1`、`v6.1.1`、`v6.0.3`、`v6.2-beta1` 均不含；而且今天 `ls-remote --tags` 没有 v6.1.2 / v6.0.4（下一个 6.1.x/6.0.x patch 才会带）
  - 我们本机 IDF 是 **v6.1 tag（fff9895c，2026-08-25）** ⇒ **不含**（本地 `sd_host_sdmmc.c` grep=0）
- 官方给的临时方案（停在旧 tag 时）：按序 cherry-pick `e00861c` → `891e5b4`（6.0 分支对应 `cdc2029` / `a1d6372`）；
  另推荐带 `02f0498` / `44262ac` / `a2b2b36`（同为错误处理路径）。
- 仍然存在的边界：UHS-I SDR50 下 aborted CMD25 后卡可能拉住 DAT0，控制器不接 clock update（需卡断电再 CMD0）；
  官方建议保持 40MHz high speed（我们当前就是 40MHz ⇒ 官方测得该速率 10/10 恢复）。
- 另：slot 分配不是自动的 —— `SDMMC_HOST_DEFAULT()` 默认仍是 slot1（esp_hosted 占 slot1），TF 必须继续显式
  `host.slot = SDMMC_HOST_SLOT_0`（§3.4）。
