# ARCHITECTURE — p4_desktop 分层与复用设计

> 状态：**设计已定；"只搬不改"的部分已落地**（2026-12-07 04:10，commit `897b640` / `b122614` / `512db5a`）。
> 已落地：A1 死代码退役（`components/ui` → `legacy/ui`）、A2 I2C 单所有者（`board_i2c.c`）、
> A3 音频+SD 引脚补齐、A4 诊断外移（`board_diag.c`）、A5+A6 注释与空占位块。
> **未落地**：设备注册表 `board_devices.c`、services / framework / apps 三层、任何音频代码
> —— 这些都在等 §12 拍板。
>
> 两条**实测更正**（写在这里以免再被引用错）：
> ① 死代码**不占 flash**：`components/ui` 移出前后固件都是 1,142,416 B（本来就没被链接，`--gc-sections` 早丢了）。
>    它真正的成本是**每次编译多编 317 行**。
> ② 引脚**本来就已经集中在** `board.h`，不是"散在 3 个文件"。缺的是新外设那几根，现已补。
>
> 关联：`docs/HANDOFF.md`（当前状态）· `docs/PROJECT_MAP.md`（现状架构）

---

## 1. 一句话

**不是"多个 app 抢硬件"，而是"多路数据流汇入同一个物理通道"。**
I2S 是串行单通道，物理上不可能真并发 ⇒ 架构的核心任务是**把"谁拥有硬件"和"谁发请求"分开**，
然后用**混音 / 仲裁**解决同时要出声的问题。分层只是实现这个分离的手段。

---

## 2. 三条判据（什么时候才抽象）

抽象有成本：多一层间接、多一个文件、调试时多跳一次。所以只在下面任一条成立时才加抽象层：

| 判据 | 含义 | 本工程实例 |
|---|---|---|
| **≥2 个使用者** | 同一资源会被两个以上模块用 | I2C：GT911 + ES8311 + ES7210 共用 ⇒ 必须抽总线 |
| **≥2 个实现** | 同一接口将来要换实现 | 音源：SD 文件 / HTTP 流 / Flash 内嵌 ⇒ 必须抽接口 |
| **并发/所有权冲突** | 两个模块都想初始化同一外设 | I2S、SDMMC ⇒ 必须单所有者 |

**反例（不抽象）**：背光只有一个使用者 ⇒ 就留一个函数，不要为它建"电源框架"。
摄像头、传感器现在没有 ⇒ 现在不设计它们的接口。

---

## 3. 分层与依赖规则

```
L4 视图 (view)       AiDoGUI 生成的界面 + ui_bind（视图模型胶水）
L3 应用 (apps)       时钟 / 媒体 / 设置 / 监控 —— 单前台，可后台
L2 框架 (framework)  事件总线 · app 生命周期 · 上下文注入
L1 服务 (services)   音频出/入 · 存储 · 网络时间 · 设置 · 电源  ★ 硬件唯一所有者
L0 板级 (board)      引脚 / 时钟 / 总线 / 驱动 / LVGL 适配
```

**硬规则（违反即架构失效）**

1. **只能向下依赖**：L3 不许 include L0 或 L1 的内部头文件，只 include `services/include/` 与 `framework/include/`。
2. **L0/L1 不许 include L3/L4**：服务层不认识"时钟页""媒体页"这些概念，只发事件。
3. **应用层拿不到硬件句柄**：`fw_ctx_t` 里只有服务函数指针，没有 `i2s_chan_handle_t` / `i2c_master_bus_handle_t`。
4. **生成代码（`generated/`）永不手改**：视图层只是它的包装，一切改动回画布。

---

## 4. 目标目录结构（相对现状只做「新增 + 搬家」，不改名不推倒）

```
components/
├── board/            L0 保留原名（改名无收益，churn 大）
│   ├── include/board.h          ← 引脚**已集中在此**（2026-12-07 补齐音频 6 根 + SD 6 根）
│   ├── board_i2c.c              ← ✅ 已落地：I2C 单所有者（GPIO8/7，五类设备共用）
│   ├── board_display.c          ← 现有（待拆：显示参数 + 面板驱动）
│   ├── board_touch.c            ← ✅ 已改：只向 board_i2c 申请设备，不再自己建总线
│   ├── board_diag.c             ← ✅ 已落地：诊断（FPS/触摸探针/三色/压力方块），Kconfig 默认关
│   └── board_devices.c          ← ✅ 已落地：设备注册表 + CRITICAL/OPTIONAL 语义
│
│   —— 计划里的 bus/ + dev/ 二级目录**留到 P3**（音频落地时文件才值得分）——

├── services/         L1 ★ 新增
│   ├── include/svc_audio_out.h      音频出：唯一所有者 + 多流混音
│   ├── include/svc_audio_in.h       音频入：麦克风帧源 + AEC 参考
│   ├── include/svc_storage.h        SD / SPIFFS 统一挂载点
│   ├── include/svc_net.h            连接状态 + 时间 + HTTP 客户端
│   ├── include/svc_power.h          背光 / 屏保 / 将来休眠
│   └── include/svc_settings.h       NVS 键值（SSID、亮度、超时…）
├── framework/        L2 ★ 新增
│   ├── include/fw_event.h           发布订阅
│   ├── include/fw_app.h             app 生命周期
│   └── include/fw_ctx.h             服务句柄集合（依赖注入）
├── apps/             L3 ★ 新增：app_clock / app_media / app_settings / app_monitor
├── ui_view/          L4 ★ 新增：ui_bind.c（把事件翻成 LVGL 更新；把点击翻成 intent）
├── ui_gen/           现有（generated/ui_p4 的编译封装，不动）
├── ui_fonts/         现有：**未启用但保留**（无组件 REQUIRES ⇒ 已编译未链接，0 flash 占用）
│                     若将来要动态中文：加一行 `REQUIRES ui_fonts` 即可，代价 ≈ +670KB；见其 README
├── net/              现有 → 内容逐步迁进 services/svc_net，迁完删
└── (无 ui/)

legacy/            ★ 新增：已退役、不参与固件构建的代码（不在 components/ 下，ESP-IDF 不会编）
└── ui/               手写 4 页（2026-12-07 从 components/ 移出）
```

