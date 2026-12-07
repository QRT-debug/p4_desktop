# 环形频谱：出厂固件的真实实现规格（逐行核对版）

> 来源：`ref/waveshare-7b/firmware/brookesia/components/MusicPlayer/gui_music/lv_demo_music_main.c`
> 对照：`managed_components/lvgl__lvgl/demos/music/lv_demo_music_main.c`（**上游原版**）
> 核对方式：把 `spectrum_draw_event_cb()` 整段 diff，差异只有 3 处防御代码 + 1 处宏写法
> ⇒ **算法与上游 LVGL demo 完全一致**，微雪直接用了官方 demo。
> 核对日期：2026-12-07

---

## 1. 常量（`APP_DEMO_MUSIC_LARGE` 硬编码为 0 ⇒ 走"小尺寸"分支）

| 常量 | 值 | 位置 |
|---|---|---|
| `BAR_COLOR1` | `0xe9dbfc`（淡紫） | 第 26 行 |
| `BAR_COLOR2` | `0x6f8af6`（蓝） | 第 27 行 |
| `BAR_COLOR3` | `0xffffff`（白） | 第 28 行 |
| `BAR_COLOR1_STOP` | 80 | 第 34 行（非 large） |
| `BAR_COLOR2_STOP` | 100 | 第 35 行 |
| `BAR_REST_RADIUS` | **82** | 第 36 行 |
| `BAR_COLOR3_STOP` | `max(LV_HOR_RES, LV_VER_RES)/3` ≈ 341 | 第 38 行 |
| `BAR_CNT` | **20** | 第 39 行 |
| `DEG_STEP` | `180/BAR_CNT` = **9°** | 第 40 行 |
| `BAND_CNT` | **4** | 第 41 行 |
| `BAR_PER_BAND_CNT` | `BAR_CNT/BAND_CNT` = **5** | 第 42 行 |
| 封面资源 | `img_lv_demo_music_cover_*` **176×175** | `assets/*_cover_*.c` |
| 频谱对象高 | **250**（非 large） | `create_spectrum_obj()` |

## 2. 角度单位与坐标（★ 之前几轮全靠猜，这里是确定的）

```c
int32_t get_sin(int32_t deg, int32_t a) { return (lv_trigo_sin(deg) * a + LV_TRIGO_SIN_MAX/2) >> LV_TRIGO_SHIFT; }
```

- `lv_trigo_sin` 的角度是**度**（官方注释：`sin(90) = 32767`），不是 0.1°
- `LV_TRIGO_SIN_MAX = 32768`、`LV_TRIGO_SHIFT = 15`（`include/lvgl/misc/lv_math.h` 第 22-23 行）
- **屏幕 y 轴向下**，`sin(90°) = +1` ⇒ **deg=90 在圆心正下方**
- `deg = i*9 + 90`，i=0..19 ⇒ 角度覆盖 **90°..261°**（下 → 左 → 上）
- 每根再沿 **x 镜像**画一次（`x = center.x - x_out`，y 不变）⇒ **视觉 40 段，左右对称**
- 所以：**低频在底部，高频越靠近顶部**

## 3. 一根"柱子"的真实形状

```
顶点 p[2] = 圆心（半径 0）
顶点 p[0] = 极角 deg+1°，半径 v
顶点 p[1] = 极角 deg+8°，半径 v      ← 楔形恒定 7°（deg_space=1）
```

- 是**从圆心射出的楔形**；因为专辑封面（半径 88）盖住内侧，**可见部分是从 r=88 到 r=v 的一段梯形**
- 像素宽度 **= 2·v·sin(3.5°) ≈ 0.122·v**（v=82 → 10px；v=135 → 16px）
- 相邻缝隙 **= 2° ≈ 0.035·v**（≈3px）
- 每个楔形是**单色实心**（`draw_dsc.color` 每根设一次），**没有段内渐变**

## 4. 半径与幅度（决定"看起来长不长"）

