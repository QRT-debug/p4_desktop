# 渲染耗时基线（实测）与 PPA 结论

> 日期：2026-12-07 · 板子：微雪 7B（P4 / 1024×600 / RGB565 / 3 fb）
> 结论一句话：**PPA 能编译能跑，但在"大量小图元"负载下是负优化（+3%），暂不作为默认。**

## 1. 测量方法（以后所有优化都按这个比）

`components/board/board_diag.c` 里的 `render_perf_cb()`：

- 挂 `LV_EVENT_RENDER_START` / `LV_EVENT_RENDER_READY`（LVGL 9 把这两个事件发给 **display**，
  用 `lv_display_add_event_cb()`，不是 screen）
- 用 `esp_timer_get_time()` 夹住"开始绘制 → flush 完成"，等于**用户能感知的那一帧墙钟时间**
- 每秒打印一次：`render: avg X ms  max Y ms  Z fps`

⚠️ **不要用 LVGL 的 perf monitor CPU%** —— 之前已证实那是自举假象。

## 2. 实测数据

| 场景 | 缓冲 | PPA | avg | fps |
|---|---|---|---|---|
| 静止首页（约 4 次/秒） | 24 KB | 关 | **0.88 ~ 0.91 ms** | 4 |
| 8 方块压力 | 24 KB | 关 | **14.75 ms** | 61 |
| 8 方块压力 | 24 KB | **开** | 15.22 ms | 61 |
| 8 方块压力 | **64 KB** | 关 | **14.75 ms**（一模一样） | 61 |
| 8 方块压力 | 64 KB | **开** | 15.20 ms | 61 |
| **全屏重绘**（100% 面积，30% 不透明） | 24 KB | 关 | **38.40 ms** | 24 |
| **全屏重绘** | 24 KB | **开** | **42.65 ms** | 23 |

**三条结论**
1. `LV_DRAW_LAYER_SIMPLE_BUF_SIZE` 24 KB → 64 KB：**零效果**（14.75 → 14.75）。它不是任务合并的杠杆。
2. PPA 在小图元下 **+3%**，在大面积半透明填充下 **+11%** —— **连它的甜区都输**。
   原因推测：RGB565 帧缓冲在 PSRAM，PPA 的读写带宽 + adapter 桥接开销把 fill 的节省吃掉了。
3. 渲染成本**主要由失效面积决定**（0.9 ms 局部 → 14.75 ms 小面积多对象 → 38.4 ms 全屏）。

⇒ **PPA 在本项目暂不启用**（配置保留，随时可复测）。

## 3. 为什么 PPA 反而慢

- 8 个方块是**小面积填充**，每个都是独立的 draw task
- PPA 每个任务都要：配置寄存器 → 提交 → 等 DMA 完成
- 任务越多，**提交开销占比越高**，把 fill 本身的节省吃掉
- PPA 的甜区是：**大面积 fill / 图像旋转缩放 / 大块 alpha 混合**

## 4. PPA 现在能不能用（答案：能，配置已就绪）

已在 `main/CMakeLists.txt` 里加了补丁：

```
CONFIG_LV_DRAW_BUF_ALIGN=128
CONFIG_LV_USE_PPA=y
```

编译会失败一次，报 `driver/ppa.h: No such file or directory`（来自 `esp_lv_decoder`）。
补丁做的是：把 `idf::esp_driver_ppa` 链进 **`lvgl_docoder_lib`**。

**两个踩过的坑**（都会误导人）：

1. 改 `espressif__esp_lv_decoder` 这个组件库没用——它只是 INTERFACE 包装，
   真正的 STATIC 库叫 **`lvgl_docoder_lib`**
2. 手工补 `include` 目录会打地鼠：`driver/ppa.h` 又 include `hal/ppa_types.h`（在 `esp_hal_ppa`）
   ⇒ 用 `idf::` 别名链接，依赖传递自动带齐

验证 PPA 真的进构建（不是"开了但空转"）：

```
grep -c "lv_draw_ppa" build/build.ninja        # 9
# src/draw/espressif/ppa/lv_draw_ppa_fill.c.obj / lv_draw_ppa_img.c.obj 都在
# CONFIG_LV_USE_PPA 1（build/config/sdkconfig.h）
```

**当前默认：`CONFIG_LV_USE_PPA` 关闭**（因为负优化）；补丁与 128 对齐保留，随时可开。

## 5. 真正该做的优化（不依赖 PPA，成本更低的顺序）

