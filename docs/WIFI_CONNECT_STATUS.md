# WiFi 连接问题 · 冷静现状（2026-12-12 23:17）

## 用户的核心质疑（成立）
"例程和 WiFi 界面逻辑烂大街，为什么一直乱改" —— 今天 20+ 提交、方向反复，
且把 esp_hosted 第三方驱动挖了洞。**这是错的，停手。**

## 现象
输完 CU_zruk 密码 → UI 显示失败。串口：
```
reconfig -> CU_zruk, connecting
（之后没有 DISCONNECTED reason，没有 connect failed，没有 got ip）
```
⇒ esp_wifi_connect() 发出后，C6 没有回报认证结果。

## 关键结论：这是老问题，不是今天改坏的
1. 连接路径 `net_wifi_start()` → `esp_wifi_connect()` 今天**一行没改**。
2. `reconfig` 重连路径加于提交 81943ef（今天之前）。
3. 今天第一个提交 3b2ca34 的文档里，CU_zruk 连不上已经是待解问题。
4. 昨晚记忆同样记录："微雪能连 23 个 AP + 连上 CU_zruk；我们连不上"。
⇒ **CU_zruk 连不上今天之前就存在**。今天我只是把它周围的扫描/UI 搅乱了。

## 今天真正有害的改动（应回退，但先不写）
- `managed_components/espressif__esp_hosted/*` 的 3 处本地补丁：改厂商驱动，
  会把"崩溃"掩盖成"丢帧"，反而让连接卡住不回报。git 不跟踪，回退需手动。
- `WIFI_MAX_RETRY 5→2`：减少重试，无依据。
- LVGL 优先级改动：`use_psram` 已回退 false，但 task_priority=10/core1 仍是改的。

## 未解的根本问题（明天在干净基线上只做这一件）
**为什么 C6 上 esp_wifi_connect(CU_zruk) 不回报结果？**
- 微雪同板同路由器能连（got IP），说明 C6 硬件/路由器没问题
- 差异：微雪用完整 `esp_wifi_service` 组件（连接状态机 + selector + 事件队列），
  我们用裸 `esp_wifi_connect()`
- 下一步：整套引入微雪 esp_wifi_service，不再在裸 API 上打补丁

## ★★★ 23:19 用户点破的根本错误：版本差异（今晚所有翻车的根）
核实数据：
| | 微雪 | 我们 |
|---|---|---|
| LVGL | 9.5.0 | 9.6.0 |
| IDF | >=5.5.5（5.x 工程） | 6.1 |
| esp_hosted | 配套 5.x 的整套 | 1.4.7（为 IDF6 手工 pin） |

**我一直拿 LVGL9.5/IDF5.x 验证过的例程，逐行往 LVGL9.6/IDF6.1 搬，
且从不把版本差异当第一约束。这是今晚所有翻车的根因。**

- 微雪 lv_list/lv_keyboard 在 9.5 与 9.6 行为不同 → 照搬后键盘别扭、列表卡
- 微雪 esp_wifi_service 依赖 IDF5 组件生态 → 在 IDF6.1 上整套引入有 4 个编译阻塞
  （记忆里早写过，我却没当回事）
- hosted 1.4.7（我 pin 的）≠ 微雪那套 5.x 组件 → 同一份逻辑底层协议栈不同，连不上是必然

**正确命题（推翻我今晚所有做法）**：
不是"怎么把微雪代码搬过来"，而是"在 LVGL9.6+IDF6.1+hosted1.4.7 这套组合下
怎么把 WiFi 做对"。微雪只能参考思路，不能抄代码。

## 收敛方向（不再自作主张，待用户确认）
1. 清掉 esp_hosted 第三方补丁（git 不跟踪，手动还原 3 处）
2. 回退今晚的无依据改动（WIFI_MAX_RETRY、LVGL 优先级等）
3. 回到"能连 WiFi"的基线，问题清单只剩：扫描漏 CU_zruk
4. 在**当前版本组合**内解决，不跨版本照搬