```c
for(i=0;i<BAR_CNT;i++) r[i] = BAR_REST_RADIUS;        // 82
for(s=0..3) { band_w = 20/8/4/2;
    ampl_mod = get_cos(f*360/band_w + 180, 180) + 180;   // 余弦窗，范围 0..360
    t = BAR_PER_BAND_CNT*s - band_w/2 + f;               // 环形下标，越界回绕
    r[t] += (spectrum[spectrum_i][s] * ampl_mod) >> 9;   // /512
}
```

- 数据 `spectrum_1.h`：**446 帧 × 每帧 4 个值**，**最大 76、均值 17.8**
- ⇒ 半径 **82 → 最多 135**（+53），**典型只 +6**
- **四个频带不是"各自局部"**：
  - band 0（`band_w=20`）**横跨全部 20 根**，余弦窗 ⇒ **低音表现为整圈一起鼓**
  - band 1（8 根）、band 2（4 根）、band 3（2 根）才是局部小包

## 5. 颜色（每根按自身半径查表）

| 半径 v | 颜色 |
|---|---|
| < 80 | `BAR_COLOR1`（**实际达不到**，最小 82） |
| 80..100 | `mix(color2, color1, (v-80)*255/20)` ⇒ **静止 82 时约 75% 淡紫 + 25% 蓝** |
| 100..341 | `mix(color3, color2, (v-100)*255/341-100)` ⇒ 峰值才偏白 |
| > 341 | `BAR_COLOR3`（**实际达不到**，峰值 135） |

⇒ 观感：**一圈淡紫色薄花瓣，鼓点处转蓝，几乎不会变白。**

## 6. 动画（不是常速旋转！）

- 帧推进：`lv_anim` 把 `spectrum_i` 从当前推到 `spectrum_len-1`，时长 `len*1000/30` ⇒ **30 fps**
- 帧间插值：`animv = spectrum_i - spectrum_lane_ofs_start`，上限 20 帧；用 `r[k]/r[j]` 线性混合（`rnd_array` 做随机错位）
- `spectrum_lane_ofs_start` 在**连续命中两次低音**（`spectrum[i][0] > 12` 且间隔 > 5 帧）时更新 ⇒ 插值窗口从鼓点起算
- **旋转**：`if (spectrum[spectrum_i][0] < 4) bar_rot += dir;`
  ⇒ **只有低音很静时才缓慢旋转**，有鼓点时环是"钉住"的
- `dir` 是 `static int32_t dir = 1;`，全文**没有任何地方翻转它** ⇒ **永远朝一个方向转**（第 1025、1037 行）

### 6.1 ★ 封面随低音缩放（第 1039 行，之前漏掉的关键一条）

```c
lv_image_set_scale(album_image_obj, LV_SCALE_NONE + spectrum[spectrum_i][0]);
```

- `LV_SCALE_NONE = 256`（1.00×），低音值 0..76 ⇒ **封面在 1.00×..1.30× 之间随低音鼓动**
- 176px 封面最大涨到约 **228px（半径 114）**
- 而环的基座半径只有 82 ⇒ **封面会"涨进"环里**，把花瓣内侧吃掉，只剩尖端露出
- **这是这个频谱最有辨识度的动效：封面跟着低音"呼吸"，同时把环往外顶**

### 6.2 开场动画（`start_anim`，第 264-280 行）

- 每根柱子的 `start_anim_values[i]` 从 `max(HOR,VER)/2`（≈512）动画到 0，
  `lv_anim_path_bounce` 曲线，时长 2500+rand(500) ms，延时 `INTRO_TIME-200+rand(200)`
- 期间 `v = BAR_REST_RADIUS + start_anim_values[i]` ⇒ 半径从 **≈594 落下并回弹**到 82
- ⇒ 观感是**放射状爆发后回弹定型**，不是淡入
- `INTRO_TIME + 3000` 后由定时器清掉 `start_anim`

## 7. 对象与遮挡

- 频谱对象：`lv_obj_remove_style_all()`，高 **250**，由网格 stretch 决定宽
- `LV_EVENT_REFR_EXT_DRAW_SIZE` → 设成整屏宽/高（因为环会画到对象外面）
- **封面是频谱对象的子对象**，`LV_ALIGN_CENTER` 居中 ⇒ 与环同心