| 优先级 | 做法 | 预期收益 | 代价 |
|---|---|---|---|
| 1 | **局部失效**：环的 `ext_draw_size` 只覆盖外接矩形，不设整屏 | 重绘面积从 1024×600 降到 ~600×600（-65%） | 无 |
| 2 | **别用 `lv_image_set_scale` 做封面呼吸** | 省掉每帧一次 ARGB8888 软件图像变换（整屏最贵的一项） | 视觉略变（环收放替代） |
| 3 | **合并绘制任务**：调大 `LV_DRAW_LAYER_SIMPLE_BUF_SIZE`（现在 24 KB） | 小图元合并成大任务 —— **这时 PPA 才开始有意义** | 多占 RAM |
| 4 | 关闭图层透明度/抗锯齿（`lv_image_set_antialias(img,false)`） | 减少混合 | 边缘略糙 |
| 5 | PPA（在上面的前提下再 A/B） | 大任务下有望 20~30% | 已就绪，只改两个配置 |

## 6. 复现命令

```console
# 打开压力测试与 PPA
CONFIG_BOARD_DIAG_STRESS_BOXES=y
CONFIG_LV_USE_PPA=y
CONFIG_LV_DRAW_BUF_ALIGN=128

idf.py build && idf.py -p COM7 flash
python tools/boot_log.py COM7
# 看日志里的 "diag: render: avg ... ms ... fps"
```


## 7. 由此推出的设计约束（写界面时必须遵守）

### 7.1 局部失效是唯一有效的杠杆

| 重绘面积 | 实测/折算 | 30fps 下的 CPU 占比 |
|---|---|---|
| 全屏 1024×600 | **38.4 ms** | 不可行（38.4×30 = 1150 ms/秒） |
| 环区 ~600×600（36%） | 估算 **~14 ms** | 30fps ≈ 42% 一核；20fps ≈ 28% |
| 只刷小标签 | 0.9 ms | 可忽略 |

⇒ **环形频谱的区域尺寸直接决定 CPU 占用**。600×600 下 30fps 要吃掉近半核；
如果降到 20fps 或把环缩到 520×520，占比明显下降。

### 7.2 ★ 环所在区域必须是不透明纯色底

LVGL 按**对象矩形**失效。环如果是半透明的，每次重绘都要**先重画它背后的内容**：
- 背后是复杂界面/图片 ⇒ 每帧成本接近"全屏"（38 ms 量级）
- 背后是**不透明单色块** ⇒ 每帧成本 ≈ 填一块矩形 + 画 40 个楔形（可接受）

⇒ 设计上：**环+封面的那块区域用单一纯色底，不放渐变、不放图片、不叠别的控件**。

### 7.3 封面不要用 `lv_image_set_scale` 呼吸

那是每帧一次 ARGB8888 软件变换（在 38.4 ms 的全屏成本里，图像变换是单项最贵的）。
替代方案：环的基座半径随低音收放（视觉近似）+ 封面用 3~5 档预生成尺寸轮换。

### 7.4 帧率是可调参数，不是信仰

demo 用 30fps。如果实测 30fps 吃掉太多核，降到 **20fps** 观感几乎不变（频谱是低频信息），
CPU 直接省 1/3。


## 8. 补测：CPU 时间（PPA 的价值应该在"省 CPU"，不在"省墙钟"）

新增 `cpu_stat_task()`：用 FreeRTOS 运行时间统计（`uxTaskGetSystemState` 的
`ulRunTimeCounter` 差分）算 **`lvgl` 任务占"一整核"的百分比**。
这比墙钟更关键——PPA 是 DMA 引擎，理论上"任务等 DMA"时墙钟不变、CPU 空出来。

逻辑：`lvgl` 任务固定在一个核上，`runtime_delta / 墙钟 × 核数` = 占一整核的 %。

| 全屏负载 | 墙钟/帧 | fps | **lvgl 占一核** |
|---|---|---|---|
| PPA 关 | 37~38 ms | 25 | **91.5%** |
| PPA **开** | 42.7 ms | 23 | **95.6%** |

⇒ **PPA 把 CPU 也多用 4 个点**，不是"省 CPU 但墙钟不变"。

### 为什么会这样（三个原因，都可验证）

1. **渲染任务在等 DMA 完成**（阻塞），没有并行收益，反而多出提交/等待开销
2. **帧缓冲是 RGB565 且在 PSRAM**，PPA 的读-改-写要走 PSRAM 带宽，比 CPU 直接写更慢
3. **任务太碎**：每个对象一个 draw task，PPA 的"配置→提交→等完成"被重复几十次

### PPA 真正能赢的场景（不是我们现在的用法）

| 场景 | 为什么 |
|---|---|
| JPEG 解码 → 显示 | 大块一次性传输，DMA 全程后台跑 |
| 摄像头 YUV→RGB + 缩放 | PPA 有专门的色彩转换/缩放单元 |
| **整帧/整图**旋转镜像 | 一次调用处理整张图，不是几十个小图元 |
| 图层合成（整层一次合成） | 每层一次传输 |

⇒ 结论修正（更准确）：**PPA 不是没用，是"用错了对象"**。
我们的环是 40 个小三角形 —— 那是 CPU 的活；如果以后要做**封面大图整块缩放/旋转**，
应该绕过 LVGL、直接调 `esp_ppa_*` 做整图变换，那才是它的甜区。
