# tools/pcmon — PC 端数据采集（PC VITALS 数据源）

单文件 Python 脚本：每秒采一次本机指标 → `GET http://<PC-IP>:8765/metrics` 给 P4 桌面屏拉取。
只用本机实测过的方式，不拿假读数充数。

## 各数据流怎么来的

| JSON 字段 | 采集方式 | 本机实测 / 备注 |
|---|---|---|
| `cpu.pct` | `psutil.cpu_percent(interval=None)` | 整机平均，窗口 = 采样间隔（1s）。首次调用先 prime 0.15s |
| `cpu.temp_c` | `LibreHardwareMonitorLib.dll`（pythonnet 加载），读 CPU 传感器 `CPU Package` → `Core Max` → `Core Average` → 平均 | **需要管理员 + PawnIO 驱动**。本机未装 PawnIO 时全为 `None` ⇒ 输出 `null`、`sources.cpu_temp="none"`。ACPI `MSAcpi_ThermalZoneTemperature` 实测恒 27.9℃ 不随负载变，弃用 |
| `cpu.name/threads/cores` | winreg `ProcessorNameString` 清洗 / `psutil.cpu_count` | i5-14600K，14T（psutil 把 6P+8E 都算 physical，无 P/E 拆分） |
| `gpu.pct` | NVML `nvml.dll`：`nvmlDeviceGetUtilizationRates().gpu`；失败退 `nvidia-smi` | 本机走 `nvml`（无子进程开销），`sources.gpu="nvml"` |
| `gpu.vram_used_gb` / `vram_total_gb` | NVML `nvmlDeviceGetMemoryInfo()`（bytes ÷ 2³⁰） | 实测 used 2.1 GB；total 16311 MiB = **15.9 GiB**（驱动可见值，小于标称 16 GB） |
| `gpu.temp_c` | NVML `nvmlDeviceGetTemperature(..., 0)`；退 `nvidia-smi` | 实测 38 ℃（与 LHM GPU Core 37.6 一致） |
| `gpu.name` | NVML `nvmlDeviceGetName`，去掉 NVIDIA GeForce 前缀 | `RTX 5060 Ti`（`name_full` 保留全名） |
| `mem.*` | `psutil.virtual_memory()`，`used = total - available` | 与任务管理器「使用中」同口径：31.7 GB、当前 15.0 used / 16.7 free / 47% |
| `disks[]` | `psutil.disk_partitions(all=False)` 只留 `opts` 含 `fixed` 的卷；`psutil.disk_usage`；卷标 `GetVolumeInformationW` | 实测 C: 200.1 GB / 93%（label `Windows`）、D: 731.1 GB / 41%。GiB（2³⁰）；`pct = round(used/total*100)` |
| `host/os/uptime_s` | `socket.gethostname` / winreg `EditionID`+`platform.win32_ver` / `time.time()-psutil.boot_time()` | `DESKTOP-TF0CBO0` / `Windows 11 Pro` |
| `ts/sample_ms/sources` | 采样时间戳（unix 秒）、本轮耗时、实际数据源标记 | 稳态 `sample_ms` ≈ 15 ms |

## 运行

管理员终端（CPU 温度/驱动需要；普通权限 GPU/CPU%/内存/磁盘也能出）：

```bat
cd C:\Users\Admin\Desktop\p4_desktop\tools\pcmon
.venv\Scripts\python.exe pc_monitor.py
:: 或双击 run.bat / 或 python pc_monitor.py
```

- 首次另台机器部署：`python -m venv .venv && .venv\Scripts\pip install -r requirements.txt`
- HTTP：`GET /metrics`（JSON，1Hz 刷新）、`GET /health`；监听 `0.0.0.0:8765`
- 参数：`--port 8765` `--host 0.0.0.0` `--interval 1.0` `--once`（打印一次后退出）`--no-http` `--quiet`
- 板子要访问需放行防火墙（管理员一次）：
  `netsh advfirewall firewall add rule name="pcmon 8765" dir=in action=allow protocol=TCP localport=8765`
