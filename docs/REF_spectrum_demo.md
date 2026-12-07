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
- `spectrum_lane_ofs_start` 在**检测到低声鼓点**时更新 ⇒ 插值窗口从鼓点起算
- **旋转**：`if (spectrum[spectrum_i][0] < 4) bar_rot += dir;`
  ⇒ **只有低音很静时才缓慢旋转**，有鼓点时环是"钉住"的
- `dir` 会翻转（低音计数达阈值时），所以转一会儿会反向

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