**`main/main.c` 的目标形态：从 265 行降到 ~60 行**，只做“初始化板级 → 初始化服务 → 注册 app → 起 framework”。
（现状：**174 行**。）

### 4.1 ★ 怎么让 main.c 永远不再"堆东西"：设备注册表（✅ 已落地）

以前 `main.c` 会膨胀，是因为**每个外设都要在这里多写 3 段**：init 调用、失败检查、任务创建。
后面还有 RS485 / CAN / 摄像头 / 传感器，照这个写法 main.c 会变成 600 行。

**而且 `ESP_ERROR_CHECK` 的语义本身是错的**：任何一项失败就整机重启。
"没插 SD 卡""触摸芯片没响应"这类**可降级**的情况，屏还能显示、串口还能看日志，比反复重启好排查。

现在 `components/board/board_devices.c` 就是这张表，**加外设 = 表里加一行，main.c 一个字符都不变**：

```c
typedef enum { DEV_CRITICAL, DEV_OPTIONAL } dev_need_t;

typedef struct {
    const char *name;
    esp_err_t (*init)(void);
    dev_need_t need;
    bool       ok;
} board_dev_t;

static board_dev_t s_devs[] = {                            /* 顺序 = 依赖顺序 */
    { "ek79007",   board_display_init, DEV_CRITICAL, false },   /* 必须最先 */
    { "gt911",     board_touch_init,   DEV_OPTIONAL, false },   /* 触摸坏了屏还能看 */
    { "lvgl",      board_lvgl_start,   DEV_CRITICAL, false },
    { "backlight", board_backlight_on, DEV_OPTIONAL, false },
    /* 将来：es8311 / es7210 / sdcard / rs485 / twai / csi —— 只在这里加一行 */
};

esp_err_t board_init_all(void);      /* 遍历表；逐项打印耗时；返回第一个关键错误 */
bool      board_device_ok(const char *name);   /* 界面可据此提示"触摸不可用" */
```

**判据（别乱标 CRITICAL）**：
- `CRITICAL` = 没了它继续跑**没有意义**（无显示/无 LVGL ⇒ 就没有"桌面屏"这个产品形态）
- `OPTIONAL` = 缺了**降级仍可用**。
  反例说明：背光失败时屏是黑的，但系统活着、串口能看出原因 ——
  这比"反复重启且看不到原因"更利于排查，所以它也是 OPTIONAL。

**已实测**（2026-12-07）：临时往表里插一个必定失败的 `simfail`（OPTIONAL），
启动日志为 `simfail FAIL (ESP_ERR_NOT_FOUND) —— 可选设备，降级继续启动`、
`board init done: 4 ok, 1 failed`，随后 `aidogui_init done` + `alive` 正常
⇒ 可选设备失败**确实不会阻塞启动**。CRITICAL 分支（失败→3 秒后重启）尚未实测。

`board_init_all()` 内做三件事：逐项 init、按 `need` 决定是否致命、把结果发布成一条 `board/dev_ready` 事件。
**`main.c` 只有一行 `board_init_all()`。**

**这条比分层更重要**：分层解决"谁调谁"，注册表解决"加东西时改哪里"。
260 行的 `main.c` 里已经有一半是"每个设备三行样板"，就是这个问题的前身。

---

## 5. 资源所有权表（这张表就是架构本身）

| 硬件资源 | 唯一所有者 | 上层拿到什么 | 为什么必须唯一 |
|---|---|---|---|
| MIPI DSI + 面板 + LVGL | `board` | 只有 `board_lvgl_lock/unlock()` | LVGL 非线程安全；已由 adapter 管 |
| **I2C1**（GT911 + ES8311 + ES7210 + 外部 PH2.0） | `board_i2c` | `i2c_master_bus_handle_t`（只读，可 add_device） | 总线只能 init 一次，多设备共享 |
| **I2S0**（TX+RX 共用 MCLK/SCLK/LRCK） | `svc_audio_out` / `svc_audio_in` 共用 `board_audio_hw` | 只有"流"接口，没有 chan 句柄 | 板上只有一条 I2S0 总线（§9.1-5），谁 init 谁独占 |
| PA 使能（GPIO53） | `svc_audio_out` | 自动：开流时拉高、关流延时拉低 | 防上电"啪"声；避免两处抢 GPIO |
| SDMMC（TF 卡） | `svc_storage` | 挂载点字符串 `/sdcard` | 挂载两次直接失败 |
| SDIO（C6 WiFi） | IDF `esp_hosted` | 标准 `esp_wifi_*` API | 已被 esp_hosted 独占 |
| LEDC 背光 | `svc_power` | `power_set_brightness(0..100)` | 与屏保/休眠联动 |
| NVS | `svc_settings` | `settings_get/set` | 避免多模块各自 open nvs |

---

## 6. 五个关键接口（C，函数指针表，不引入 C++）

### 6.1 音频输出（多流混音，本设计的核心）

