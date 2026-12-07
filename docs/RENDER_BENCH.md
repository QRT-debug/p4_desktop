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

| 场景 | 配置 | avg | max | fps |
|---|---|---|---|---|
| 静止首页（每秒重绘约 4 次） | PPA 关 | **0.88 ~ 0.91 ms** | 0.92 ms | 4 |
| 8 方块压力（60fps） | PPA 关 | **14.75 ms** | 15.22 ms | 61 |
| 8 方块压力（60fps） | PPA **开** | **15.22 ms** | 15.70 ms | 61 |

⇒ 压力下 PPA **慢了 0.47 ms（+3%）**，fps 无变化。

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
