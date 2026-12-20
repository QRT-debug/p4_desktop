# 底部上划返回（手势）

来源：微雪 7B 参考仓库 `ref/waveshare-7b/firmware/brookesia/components/brookesia_core/systems/phone/`
（esp_brookesia 的 phone 例程手势模块）。本仓不引整套 brookesia，只实现"短促上划 = 返回"这一条。

## 判据（全部照 `stylesheets/1024_600/dark/gesture_data.hpp` 的数值）

| 参数 | 值 | 含义 |
|---|---|---|
| `vertical_edge` | **20 px** | 手指起点必须在屏幕底部 20px 内 |
| `direction_vertical` | **50 px** | 往上划的距离 ≥ 50px |
| 方向 | `|dx| ≤ |dy|` | 基本竖直（对应例程的 `direction_angle = 60` 判方向） |
| `duration_short_ms` | **800 ms** | 必须在 800ms 内完成（慢拖不算） |

指示条（同例程底部条）：高 10、最大宽 50% 屏宽（1024 屏 = 512）、圆角 5、底 `#1A1A1A` + 白色内条；
拖动时出现，白条按"上划距离 / 50px"长出来；松手隐藏（**没做**例程的 500ms 回弹动画）。
例程里还有"长按上划 = 最近任务"——本仓没有最近任务，没做。

## 用法

```c
#include "ui_back_gesture.h"
ui_back_gesture_attach(page_root, on_back_cb);
```

- 组件：`components/ui_back_gesture/`（只依赖 lvgl）
- 接口：
  ```c
  ui_back_gesture_handle_t *ui_back_gesture_attach(lv_obj_t *page_root, ui_back_gesture_cb_t on_back);
  void ui_back_gesture_enable(ui_back_gesture_handle_t *h, bool en);   /* 常驻屏临时开关 */
  ```
- 手势层对象建在 `lv_layer_top()` 上（设置页的 root 是 flex 容器，直接挂会被重排），
  监听 `page_root` 的 `LV_EVENT_DELETE` 一起销毁，所以页面 `lv_obj_delete` 后不会残留。
- `on_back_cb` 在 LVGL 事件回调里执行（**已持锁**）：直接调页面自己的 `page_destroy()`，不要再 `lock`。
- 已接入（**全页面**）：
  - `ui_bili_page`（热搜页）√
  - `ui_hf_page`（开源 AI 热榜页）√
  - `ui_ai_page`（国内 AI 产品榜滚动页）√
  - `ui_settings` 设置主页 + 可用网络扫描页 √
  - `player/spectrum_page.c` 频谱页 √ —— 弹一次建一次，`show(true)` 时 `enable(true)`、`show(false)` 时 `enable(false)` 后随 root 异步删除清掉。
  - `main.c` 播放页（`aidogui_ui.player.root`）√ —— 常驻屏：手势层常驻，回调里先判 `spectrum_page_visible()`（开着就关频谱），再判 `lv_screen_active()==player.root` 才回首页，所以首页上滑是空操作。
- 注意：`p4_sim_spectrum` 模拟器目标编译不过（`board_diag_player_is_playing` 在 `sim/shim/board.h` 里没有声明，**本次改动之前就这样**，未动）。