```c
typedef struct { uint32_t rate; uint8_t ch; uint8_t bits; } pcm_fmt_t;

typedef enum {
    AUDIO_PRIO_BACKGROUND = 0,   /* 音乐：可被 duck / preempt */
    AUDIO_PRIO_NOTIFICATION,     /* 提示音 / TTS：让别人 duck */
    AUDIO_PRIO_EXCLUSIVE,        /* 通话等：别人必须停 */
} audio_prio_t;

typedef struct audio_stream audio_stream_t;   /* 不透明句柄 */

/* 登记一路流。同一时刻可登记多路（≠ 同一时刻能放多路不同采样率） */
esp_err_t audio_out_open(const pcm_fmt_t *fmt, audio_prio_t prio,
                         const char *tag, audio_stream_t **out);
/* 向自己的流写 PCM。ringbuf 满时按 wait 策略阻塞/丢帧 */
size_t    audio_out_write(audio_stream_t *s, const void *pcm, size_t bytes, TickType_t wait);
esp_err_t audio_out_set_volume(audio_stream_t *s, uint8_t vol_0_100);
esp_err_t audio_out_close(audio_stream_t *s);
esp_err_t audio_out_set_master_volume(uint8_t vol_0_100);
```

内部实现约定（定死，否则混音必出错）：

- 一路**独立的写线程**按固定节拍（20 ms / 块）从各路 ringbuf 取样本；
- 内部统一到 **48 kHz / 16 bit / MONO**（ES8311 + NS4150B 都是单声道，硬件上就没有立体声输出）；
  不匹配的走 ASRC（或直接用 GMF 的 transformer）；
- 求和后**饱和裁剪**（不是回绕），再乘主音量；
- 某路 ringbuf 空 → 该路补静音（**不要等它**，否则一路卡住全系统）；
- 所有流关闭 → 延时 200 ms 后放 PA 并使 I2S 空闲（省电 + 防爆音）。

### 6.2 音频输入（★ 按 TDM 4 声道设计，不是立体声）

```c
typedef void (*audio_in_cb_t)(const int16_t *pcm, size_t frames, void *user);

/* ch 最多 4（ES7210 是 4 路 ADC，输出 TDM）；ch=1 时取单麦 */
esp_err_t audio_in_start(uint32_t rate, uint8_t ch, audio_in_cb_t cb, void *user);
esp_err_t audio_in_stop(void);
/* AEC 需要"正在播放的参考信号" ⇒ 由 svc_audio_out 内部提供 tap，应用不用管 */
```

**为什么要写清楚 TDM**（2026-12-07 原理图核对后发现，原设计按立体声写的，是错的）：

- ES7210 的第 11 脚是 `SDOUT1/TDMOUT`，**输出 TDM 帧**，经 R114（51R）接到 `I2S0_DSDIN`；
- 也就是说 RX 方向一帧里有 **4 个 slot**（MIC1–MIC4），不是 L/R 两声道；
- 麦克风阵列/AEC 的"多麦"能力就来自这里 —— 若按立体声配置，只会读到前两个 slot。

⇒ `board_i2s.c` 的 RX 通道必须配 `slot_mode = TDM`、`slot_bit_width` 与实际一致；
  这一条写错的表现是"能录到声音但只有一路/声道错位"，很难靠听出来。

### 6.3 存储（统一挂载点，屏蔽 SD / SPIFFS 差异）

```c
esp_err_t storage_mount_all(void);
const char *storage_root_sd(void);      /* "/sdcard"，未插卡返回 NULL */
const char *storage_root_flash(void);   /* "/spiffs" */
```

### 6.4 App 生命周期（单前台）

```c
typedef struct app {
    const char *id;                                  /* "clock" */
    esp_err_t (*on_create)(struct app *self, fw_ctx_t *ctx);
    esp_err_t (*on_enter)(struct app *self);         /* 成为前台 */
    void      (*on_exit)(struct app *self);
    void      (*on_event)(struct app *self, const fw_event_t *e);
    void      (*on_tick)(struct app *self, uint32_t ms);
    void      (*on_destroy)(struct app *self);
} app_t;

esp_err_t fw_app_register(const app_t *app);
esp_err_t fw_app_switch(const char *id);   /* 内部做 on_exit/on_enter + 屏幕切换 */
```

### 6.5 事件总线（只做通知，不做请求-应答）

```c
typedef struct { const char *topic; const void *data; size_t len; } fw_event_t;
typedef void (*fw_event_cb_t)(const fw_event_t *e, void *user);

esp_err_t fw_event_subscribe(const char *topic, fw_event_cb_t cb, void *user);
esp_err_t fw_event_publish(const char *topic, const void *data, size_t len);
```

**取舍（明确说明）**：C 里做请求-应答需要序列化 + 回调 + 超时，收益低。所以**"要返回值的事直接函数调用，只有"状态变了"才发事件**。
事件 payload 只放**小结构（≤64 B）或已拷贝的数据**，不传栈上指针。

---

## 7. 并发与仲裁模型（回答"同时要出声怎么办"）

| 场景 | 策略 | 具体做法 |
|---|---|---|
| 音乐 + 提示音 | **mix + duck** | 提示音来时把 BACKGROUND 流音量降到 30%，结束恢复；解码不停 |
| 音乐 + TTS | mix（TTS 优先） | 同上，duck 到 20% |
| 录音（AEC） + 播放 | **必须同时** | 单 I2S 全双工天然满足；AEC 参考信号由 audio_out 内部 tap 提供 |
| 将来通话（BT HFP / 网络电话） | **preempt** | EXCLUSIVE 流打开时暂停所有 BACKGROUND（不是静音，是暂停解码） |
| 采样率不同（44.1k + 48k） | **ASRC 统一到 48k** | 用 GMF transformer 或 esp_asrc，别自己写线性插值 |
| 两路都想 EXCLUSIVE | 第二个 `open()` 返回 `ESP_ERR_INVALID_STATE` | 由调用方决定降级 |

