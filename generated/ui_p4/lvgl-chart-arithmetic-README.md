# LVGL Chart 大整数坐标修复

设计器预览和 SDL 模板已应用此补丁。普通 C 工程在 LVGL 源码根目录执行 `git apply /path/to/lvgl-chart-arithmetic.patch`，然后重新编译 LVGL，以保证大整数数据的坐标计算与预览一致。补丁只提升中间运算为 int64_t，不改变数据结构和公开 API。