- 局域网地址脚本启动时会打印 `metrics: http://<LAN-IP>:8765/metrics`

## CPU 温度：为什么是 null，怎么补

Windows **没有免驱动的用户态 CPU 温度接口**；读 Intel DTS/MSR、RAPL 都必须过内核驱动。本机现状（2026-12-28 实查）：

- **NVIDIA App「统计数据浮窗」（Alt+Shift+R）能看到 CPU 温度/功耗** —— 那是 NVIDIA 自己装好的通道：
  `C://Program Files\NVIDIA Corporation\FrameViewSDK\bin\FrameViewKMD.sys`（NVIDIA 签名的内核驱动）+ 服务 `FvSvc`（`nvfvsdksvc_x64.exe`），对应 FrameView SDK 指标 `eCPUPkgTemp` / `eCPUPwr`（CSV 列 `CPU Package Temp(C)` / `CPU Package Power(W)`）。对我们的脚本不可直接调用：`FvSDK_x64.dll` 只导出 COM 风格入口 `fv_QueryInterface`，`FvSDK_*` 函数封装在 MSVC 静态库 `FvSDK_x64.lib` 里，没有 Python/CLI 入口。
- **LibreHardwareMonitor 0.9.6** 只用 **PawnIO** 内核驱动（旧 WinRing0 已被 Win11 拦）。本机 `PawnIo.IsInstalled = False` ⇒ CPU 温度传感器全 `None`（GPU 温度走 NVAPI 不受影响）。
- ACPI `MSAcpi_ThermalZoneTemperature` 实测恒 27.9℃ 不随负载变，弃用。

启用步骤（推荐，最省事）：
1. 从官方站点 <https://pawnio.eu> 安装 PawnIO 驱动（LHM README 指定）；
2. 以管理员重新运行 `pc_monitor.py`；
3. `cpu.temp_c` 出数，`sources.cpu_temp` 变为 `"lhm"`（预期与 NVIDIA 浮窗的 CPU 温度同一量级）。

## 文件

- `pc_monitor.py` 采集 + HTTP 服务（唯一要跑的）
- `requirements.txt`（psutil 必需；pythonnet 仅 CPU 温度用）
- `run.bat`
- `lhm/` — 本地解压的 LibreHardwareMonitor v0.9.6（**不入 git**）。换机时从 <https://github.com/LibreHardwareMonitor/LibreHardwareMonitor/releases> 下 `LibreHardwareMonitor.zip` 解压到本目录，保证存在 `lhm/LibreHardwareMonitorLib.dll`
- `.venv/` — 本地虚拟环境（**不入 git**）

## 实测样例（2026-12-28，i5-14600K / RTX 5060 Ti 16G / 32G / C200+D731）

```json
{
  "ts": 1798407309.638, "host": "DESKTOP-TF0CBO0", "os": "Windows 11 Pro", "uptime_s": 65659,
  "cpu": {"pct": 6, "temp_c": null, "name": "i5-14600K", "threads": 14, "cores": 14},
  "gpu": {"name": "RTX 5060 Ti", "name_full": "NVIDIA GeForce RTX 5060 Ti", "pct": 5, "temp_c": 38,
          "vram_used_gb": 2.1, "vram_total_gb": 15.9},
  "mem": {"pct": 47, "used_gb": 15.0, "free_gb": 16.7, "total_gb": 31.7},
  "disks": [
    {"letter": "C", "mount": "C:\\", "label": "Windows", "fs": "NTFS", "pct": 93, "used_gb": 186.6, "free_gb": 13.5, "total_gb": 200.1},
    {"letter": "D", "mount": "D:\\", "label": "", "fs": "NTFS", "pct": 41, "used_gb": 299.5, "free_gb": 431.6, "total_gb": 731.1}
  ],
  "sources": {"cpu_temp": "none", "gpu": "nvml"},
  "sample_ms": 15
}
```
