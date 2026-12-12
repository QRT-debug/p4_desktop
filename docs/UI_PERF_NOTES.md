# UI 性能笔记 / 待办（2026-12-13）

## 当前实测（真机 1024x600）
- 设置页/WLAN 滚动：render ~22ms/帧, 45~50fps（关日志刷屏后）
- 局部刷新：7~10ms
- 静态：IDLE，5ms 一帧
- 结论：22ms 是 P4 **纯软件渲染(LV_USE_DRAW_SW, 无ASM)** 重绘 ~1024x520 的极限(~24Mpixel/s)

## 已做的性能相关改动
1. 两层滚动：root 固定、只内层 list/ap_box 滚（顶栏不跟着重绘）→ 缩小重绘范围
2. 关 touchprobe / cpustat 日志任务（手指滚动时坐标日志刷屏 115200 串口 → 界面顿）
3. 隐藏滚动条（LV_SCROLLBAR_MODE_OFF）：仅消除视觉遮挡，不减绘制

## ★ 后续待办：开 PPA（硬件2D加速）
- 预期收益 20~30%（22ms → 约15ms → 接近 60fps），非翻倍
- 三坑（已踩过）：
  1. `CONFIG_LV_DRAW_BUF_ALIGN` 要设 **128**（当前 4）
  2. `FAST_MEM_USE_IRAM` 与 PPA 冲突（要关）
  3. `esp_lv_decoder` 需 `#include "driver/ppa.h"`
- 开关：`CONFIG_LV_USE_DRAW_PPA=y`（在 sdkconfig.defaults 里加，改完删 sdkconfig 重生成）
- 改完必须实测 render ms 是否真降；不达标就回退（PPA 也可能更慢）

## 其他可选（若 PPA 不行）
- 减少滚动时绘制复杂度：滑条/圆角抗锯齿/边框
- 把 4 条信号格合成 1 个 canvas（减对象，WLAN 24 行）
- 滚动时降采样/跳帧（改观感，不推荐）

## 已知现象：播放歌曲时在 WiFi 页偶尔卡一下（2026-12-13 记录，未修）
- 现象：播歌时进 WiFi 页，歌声偶尔顿一下；用户判断"配网后基本不再开 WiFi 页，先不修"。
- 分析（未实测确认）：
  - 双核分配正常：音频 mixer/wavplay 在 **Core 0**(prio 20/4)，LVGL 在 **Core 1**(prio 6) ⇒ **已分核，不是 CPU 抢占**。
  - 指向 **SDMMC 同 host 争用**：TF 卡读(wavplay) 与 C6 SDIO 扫描共用同一 SDMMC 控制器，扫描时 SDIO 占 host → SD 卡读排队 → 音频断流。
- 若日后要修（按优先级）：
  1. 播放时降低 WiFi 页扫描频率（少占 SDMMC host）
  2. 音频加大预读缓冲（容忍 SD 读短暂排队）
  3. 先做一个区分实验：播歌时"只静态进 WiFi 页不滚动"vs"滚设置页(无扫描)"，看哪种卡，确认是扫描还是渲染。
