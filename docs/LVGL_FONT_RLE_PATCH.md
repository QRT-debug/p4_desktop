# 播放页歌名"动态马赛克"：LVGL 压缩字体 RLE 解码多线程竞态（2026-12-26 已修并烧板）

## 现象

播放页切歌瞬间歌名完全正常，随后**一部分字变成动态马赛克**（每帧形状不一样）。
仅新加的 28px 全量歌名字体（`components/ui_player/fonts/ui_player_song_28.c`）出现；其他界面（首页、热搜、AI 榜）正常。PC 模拟器截图也正常。

## 根因（三方合起来才是完整解释）

1. **只有歌名字体是压缩格式**：`ui_player_song_28.c` 是 `.bitmap_format = 1`（`LV_FONT_FMT_TXT_COMPRESSED`，RLE）；
   其他字体都是 `0`（PLAIN）：`ui_font_cn18.c`、画布 40px 字体、`lv_font_montserrat_*`。
   压缩字形绘制时必须先经 `lv_font_fmt_txt.c` 的 `decompress()` 解成位图。
2. **板子是两线程并行渲染**：`sdkconfig` 里 `CONFIG_LV_USE_OS=2`(FreeRTOS) +
   `CONFIG_LV_DRAW_SW_DRAW_UNIT_CNT=2`（`sdkconfig.defaults:47` 写了）。`lv_draw_sw.c:107-114`
   给每个 draw unit 起了一个 `swdraw` 线程（`render_thread_cb`），两线程同时分头执行一帧内的 draw task。
3. **解压状态是全局唯一一份**：LVGL 9.6.0 的 `lv_font_fmt_txt.c`：
   ```c
   #define font_rle LV_GLOBAL_DEFAULT()->font_fmt_rle   /* 全进程一份 */
   static inline void rle_init(...)  { lv_font_fmt_rle_t * rle = &font_rle; ... }
   static inline uint8_t rle_next(void){ lv_font_fmt_rle_t * rle = &font_rle; ... }
   ```
   `decompress()` 先 `rle_init` 再逐行 `rle_next`。两个 `swdraw` 线程同时解压不同字形时，
   互相覆盖 `in / rdp / state / prev_v / count` ⇒ 解出来的字形位图变成随机块；
   竞态每帧结果不同 ⇒ 看起来是**动态**马赛克。
   **首帧/切歌瞬间正常**：那时字形少、或刚好只有一个线程在解压；之后进度条/局部刷新让整行文字持续重绘，两线程并发命中就花。
   **只有部分字花**：两个线程分别处理屏幕不同区域的任务，只有同时正在解压的字会被踩。

**为什么模拟器复现不了**：`sim/lv_conf.h` 是 `LV_USE_OS LV_OS_NONE` + `LV_DRAW_SW_DRAW_UNIT_CNT 1`，单线程串行，永远不并发。
这也是上一次"模拟器截图正常"仍漏掉这个 bug 的原因。

**上游状态**：LVGL `master` 已修（`decompress()` 里 `lv_font_fmt_rle_t rle; rle_init(&rle, ...)` 局部状态 + 传参，
另加 `in_len`/`stride` 参数）；`release/v9.6` 与本地 9.6.0 一样仍是有 bug 的写法（2026-12-26 从 raw 文件核对）。

## 修复

把 RLE 状态改为每次调用局部（按上游 master 同思路，最小移植，不引入 `in_len`/`stride` 改动）：

- `managed_components/lvgl__lvgl/src/font/fmt_txt/lv_font_fmt_txt.c`：
  `decompress()` 内 `lv_font_fmt_rle_t rle; rle_init(&rle, in, bpp);`，
  `decompress_line(&rle, ...)`、`rle_init(lv_font_fmt_rle_t * rle, ...)`、`rle_next(lv_font_fmt_rle_t * rle)` 全部显式传状态指针；
  删掉 `#define font_rle ...` 宏（`lv_global.h` 的字段保留未动）。
- ⚠ `managed_components/` 不在本仓库 git 跟踪里（IDF 组件管理器下载的），所以修复另存为补丁：
  **`patches/lvgl-9.6.0-font-rle-threadsafe.patch`**
  重新拉依赖/升级 lvgl 后如果歌名又花，在项目根执行：
  ```
  patch -p1 -d managed_components/lvgl__lvgl < patches/lvgl-9.6.0-font-rle-threadsafe.patch
  ```
  （已用 `patch --dry-run` 对原版 9.6.0 文件验证可干净应用。）
- 升级 LVGL 到含修复版本的判据：`lv_font_fmt_txt.c` 里 `decompress()` 出现局部 `lv_font_fmt_rle_t rle;` /
  `rle_init(&rle, ...)`，不再有 `&font_rle`。

**备选（未采用，仅记）**：把 `CONFIG_LV_DRAW_SW_DRAW_UNIT_CNT=1` 也能规避（单线程），但会放弃双线程软件渲染；根因修复不牺牲性能。

## 验证

- 固件构建 53.8s + 烧录 28.2s（Hash verified）；复位后 `got ip 192.168.1.15 @1.2s`、`alive, internalDMA=30 KB`、无 panic。
- 待用户实机确认：播放/切歌时歌名不再成动态马赛克（本次仅换 LVGL 解码状态，无版面/字号改动）。