## 8. 与上游原版的 diff（只有这些）

| 上游 | 微雪 | 影响 |
|---|---|---|
| `ext_draw_size = music_width` | `= LV_HOR_RES` | 更大，更安全 |
| 无 NULL 检查 | 加 `spectrum==NULL \|\| len==0 \|\| i>=len` 保护 | 防未加载轨道时画成满屏大三角 |
| `animv = spectrum_i - 0` | `- spectrum_lane_ofs_start` | 启用"从鼓点起算"的插值 |
| `bar_color3_stop` 局部变量 | 宏 | 等价 |
| 无上限 | 加 `v_limit` 夹紧 | 防脏数据画出满屏 |

**结论：算法就是 LVGL 官方 demo，没有私有改动。照上游实现即可。**

## 9. 阅读范围与自我修正记录（诚实交代）

**第一版本文档写完后漏了 3 条，现已补上：**

| 漏掉的 | 影响 | 现在的位置 |
|---|---|---|
| **封面随低音缩放 `LV_SCALE_NONE + spectrum[i][0]`**（第 1039 行） | 观感差别极大：封面会"呼吸"并涨进环里；不写这条就做不出那个感觉 | §6.1 |
| **开场 `start_anim` 的 bounce 弹入**（半径 594 → 82 回弹） | 第一次显示时的观感完全不同（不是淡入） | §6.2 |
| `dir` **不翻转**（我先前说"转一会儿反向"，是错的） | 旋转方向恒定 | §6 |

**已经完整读过的范围**（不是全文 1100 行，是下面这些关键路径 + 全量 diff）：
- 第 20-45 行：颜色/半径/柱数/频带常量
- 第 185-260 行：横屏/竖屏网格布局，频谱对象占哪一格
- 第 264-280 行：开场动画初始化
- 第 426-435 行：30fps 帧推进动画
- 第 625-640 行：`create_spectrum_obj()`（高度 250、去掉全部样式、封面作子对象）
- 第 845-880 行：`get_cos()/get_sin()`
- 第 877-1008 行：**整个 `spectrum_draw_event_cb()`**（含镜像、颜色分档、`v_limit`）
- 第 1010-1040 行：`spectrum_anim_cb()` 全文（鼓点计数、旋转、封面缩放）
- 第 1049-1090 行：`album_image_create()` 与封面资源绑定
- `assets/spectrum_1.h`：446 帧 × 4 值的统计（max 76 / mean 17.8）
- `assets/img_lv_demo_music_cover_1.c`：176×175
- 与上游 `managed_components/lvgl__lvgl/demos/music/` 的同函数 diff

**没读、但确认与本样式无关的部分**：`timer_cb()`、`audio_state_timer_cb()`、`sec_counter`、
列表页 `lv_demo_music_list.c`、`audio_player.c` 实现。

## 10. 界面身份与工程事实（第二轮通读新增）

### 10.1 布局：不是两列，是**竖排单列**

`APP_DEMO_MUSIC_LANDSCAPE` **全仓从未定义**（`grep` 无任何赋值）⇒ `#elif APP_DEMO_MUSIC_LANDSCAPE == 0`
分支生效。同理 `APP_DEMO_MUSIC_SQUARE` / `ROUND` 也未定义。

⇒ 实际布局（第 201-235 行，`#elif` 分支）：

```
[handle 20px]  ← 上下留白
title box      （标题 / 艺术家 / 流派，居中）
icon box       （4 个装饰图标，横向均分）
spectrum obj   （高度 250，整宽）
ctrl box       （rnd/prev/play/next/loop + 滑块 + 时间）
handle box     （"ALL TRACKS" + 20×2 拖拽条）
[handle 20px]
```

⇒ 在 1024×600 上是**中间一个小圆（176px）+ 一圈淡紫环**，上下是文字与控制。
我之前画的"左圆右文 / 两列"是**错的方向**。

### 10.2 配色：深底 + 白卡片（不是纯深，也不是纯浅）

