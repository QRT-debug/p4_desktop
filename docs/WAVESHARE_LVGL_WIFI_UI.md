# 微雪 WiFi 界面的 LVGL 层 · 通读笔记（2026-12-12 23:4x）

## 目的
完整读懂 WlanPage 的 LVGL 层怎么处理，不是找补丁。WlanPage.hpp(148) + WlanPage.cpp(1032) 关键路径已全读。

## ★ 核心架构（hpp 第 20-23 行注释原文）
"服务回调跑在 LVGL 任务之外，只记录发生了什么；一个 LVGL timer 负责把变化应用到 UI。"

### 数据分两组，严格隔离
- **LVGL-task state**（hpp 91-103）：ui_state / ap_list / 所有 lv_obj_t* —— **只有 LVGL 任务碰**
- **Shared**（hpp 105-111）：pending_events(atomic) / scan_records(mutex) / scan_error / disconnected_ssid
  —— 回调写，LVGL timer 读

### 回调侧（wifi_service_event_cb / wifi_scan_done_cb，cpp 847-902）
**只做三件事**：加锁拷贝数据 → `pending_events.fetch_or(bit)` → 返回。
**绝不碰任何 lv_obj_t*，绝不调 lv_* API。** 这是铁律。

### UI 侧（ui_timer_cb → processPendingEvents，cpp 904/790）
每 100ms：`events = pending_events.exchange(0)` 一次性取走所有待办，
在 **LVGL 任务内** 统一处理：applyScanRecords / rebuildList / finishConnect / setUiState。

## ★ 我今晚反复踩、微雪明确规避的 6 个机制

### 1. lv_async_call：会导致对象重建的点击，推迟到下一轮（cpp 943/969）
```c
// The button is rebuilt by the scan state change; do not delete it inside its own event.
lv_async_call([](void *param){ ... setUiState / startConnect / showPasswordInput ... }, self);
```
refresh 按钮、AP 行点击全部用它。**在事件回调里直接删/重建对象 = use-after-free**，
我今晚在 on_ap_click 里直接 pw_close + 建键盘，正是这个错误。

### 2. 状态机驱动，不是散落标志（UiState: Off/Scanning/Idle/Password/Connecting）
所有 UI 变化都从 `setUiState()` 出发（cpp 308）：
- 非 Password 态 → hidePasswordInput
- Password 态 → 隐藏 list1、显示键盘；其它态显示 list
- Connecting/Scanning → 隐藏 refresh 按钮
一个中央函数管全部显隐，我今晚是到处零散 add_flag/remove_flag。

### 3. 键盘/输入框/标题页面级预创建一次（cpp 263/233/215），HIDDEN 切换
- createUi 里建一次：password_title / ta / kb（kb 绑定 ta）
- showPasswordInput 只：改标题、清 ta、加 FOCUSED、set_textarea、去掉 HIDDEN
- hidePasswordInput 只：加 HIDDEN
- destroyUi 才 lv_obj_del(page_root) 一次性全删
我今晚也做了预创建，但把弹层建在 lv_layer_top 且和确认弹层共用变量 → 错乱。

### 4. 列表用 lv_list + lv_list_add_button，信号用图片不是自绘
- 每行 1 个 `lv_list_add_button`，信号是 `lv_image_create(signal_icon(rssi))`（4 张 wifi_x.c 图）
- 状态用 `lv_spinner_create` 内联动画（cpp 26-34）
- 不用 lv_label 拼字符串，不用自绘圆点

### 5. rebuildList 保持滚动位置（cpp 399/469）
```c
const int32_t scroll_y = lv_obj_get_scroll_y(list1);
clearListRows(); ... 重建 ...
lv_obj_update_layout(list1);
lv_obj_scroll_to_y(list1, scroll_y, LV_ANIM_OFF);
```
且只在 link 状态真变化时 rebuild（cpp 838-843 用 rendered_link 比对）。

### 6. 字体全用内置 montserrat（&lv_font_montserrat_18/20/24/26）
不依赖自定义字库 → 永不方格。我们用的 settings_18/22 是自定义字库，
运行时写没收录的字（如"强/弱"）就是方格。

## 其它细节
- 键盘模式 TEXT_LOWER、密码明文可切（set_password_mode(true) + show_time 1500ms）
- 密码 < 8 字符只改标题提示，不提交（cpp 1009）
- 连接超时 CONNECT_TIMEOUT_MS=20000 在 timer 里判（cpp 830）
- 失败 profile 回滚：有旧 profile 恢复，没有就删除（cpp finishConnect）

## 一句话差异
微雪把"后台事件→UI 更新"做成**单入口、单线程、状态机驱动**；
我们把它做成**多处回调直接改 UI + 轮询标志**，于是到处是时机问题、use-after-free、卡顿。

## 未改任何代码。