**不要做的事**：不要给每个流各开一个 I2S 通道（板上只有一条 I2S0，§9）；不要用"先到先得"的 mutex 抢 I2S（会导致延迟抖动）。

---

## 8. 音频栈选型（三选一，我给推荐）

| 方案 | 组成 | 工作量 | 主要风险 | 适用 |
|---|---|---|---|---|
| **A 全 GMF** | `esp_player` + `esp_audio_render` + `esp_capture` + `esp_asrc` | 小（拼装） | 组件重、版本演进快；需核实 flash/PSRAM 占用 | 要"混音 + 录音 + 视频"全都要 |
| **B 轻量**（推荐起步） | `esp_audio_simple_player` + `esp_codec_dev` + 自写混音（§6.1） | 中 | 混音/ASRC 自己写要仔细 | 你举的 SD + HTTP 两个例子，它一个组件就覆盖 |
| C 自建 | 自写解封装/解码/重采样/混音 | 大 | 解码器兼容性、重采样精度坑多 | 不推荐 |

**推荐：B → A 演进**。

理由（都是可核的官方事实）：

- `esp_audio_simple_player` v1.1.0 明确支持 **HTTP / 本地文件 / Flash 内嵌** 三种 IO stream，
  解码 AAC/MP3/FLAC/WAV/M4A/OPUS/TS，内置**位深/声道/采样率转换**，并把 PCM 通过**回调交给用户层**
  —— 正好接在 `svc_audio_out` 的上游（它就是"多路音源"里的每一路）。
- 也就是说：**"SD 播"和"WiFi 播"共用同一个播放器 + 同一个 audio_out**，你要的复用不需要新建框架。
- 等真要"背景音乐 + 通知音混音"或"麦克风 AEC 录音"，再引入 `esp_audio_render` / `esp_capture`
  （官方写明 P4 支持 AEC），而不是一开始就背整个 GMF。

**成本必须诚实说**：GMF 系组件会把 app 从 1.14MB 拉到数 MB 量级（解码器 + transformers），
6MB 分区目前够，但要**先量一遍再决定要不要裁 codec 列表**（`menuconfig` 可只留 MP3/WAV）。

---

## 9. 这块板的硬件事实（★ 2026-12-07 已用原理图核对，不再是推断）

来源：用户提供的 `ESP32-P4-WIFI6-Touch-LCD-7B.pdf` 原理图（**一手资料**）逐网络名核对；
辅以 Waveshare 官方 wiki 与官方仓库示例 README。

| 项 | 值 | 依据 |
|---|---|---|
| 板上 I2S 总线 | **只有一条 I2S0**（全图无 `I2S1` 网络名） | 原理图网络名 `NLI2S0*` |
| MCLK | GPIO **13** | `NLGPIO13 NLI2S0MCLK` |
| SCLK | GPIO **12** | `NLGPIO12 NLI2S0SCLK` |
| LRCK | GPIO **10** | `NLGPIO10 NLI2S0LRCK` |
| P4 → codec（数据） | GPIO **9** | `NLGPIO9 NLI2S0DSDIN` |
| codec → P4（数据） | GPIO **11** | `NLGPIO11 NLI2S0ASDOUT` |
| PA 使能 | GPIO **53**（经 R125 0R） | `NLGPIO53 NLPA0CTRL` |
| Codec | **U16 ES8311**（CE 脚选地址，CDATA/CCLK 挂 I2C） | 器件位号 |
| ADC / 回声消除 | **U17 ES7210**，4 路 ADC（MIC1–4），**输出是 TDM**（`SDOUT1/TDMOUT` 第 11 脚 → 经 R114 51R 到 I2S0_DSDIN） | 引脚表 + 网络名 |
| 功放 | **NS4150B** → PH2.0 喇叭口（2P） | 原理图 + wiki |
| TF 卡 | **SD1** 卡座，4-bit：CLK GPIO**43** / CMD GPIO**44** / D0 GPIO**39** / D1 GPIO**40** / D2 GPIO**41** / D3 GPIO**42** | 卡座引脚 + GPIO 43/44/39–42 网络名 |
| C6 SDIO | CLK **18** / CMD **19** / D0–D3 **14–17** / CHIP_PU **54** | 与现有 esp_hosted 配置一致 |
| I2C | **单总线**：SCL GPIO**8** / SDA GPIO**7** | `GPIO8 ESP_I2C_SCL` / `GPIO7 ESP_I2C_SDA` |

### 9.1 五条核对结论（其中两条修正了我之前的说法）

1. **音频引脚与 wiki 完全一致** —— 我上一轮标"待复核"的 6 根线（13/12/10/9/11/53）在原理图上逐一验证通过。
2. **TF 卡与 C6 的 SDIO 引脚完全独立**（39–44 对 14–19/54，两组无交集）。
   ⚠️ **但"引脚独立"不等于"外设实例独立"**（2026-12-07 踩到，实测报错）：
   `SDMMC_HOST_DEFAULT()` 宏里写死 `.slot = SDMMC_HOST_SLOT_1`，
   而 esp_hosted 接 C6 用的正是 `H_SDMMC_HOST_SLOT = SDMMC_HOST_SLOT_1` ⇒ **撞在同一个 slot**：
   ```
   sdmmc_periph: SDMMC host controller already created, returning existing handle
   sd_host_sdmmc_controller_add_slot(): slot is not available
   vfs_fat_sdmmc: slot init failed (0x103)
   ```
   ⇒ TF 卡必须**显式 `host.slot = SDMMC_HOST_SLOT_0`**（P4 的 slot 0 引脚恰好就是 43/44/39–42）。
   这一条以后每加一个 SDMMC 设备都要检查：**不是引脚冲突，是 slot 号冲突**。
