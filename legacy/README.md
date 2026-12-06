# legacy/ — 已退役但暂不删除的代码

## 这里放什么

放**曾经在用、现在不再参与固件构建**的代码。目的是：不污染 `components/`
（ESP-IDF 会把 `components/` 下每个目录都编进固件），同时保留追溯价值。

## 现在有

| 目录 | 是什么 | 为什么退役 |
|---|---|---|
| `ui/` | 手写 4 页 UI（`ui_main.c` + 4 个 page），2026-12-06 落地 | 2026-12-07 起界面改由 **AiDoGUI 可视化画布生成**（`generated/ui_p4/` + `components/ui_gen`），`ui_start()` 已无人调用 |

## 注意

- `legacy/` **不在** `components/` 下，所以 ESP-IDF **不会**编译它。
- `sim/CMakeLists.txt` 里的 `p4_sim` 目标仍引用 `legacy/ui`（历史对照用）。
  当前开发用 `p4_sim_gen`（编译 `generated/ui_p4`）。
- 确认不再需要后可整目录删除；删之前先确认 `sim/CMakeLists.txt` 里 `p4_sim` 目标一并处理。