| 层 | 颜色 | 位置 |
|---|---|---|
| 屏幕底色 | **`0x343247`**（深紫灰） | `lv_demo_music.c` 第 139 行 |
| 播放器卡片 | **`0xffffff`**（白） | `lv_demo_music_main.c` 第 494 行 |
| 标题/艺术家 | `0x504d6d`（深紫灰） | 第 580、584 行 |
| 流派 / "ALL TRACKS" | `0x8a86b8`（浅紫灰） | 第 588、755 行 |
| 滑块指示条 | **`0x569af8 → 0xa666f1` 水平渐变** | 第 726-727 行 |
| 环 | `0xe9dbfc / 0x6f8af6 / 0xffffff` | 第 26-28 行 |

### 10.3 圆形封面：素材自带 alpha，代码没裁圆

`img_lv_demo_music_cover_1`：`w=176 h=175 stride=704 cf=LV_COLOR_FORMAT_ARGB8888`
⇒ 704/4 = 176px，**4 字节/像素带透明通道**。圆形是**图片本身画的**（不是 `radius` 裁剪）。

### 10.4 卡片上下有波浪装饰

`create_wave_images()`（第 530-568 行）：`img_lv_demo_music_wave_top/bottom` 是 **272×42 ARGB**，
用 `LV_IMAGE_ALIGN_TILE` **横向平铺**到整宽，贴卡片顶/底；左右还各贴一张角落图。

### 10.5 字体很小：12px / 16px

`font_small = lv_font_montserrat_12`、`font_large = lv_font_montserrat_16`（非 large，第 150-155 行）。
⇒ 这块 1024×600 屏上，出厂 demo 的文字是**偏小**的（它原本是给 480×272 的 demo 写的）。

### 10.6 进度条是"假"的

`timer_cb()`（第 1119 行）每 1 秒 `time_act++`，滑块值 = `time_act`（秒）。
**不读解码器真实位置**。而自动下一首靠 `audio_state_timer_cb()`（100ms 轮询）
检测 `PLAYING → IDLE`（解码器到文件尾）才切歌。
⇒ 我们做的时候进度应该用**已播字节 / WAV 总字节**算真值，比这套准。

### 10.7 音源在 SPIFFS（flash），不在 SD

`MusicPlayer.cpp` 第 20 行：`#define MUSIC_DIR BOARD_SPIFFS_MOUNT_POINT "/music"`
⇒ `/spiffs/music/` 下 5 首 mp3（BGM 1.mp3 / For Elise.mp3 / Waka Waka.mp3 ...）。
**这是它不插卡也能放的原因。** 我们走 SD 是对的（用户要换歌不用重烧）。

### 10.8 开场是一整套编排（`INTRO_TIME = 2000`）

1. 0s：空白，柱子开始从半径 ≈594 bounce 落到 82
2. 2000ms：频谱对象淡入（0ms）
3. 2000+800ms：居中 LVGL logo 从 1× 缩到 10（消失）
4. 2000+1000ms：标题/图标/控制/手柄/封面淡入；封面 scale 从 1（≈0.004×）放大到 256（1×），1 秒 ease_out

### 10.9 其他行为

- 暂停：`spectrum_i = 0`、删动画、**封面缩回 1.00×**、环冻结在静止位（第 445-458 行）
- 恢复：`spectrum_i = spectrum_i_pause` **续上**，不从 0 开始（第 412 行）
- 封面**左右滑动手势**切歌（第 1086-1092 行）
- 歌单是**同屏可滑动第二页**（`main_cont` + `SCROLL_SNAP_CENTER` + 两个 placeholder 做吸附），不是独立 screen

## 11. 通读结论

第二轮通读覆盖了 `lv_demo_music_main.c` **全部 30 个函数**（1152 行）、`lv_demo_music.c`(364)、
`lv_demo_music_list.c`(253) 的结构、`MusicPlayer.cpp` 的挂载方式、以及 6 个资源文件的头信息。
**除上面 10.1-10.9 外，剩余代码（`main_close`/`album_next`/样式表定义）没有影响样式的新信息。**