3. ★ **麦克风的"4 声道"是硬件能力，不是默认配置**（2026-12-07 读 BSP 源码后修正）。
   ES7210 是 4 路 ADC、`SDOUT1/TDMOUT` 支持 TDM，但**微雪 BSP 默认只跑 MONO 单麦**
   （`BSP_I2S_DUPLEX_MONO_CFG` = `I2S_SLOT_MODE_MONO`）。
   ⇒ 要 4 路阵列/AEC 必须自己把 slot_mode 配成 TDM 并调 ES7210 的通道寄存器；
     不配就是"单麦正常工作、多麦拿不到"，不会报错。
4. **I2C 一条线上挂了 5 类设备**：GT911（触摸）+ ES8311（codec）+ ES7210（ADC）+ MIPI-CSI 的 SCCB + 外部 PH2.0 I2C 口。
   ⇒ "总线单所有者 + 设备注册"在这里**不是设计偏好，是硬需求**：谁都不能自己 `i2c_new_master_bus()`。
5. **板上只有一条 I2S**，录音与播放共用同一组 MCLK/SCLK/LRCK
   ⇒ 上一轮的核心判断（"多路流汇入单通道"）成立，且**没有第二条路可选**。

### 9.2 仍未确认的两项（不影响架构，影响调试）

- **I2C 地址**：原理图只能看出 CE / AD0 / AD1 引脚存在，看不出上下拉的实际接法。
  预期 ES8311 = `0x18`、ES7210 = `0x40`，**以 `03_i2c_tools` 扫描结果为准**，不要写死猜。
- **RS485 / CAN 的 GPIO 号**：网络名 `485_RXD` / `485_TXD` 存在（UART 转 485），CAN 收发器也在图上，
  但引脚号要单独追一遍。**现在不需要**（见 §9.3 的移植优先级）。

### 9.3 驱动清单与移植优先级（对着微雪官方仓库的 18 个示例看）

官方仓库 `waveshareteam/ESP32-P4-WIFI6-Touch-LCD-7B`，`examples/esp-idf/` 下 18 个示例。
**不一次性全搬**，按下表分三档：

| 示例 | 能力 | 我们现状 | 处置 |
|---|---|---|---|
| 00_board_check / 01_template / 02_hello_world | 自检/模板 | — | **不搬**（我们已有等价物） |
| 03_i2c_tools | I2C 扫描 | 无 | **一次性用**：查 ES8311/ES7210 地址，不进产品代码 |
| 04_sdmmc | TF 卡挂载 | 无 | **P3 前搬**（音频的前置） |
| 05_wifistation | C6 WiFi | ✅ 已有，且比它干净（没引 `esp_wifi_remote`） | 不搬 |
| 06_i2s_codec | ES8311 放音 + ES7210 录音回环 | 无 | **P3 搬**，用 `esp_codec_dev` |
| 07_color_panel / 08_lvgl_display_panel / 09_lvgl_demo_v9 | 显示/触摸/LVGL | ✅ 已有自建 board 层 + LVGL 9.6 | 不搬（参数可对表） |
| 11_esp_brookesia_phone | 整套 app/桌面框架 | 无 | **不搬**——它和我们的 apps 层是同类竞品，搬进来会变成两套并行 |
| 12_usb_extend_screen | USB 扩展屏 | 无 | 暂不 |
| 13_rs485_test / 14_twai_transmit | RS485 / CAN | 无 | **以后接工业外设时**再搬，架构已留位（`dev_rs485.c` / `dev_twai.c`） |
| 15_nvs_counter / 16_freertos_tasks / 17_system_monitor | NVS/任务/监控示例 | 无 | 概念参考，不搬 |
| 18_mp4_player | SD 卡视频播放 | 无 | 以后（与音频共用 `esp_player` 路线时再上） |
| Arduino 示例（含摄像头） | CSI 摄像头 | 无 | 以后 |

**BSP 组件用不用：不用。**
`waveshare/esp32_p4_wifi6_touch_lcd_7b` 3.0.1 的能力表是 DISPLAY / TOUCH / AUDIO / SPEAKER / MIC / SDCARD，
听着很全，但它会把 `esp_lvgl_adapter` 与 LVGL 版本一起钉住，而我们已经自己接好显示与触摸并跑在 **LVGL 9.6**。
⇒ **把 BSP 当参考实现**：抄它的 `esp_codec_dev` 配置与 SD 挂载参数，不把它加进依赖（`idf_component.yml` 保持不变）。

**这条也回答了一个隐含问题**：外设驱动不会从 BSP 自动获得，得一个个搬——所以 §4.1 的设备注册表不是"过度设计"，
是**逐个搬驱动时唯一能让 main.c 不长大的办法**。

### 9.4 ★★ 参考实现：微雪 BSP 源码坐标（不引依赖，只抄参数）

**为什么不引依赖（实测，不是记忆）**：版本求解器直接给出了结论——

```
- waveshare/esp32_p4_wifi6_touch_lcd_7b (3.0.1) depends on lvgl/lvgl (~9.5.0)
- waveshare/esp32_p4_wifi6_touch_lcd_7b (3.0.2) depends on lvgl/lvgl (~9.5.0)
- project depends on lvgl/lvgl (9.6.0)          ⇒ version solving failed
```

**但它的源码是最好的参考**，而且**不需要下载**——manifest 里写死了仓库坐标：

```
仓库: https://github.com/waveshareteam/Waveshare-ESP32-components.git
路径: bsp/esp32_p4_wifi6_touch_lcd_7b
```

关键参考文件：`esp32_p4_wifi6_touch_lcd_7b.c`（707 行，
其中 `bsp_audio_init()` / `bsp_audio_codec_speaker_init()` / `bsp_audio_codec_microphone_init()` 三块是音频）

