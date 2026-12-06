# ARCHITECTURE — p4_desktop 分层与复用设计

> 状态：**设计提案，未落地**（2026-12-07）。落地前请先读 §11「明确不做的事」。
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
│   ├── include/board.h          ← 现有
│   ├── board_pins.h             ← 新增：引脚单点定义（现在散在 3 个文件里）
│   ├── board_i2c.c              ← 新增：I2C 总线单所有者（从 board_touch.c 抽出）
│   ├── board_display.c          ← 现有
│   ├── board_touch.c            ← 改：改为"向 board_i2c 申请设备"而非自己 init 总线
│   └── board_audio_hw.c         ← 新增：I2S + ES8311/ES7210 + PA 使能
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
├── ui_fonts/         现有
├── net/              现有 → 内容逐步迁进 services/svc_net，迁完删
└── ui/               现有手写 4 页 → **直接移出构建**（死代码，占 flash 且干扰理解）
```

**`main/main.c` 的目标形态：从 265 行降到 ~60 行**，只做“初始化板级 → 初始化服务 → 注册 app → 起 framework”。

---

## 5. 资源所有权表（这张表就是架构本身）

| 硬件资源 | 唯一所有者 | 上层拿到什么 | 为什么必须唯一 |
|---|---|---|---|
| MIPI DSI + 面板 + LVGL | `board` | 只有 `board_lvgl_lock/unlock()` | LVGL 非线程安全；已由 adapter 管 |
| **I2C1**（GT911 + ES8311 + ES7210 + 外部 PH2.0） | `board_i2c` | `i2c_master_bus_handle_t`（只读，可 add_device） | 总线只能 init 一次，多设备共享 |
| **I2S0**（TX+RX 共用 MCLK/SCLK/LRCK） | `svc_audio_out` / `svc_audio_in` 共用 `board_audio_hw` | 只有"流"接口，没有 chan 句柄 | P4 只有 **1 个 I2S**（见 §9），谁 init 谁独占 |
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
- 内部统一到 **48 kHz / 16 bit / 2 ch**；不匹配的走 ASRC（或直接用 GMF 的 transformer）；
- 求和后**饱和裁剪**（不是回绕），再乘主音量；
- 某路 ringbuf 空 → 该路补静音（**不要等它**，否则一路卡住全系统）；
- 所有流关闭 → 延时 200 ms 后放 PA 并使 I2S 空闲（省电 + 防爆音）。

### 6.2 音频输入

```c
typedef void (*audio_in_cb_t)(const int16_t *pcm, size_t frames, void *user);
esp_err_t audio_in_start(uint32_t rate, uint8_t ch, audio_in_cb_t cb, void *user);
esp_err_t audio_in_stop(void);
/* AEC 需要"正在播放的参考信号" ⇒ 由 svc_audio_out 内部提供 tap，应用不用管 */
```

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

**不要做的事**：不要给每个流各开一个 I2S 通道（P4 只有 1 个）；不要用"先到先得"的 mutex 抢 I2S（会导致延迟抖动）。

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

## 9. 这块板的音频硬件（一手资料，引脚待与原理图复核）

来源：Waveshare 官方 wiki「ESP32-P4-WIFI6-Touch-LCD-7B」I2S Audio Demo 段（一手资料，2026-12-07 取）。

| 项 | 值 |
|---|---|
| Codec | **ES8311**（低功耗 codec） |
| ADC / AEC | **ES7210**（回声消除 ADC，接 SMD 麦克风阵列） |
| 功放 | **NS4150B**，PH2.0 喇叭口（8Ω 2W 级） |
| I2S 外设数量 | **P4 只有 1 个 I2S** ⇒ 录音与播放**共用同一条总线、同一组时钟** |
| MCLK / SCLK / LRCK | GPIO **13 / 12 / 10** |
| P4→codec 数据（DIN） | GPIO **9** |
| codec→P4 数据（DOUT） | GPIO **11** |
| PA 使能 | GPIO **53**（高有效） |
| TF 卡 | SDIO 3.0 槽 |

**两条必须复核的（推断，未验证）**：
1. 上述引脚来自该 wiki 页；**上板前要用原理图复核**（不同批次曾改过引脚）。
2. TF 卡的 SDMMC 与 C6 的 SDIO（CMD 19 / CLK 18 / D0–D3 14–17）**不是同一组**（推断：P4 有两个 SDMMC 控制器）。
   若实际共用了某几根线，`svc_storage` 与 `svc_net` 的初始化顺序会被耦合 —— 这必须是**架构层先查清的事**，不是接线时才发现。

---

## 10. 迁移路线（五阶段，每阶段都能烧、能跑、能回滚）

| 阶段 | 做什么 | 不动什么 | 验收 |
|---|---|---|---|
| **P0** | 冻结现状（打 tag）；写本文档；把 `components/ui/` 移出构建 | 全部运行代码 | 编译体积变小，界面不变，65fps |
| **P1 只搬不改** | 抽 `board_i2c`（从 board_touch 里剥总线）；建 `board_pins.h`；`main.c` 只保留组装 | UI、net 逻辑 | 触摸坐标仍连续；编译通过；无新增警告 |
| **P2 上框架** | 引入 `fw_ctx` / `fw_event` / `fw_app`；把 4 页改成 4 个 app；导航从"LVGL 点击"变成"intent → `fw_app_switch`" | 生成的界面本身 | 4 页能切；事件订阅生效；`main.c` ≤ 80 行 |
| **P3 接音频（先窄后宽）** | `board_audio_hw` + `svc_audio_out`（先只支持 1 路流）→ 用 `esp_audio_simple_player` 放 SD 卡 MP3 | UI | 喇叭出声；音量可调；帧数不掉到 55 以下 |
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
5. **不预设计摄像头、传感器、CAN/485 的接口**（板上有 PH2.0 口，但现在没有使用者）。
6. **不把 LVGL 包进"UI 抽象层"**。LVGL 就是视图层本体，再包一层只会让 bug 更难查。
7. **不为"将来的多任务"提前上 RTOS 抽象**。FreeRTOS 原语直接用。

---

## 12. 待拍板（这四条决定后续所有代码）

1. **音频栈**：B 轻量起步（推荐）/ A 全 GMF / C 自建。
2. **是否接受"单前台"**：即任何时刻只有一个 app 占屏；后台能力（播放/联网/录音）由服务层提供。
3. **视图层是否保持"生成代码唯一"**：我建议保留 AiDoGUI 生成，但所有业务数据经 `ui_bind` 单向流入，
   界面上不写业务逻辑（现在 `main.c` 里那 3 条运行期补丁就是"逻辑漏进视图"的例子）。
4. **`components/ui/` 是否立即移出构建**：我建议移出（死代码，占 flash，误导后来者）。

---

## 13. 现状 → 目标 映射（给落地时对照）

| 现在 | 目标 | 动作 |
|---|---|---|
| `main/main.c` 265 行（板级 + UI + net + 探针 + 任务） | ~60 行组装 | 拆到 board / services / framework |
| `components/board/board_touch.c` 内部 init I2C | `board_i2c.c` + touch 只申请设备 | 抽出总线 |
| `components/net/*` | `services/svc_net.*` | 包一层，接口不变 |
| `components/ui/`（死代码） | 删除 | 移出构建 |
| `generated/ui_p4/` | 保留 + `ui_view/ui_bind.c` | 单向数据流 |
| `aido_event_screen1.c`（空） | 转成 `intent` 发给 `fw_app_switch` | 导航入口 |
| `main.c` 里 3 条运行期补丁 | 回画布修（`ledNet`/表格高度/滚动） | 画布定稿后删补丁 |
