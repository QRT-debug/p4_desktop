# 原理图（7B 整机）

放这里的是 **Waveshare ESP32-P4-WIFI6-Touch-LCD-7B** 的原理图（PDF 或截图都行）。

用途：查**引脚归属**这类"板上真值"，尤其这两件事：

1. **TF 卡座的 CD（插卡检测，第 9 脚）接到哪个 GPIO**
   —— 现在 `components/board/board_sd.c` 里写着"CD 的 GPIO 号未确认"，
   所以只在启动时挂载一次，**不支持热插拔**。查到就能改成插拔自动挂载/卸载。
2. 音频、C6、触摸、背光的引脚复核（已经核过一遍，见 `docs/ARCHITECTURE.md` §9）。

★ 注意：`Desktop/esp32-p4-panel/ref/` 里的 `hq_tf_zoom.png` 等是**别的板**（JC1060）的，
不要拿来当 7B 的依据。