#### 抄出来的、能直接用的参数（2026-12-07 读源码）

| 项 | BSP 里的值 | 说明 |
|---|---|---|
| ES8311 地址 | `ES8311_CODEC_DEFAULT_ADDR` | **不用猜**，用这个宏（esp_codec_dev 定义） |
| ES7210 地址 | `BSP_ES7210_CODEC_ADDR` = `ES7210_CODEC_DEFAULT_ADDR` | 同上 |
| PA 使能 | `es8311_cfg.pa_pin = GPIO53`，`pa_reverted = false` | **由 codec 驱动管**，别自己拉 GPIO |
| 硬件增益 | `.hw_gain = { pa_voltage = 5.0, codec_dac_voltage = 3.3 }` | 影响音量标定；我们板是 3.3V 供电，**5.0 这个值要核实** |
| I2S 角色 | `I2S_ROLE_MASTER` + `auto_clear = true` | 全双工：`i2s_new_channel(&cfg, &tx, &rx)`，一条 I2S 两个 channel |
| slot 格式 | `I2S_STD_PHILIP_SLOT_DEFAULT_CONFIG(16bit, **MONO**)` | 不是 stereo；默认采样率 22050，可按需改 48k |
| MCLK | `use_mclk = true`，`invert_mclk/sclk = false` | — |
| codec 模式 | `ESP_CODEC_DEV_WORK_MODE_DAC`（放音）/ 麦克风用 `ESP_CODEC_DEV_TYPE_IN` | 收发是两个独立的 esp_codec_dev 句柄，共用同一个 I2S data_if |

#### ★ 一个必须记住的命名陷阱

同一个引脚，**BSP 和我们的板级表命名方向相反**，抄错了 `.dout`/`.din` 会对调（表现为"放音没声/录到噪声"）：

| GPIO | BSP 宏（站在 P4 视角） | 我们的 board.h（站在器件视角） | 填进 `i2s_std_gpio_config_t` 时 |
|---|---|---|---|
| **9** | `BSP_I2S_DOUT`（P4 **输出**） | `BOARD_I2S_DIN_GPIO`（进 codec） | 填 **`.dout`** ← 别被名字骗 |
| **11** | `BSP_I2S_DSIN`（P4 **输入**） | `BOARD_I2S_DOUT_GPIO`（出 codec） | 填 **`.din`** |
| 12 / 13 / 10 | SCLK / MCLK / LCLK | 同 | `.bclk` / `.mclk` / `.ws` |

⇒ 建议在 `board_audio.c` 里**加一行编译期注释或静态断言式注释**，写明这个对应关系。
  更稳的做法：把 board.h 的两个宏改名成 `BOARD_I2S_P4_TX_GPIO`(9) / `BOARD_I2S_P4_RX_GPIO`(11)，
  彻底消除"器件视角 vs SoC 视角"的歧义。

### 9.5 音频硬件层：**已落地并出声**（2026-12-07 05:05）

`components/board/board_audio.c` 已实现并通过硬件验证（1kHz 测试音，用户确认可闻）。
固件 1,143,760 → **1,263,264 B（+约 120 KB）**，远小于担心的"几 MB"
（GMF 解码器尚未被引用，`--gc-sections` 不会拉进来）。

#### ★★★ 第一个坑：`open` + `unmute` 不能漏（这是"日志全对却没声"的唯一原因）

```c
s_spk = esp_codec_dev_new(&dev_cfg);          /* 建句柄：只做了 I2C 配置 */
esp_codec_dev_sample_info_t fs = { .sample_rate = 48000, .channel = 1, .bits_per_sample = 16 };
esp_codec_dev_open(s_spk, &fs);               /* ★ 打开 DAC，不调这个等于没开 */
esp_codec_dev_set_out_mute(s_spk, false);     /* ★ 显式解除静音 */
esp_codec_dev_set_out_vol(s_spk, 60);
esp_codec_dev_write(s_spk, pcm, len);
```

漏掉 `open`/`unmute` 的表现极其误导人：ES8311 的 I2C 配置成功、I2S 通道 enabled、
`board.init` 报 `5 ok, 0 failed`、`esp_codec_dev_write` 也返回成功——**但喇叭全静音，日志一条异常都没有**。
（官方 `06_i2s_codec` 示例与出厂固件都是 new → open → unmute → set_vol → write 这个顺序。）

#### 时钟选择：**用 MCLK**（`sys_cfg.no_mclk = false`）

两种都实测有声音（`no_mclk = true` 走 BCLK、`false` 走 MCLK）。**选 MCLK**，理由是抗变化：

| | MCLK（选它） | BCLK（不选） |
|---|---|---|
| 参考频率 | 固定 **12.288 MHz**（256×48k，日志确认） | 随格式变：mono16 = 768 kHz / stereo = 1.536 MHz / 4ch TDM = 3.072 MHz |
| 换采样率 / 声道数 | 只改内部分频，PLL 参考不变 | 每次都要重新适应新的 BCLK，切换瞬间可能咔哒/短暂失真 |
| 引脚 | GPIO13 已接，本来空着 | — |
| 代价 | 占一个引脚 + 极小功耗 | — |

成本几乎为零、收益是"以后改格式不用重新赌时钟"，所以选 MCLK。
（"切流瞬间咔哒"是数据手册层面的推断，未实测；但既然两种都能响，选稳的那个不需要等实测。）

#### 其余踩到并已确认的点

| 项 | 结论 |
|---|---|
| `ES8311_CODEC_DEFAULT_ADDR` | 本版头文件里是 **0x30**（不是 0x18），实测 I2C 可通 |
| `audio_codec_i2c_cfg_t` | v2.0 只有 `addr / bus_handle / clock_speed_hz`，**没有 `.port`** |
| `audio_codec_i2s_cfg_t.port` | 类型是 **`uint8_t`**，别强转 `i2s_port_t`（IDF 6.1 无此类型） |
| `es8311_codec_cfg_t` | v2.0 分组：`sys_cfg / adc_cfg / dac_cfg / pa_cfg`；`codec_mode`、`invert_*` 已移除 |
| PA | `pa_cfg.pa_pin = GPIO53`、`pa_active_low = false`，由 codec 驱动管理 |
| `hw_gain` | `pa_voltage = 3.3`（用户确认；BSP 的 5.0 不适用于本板） |
| 引脚方向 | `.dout = GPIO9`（P4 输出）、`.din = GPIO11`（P4 输入）——**按 P4 视角填** |
| MCLK 引脚 | 即使 `no_mclk = true` 也照样赋值（出厂固件同样如此） |

#### 复现测音（任何改动后想再听一遍）

```
idf.py menuconfig → Component config → p4_desktop board → 开发期诊断 → 开机播放 1kHz 测试音
```
或在 `board_diag.c` 里调 `board_diag_audio_tone()` 的参数（频率/时长/音量）。
**默认关闭**，否则每次开机都会响一声。

#### 放卡上的 WAV（手动触发，不自响）

`BOARD_DIAG_WAV_TEST=y` 时：开机**不**播放，日志打一行
`WAV 已就绪：触摸屏幕任意位置播放一次（/sdcard/music/Inferno.wav）`，
**触摸屏幕任意位置**播一次（默认 10 秒，`BOARD_DIAG_WAV_SECONDS` 可调）。
想回到"开机就响"再开 `BOARD_DIAG_WAV_AUTOPLAY`（默认关）。

#### 下一步（音频继续往上走）

1. **SD 挂载已实现**（`board_sd.c`，slot 0 + 4-bit + `/sdcard`），WAV 直通试播已接好：
   `board_audio_set_fs(rate)` 按源采样率重开 codec（**不自己写重采样**，与出厂固件同思路）。
   卡上那三首是 **PCM / mono / 44100 / 16bit / data 从第 44 字节起**（实读文件头确认）。
2. `svc_audio_out`：把 `board_audio_write` 包装成"多路流 + 混音"（§6.1 的接口）。
3. 需要 mp3 / 非 44.1k 源时再引 `esp_audio_simple_player`（它的 transformer 负责转格式）。
4. `esp_audio_render` 的 `out_writer` 直接指向 `board_audio_speaker()` 的 codec 句柄。

---

## 10. 迁移路线（五阶段，每阶段都能烧、能跑、能回滚）

| 阶段 | 做什么 | 不动什么 | 验收 |
|---|---|---|---|
| **P0** | 冻结现状（打 tag）；写本文档；把 `components/ui/` 移出构建 | 全部运行代码 | 编译体积变小，界面不变，65fps |
| **P1 只搬不改** | 建 `board_pins.h`（引脚单点定义）+ `bus/board_i2c.c`（从 board_touch 里剥总线）+ `board_devices.c` 注册表；只登记已存在的 2 个设备（ek79007 / gt911）；`main.c` 只留 `board_init_all()` | UI、net 逻辑、显示参数 | 触摸坐标仍连续；界面不变；**`main.c` 行数下降 ≥40%**；无新增警告 |
| **P2 上框架** | 引入 `fw_ctx` / `fw_event` / `fw_app`；把 4 页改成 4 个 app；导航从"LVGL 点击"变成"intent → `fw_app_switch`" | 生成的界面本身 | 4 页能切；事件订阅生效；`main.c` ≤ 80 行 |
| **P3 接音频（先窄后宽）** | `bus/board_i2s.c` + `dev/dev_es8311.c` + `dev/dev_es7210.c` + `svc_audio_out`（先只支持 1 路流）→ 用 `esp_audio_simple_player` 放 SD 卡 MP3 | UI | 喇叭出声；音量可调；帧数不掉到 55 以下 |
| **P4 验证复用（关键一步）** | 同一播放器换 HTTP 源播网络流；再加第二路流（提示音）→ 验证混音 + duck | — | **"SD 播"与"WiFi 播"走同一条代码路径**；提示音不打断音乐 |
| **P5 麦克风** | `svc_audio_in` + `esp_capture` AEC；录音落 SD | — | 边放边录，回声被抑制 |

**为什么 P4 单独列一阶段**：你问的是"复用性"。只有当**换数据源不改播放器代码**被真实验证过，
这个架构才算成立；否则只是"分层看起来对"。

---

## 11. 明确不做的事（防止过度设计）

1. **不推倒重写**。现有 display/touch/net 是验证过的资产，只做"搬家 + 抽接口"。
2. **不引入 C++ / 面向对象框架**。单人项目 + LVGL/IDF 全是 C，vtable 足够；C++ 只增加心智与体积。
3. **不做多 app 同屏并行**。单前台 + 后台服务足够；分屏会让布局与输入路由复杂度翻倍。
4. **不自己写解码器 / 重采样**。用官方 `esp_audio_codec` / GMF。
5. **不给还没用上的外设写代码**。注册表里可以留注释行，但不写 `dev_rs485.c` 的实现、
   不定义 CAN/摄像头的接口 —— **"留位置"和"预设计"是两件事**：前者只是目录约定，后者是凭空猜接口。
6. **不把 LVGL 包进"UI 抽象层"**。LVGL 就是视图层本体，再包一层只会让 bug 更难查。
7. **不为"将来的多任务"提前上 RTOS 抽象**。FreeRTOS 原语直接用。

---

## 12. 待拍板（这四条决定后续所有代码）

1. **音频栈**：B 轻量起步（推荐）/ A 全 GMF / C 自建。
2. **是否接受"单前台"**：即任何时刻只有一个 app 占屏；后台能力（播放/联网/录音）由服务层提供。
3. **视图层是否保持"生成代码唯一"**：我建议保留 AiDoGUI 生成，但所有业务数据经 `ui_bind` 单向流入，
   界面上不写业务逻辑（现在 `main.c` 里那 3 条运行期补丁就是"逻辑漏进视图"的例子）。
4. **`components/ui/` 是否立即移出构建**：我建议移出（死代码，占 flash，误导后来者）。

另有一条**不阻塞设计、但决定 P1 之后排期**的：外设优先级——
**先做音频（P3–P5），还是先补工业口（RS485 / CAN）？** 我建议先音频：它有"多路并发"这个真实场景，
能把 §6/§7 那套混音与仲裁真正验证一遍；工业口是单线程收发的活，什么时候做都不改架构。

---

## 13. 现状 → 目标 映射（给落地时对照）

| 现在 | 目标 | 动作 |
|---|---|---|
| `main/main.c` 265 行（板级 + UI + net + 探针 + 任务） | ~60 行组装 | ✅ 已降到 **167 行**（诊断外移）；剩余靠 services/framework 再降 |
| `components/board/board_touch.c` 内部 init I2C | `board_i2c.c` + touch 只申请设备 | ✅ 已完成（硬件验证：I2C1 up → GT911 found） |
| `components/board/board_display.c` | `dev/dev_ek79007.c` + `bus/board_i2s.c`(无关) | 拆显示与设备 |
| `components/net/*` | `services/svc_net.*` | 包一层，接口不变 |
| `components/ui/`（死代码） | `legacy/ui`（不参与构建） | ✅ 已完成 |
| `generated/ui_p4/` | 保留 + `ui_view/ui_bind.c` | 单向数据流 |
| `aido_event_screen1.c`（空） | 转成 `intent` 发给 `fw_app_switch` | 导航入口 |
| `main.c` 里 3 条运行期补丁 | 回画布修（`ledNet`/表格高度/滚动） | 画布定稿后删补丁 |

---

## 14. ★ 崩溃现场保留（Core Dump，2026-12-07 已开启并验证）

**目的**：程序崩了之后，能知道"哪个任务、在哪一行、调用链是什么"，而不是只看到一句 `Guru Meditation` 然后猜。

### 14.1 配置（已落地）

| 项 | 值 | 说明 |
|---|---|---|
| 分区 | `coredump, data, coredump, 0x1FF0000, 0x10000` | 64 KB；`partitions.csv` 里已有 |
| 开关 | `CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH=y` | 写进 `sdkconfig.defaults` |
| 格式 | ELF（由 `ESP_COREDUMP_ENABLE` 自动 select） | 才能解出函数名/行号 |
| 校验 | `CONFIG_ESP_COREDUMP_CHECK_BOOT=y` | 启动时校验，坏了会说 |
| 前提 | 任务栈**必须在内部 RAM** | 官方限制：栈放 PSRAM 时 coredump-to-flash 不可用；本工程 `SPIRAM_ALLOW_STACK_EXTERNAL_MEMORY` 未开，满足 |

### 14.2 崩了之后怎么用

```console
idf.py coredump-info -p COM7                                            # 解出任务/寄存器/调用栈
python -m esptool --chip esp32p4 -p COM7 erase-region 0x1ff0000 0x10000  # 清掉，否则每次启动都提示有一份
```

⚠️ `idf.py coredump-erase` 在 IDF 6.1 里**不存在**（不是 Ninja target），要用上面的 esptool 直接擦。

**实测输出**（故意 `abort()` 一次，2026-12-07）：

```
Crashed task handle: 0x4ff9532c, name: 'crashtest'
Panic reason: abort() was called at PC 0x4802013f on core 0

#0 panic_abort (...) at esp_system/panic.c:509
#2 abort () at esp_libc/src/abort.c:38
#3 0x48020142 in crash_test_task (...) at .../components/board/board_diag.c:328   <= 自己的文件+行号
#5 vPortTaskWrapper at freertos/.../port.c:261
```

dump 大小 **18272 字节**（64KB 分区绰绰有余；若打开 `CAPTURE_DRAM` 需 >=128KB，那时要扩分区）。

### 14.3 配合的"复位原因"日志 + 开机自检

`main.c` 启动时做两件事：

**① 打印复位原因**，带 ★ 的才是真崩：

```
app: reset reason: PANIC 程序崩溃 ★ [4]                  <= 崩的
app: reset reason: USB 串口复位（烧录/工具抓日志）[11]     <= 烧录/工具复位，正常
```

**② 检查 flash 里是否躺着一份崩溃现场**（`esp_core_dump_image_check()` + `esp_core_dump_image_get()`）：

```
W app: ★ 上次崩溃的现场还在 flash：19136 字节 @0x1ff0000
W app:   查看： idf.py coredump-info -p COM7
W app:   清掉： python -m esptool --chip esp32p4 -p COM7 erase-region 0x1ff0000 0x10000
```

没有 dump 时这三行**不出现**（实测两种状态都验过）。
⇒ 以后不用记命令：**崩过就会自己喊出来**。

⚠️ `main` 需要 `PRIV_REQUIRES ... espcoredump`，否则 `esp_core_dump.h` 找不到。

### 14.4 故意崩一次的验证开关

`CONFIG_BOARD_DIAG_CRASH_TEST=y` => 开机 8 秒后 `abort()`。
**只崩一次**：下次启动看到复位原因是 PANIC 就跳过，不会进死循环。验证完务必关掉。
