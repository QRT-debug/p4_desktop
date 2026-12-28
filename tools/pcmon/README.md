# tools/pcmon — PC 端数据采集（PC VITALS 数据源）

单文件 Python 脚本：每秒采一次本机指标 → `GET http://<PC-IP>:8765/metrics` 给 P4 桌面屏拉取。
只用本机实测过的方式，不拿假读数充数。

## 各数据流怎么来的

| JSON 字段 | 采集方式 | 本机实测 / 备注 |
|---|---|---|
| `cpu.pct` | `psutil.cpu_percent(interval=None)` | 整机平均，窗口 = 采样间隔（1s）。首次调用先 prime 0.15s |
| `cpu.temp_c` | `LibreHardwareMonitorLib.dll`（pythonnet 加载），读 CPU 传感器 `CPU Package` → `Core Max` → `Core Average` → 平均 | **需要管理员 + PawnIO 驱动**。本机未装 PawnIO 时全为 `None` ⇒ 输出 `null`、`sources.cpu_temp="none"`。ACPI `MSAcpi_ThermalZoneTemperature` 实测恒 27.9℃ 不随负载变，弃用 |
| `cpu.name/threads/cores/p_cores/e_cores` | winreg `ProcessorNameString` 清洗 / `psutil.cpu_count` / LHM CPU 传感器名 `P-Core #n`、`E-Core #n` 计数 | i5-14600K，14T · 6P+8E（psutil 的 physical 是 14，P/E 拆分取自 LHM 传感器名；无 LHM 时 p/e=null） |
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
- 自动发现：服务启动后每 2s 向子网广播 UDP **8766** `{"pcmon":1,"port":8765}`，板端收到后自动改用广播源 IP（DHCP 换了 IP 不用改固件；只需放行 PC 出站 UDP，无需额外入站规则）。
- 防火墙已放行（2026-12-28 本机已建规则 `pcmon 8765`，Inbound/Allow/TCP 8765/Any，核验 Enabled=True）：
  `New-NetFirewallRule -DisplayName "pcmon 8765" -Direction Inbound -Action Allow -Protocol TCP -LocalPort 8765 -Profile Any`（或等效 netsh 命令）
- 局域网地址脚本启动时会打印 `metrics: http://<LAN-IP>:8765/metrics`

## CPU 温度：来源与已装驱动（2026-12-28 更新）

**已安装 PawnIO 2.2.0**（官方签名版，`PawnIO_setup.exe -install -silent`，签名 `CN=namazso.eu` 有效，设备 `ROOT\PAWNIO\0000` OK）⇒ LHM 现在能读到 CPU Package 温度：`cpu.temp_c` 出数、`sources.cpu_temp="lhm"`。

- 实测响应（本机）：空闲 36℃；跑 6 进程满载 ~50% CPU 时 76→81℃，降温后 62℃（说明是真传感器，不是假读数）。
- 原理：Windows 没有免驱动的用户态 CPU 温度接口；读 Intel DTS/MSR、RAPL 必须过内核驱动。LHM 0.9.6 用 **PawnIO**（旧 WinRing0 已被 Win11 拦）。
- NVIDIA App「统计数据浮窗」（Alt+Shift+R）也能看 CPU 温度/功耗：它自带 `C://Program Files\NVIDIA Corporation\FrameViewSDK\bin\FrameViewKMD.sys` 内核驱动 + `FvSvc` 服务（FrameView SDK 指标 `eCPUPkgTemp`/`eCPUPwr`），但 `FvSDK_x64.dll` 只导出 `fv_QueryInterface`、无 Python 入口，脚本用不上。
- ACPI `MSAcpi_ThermalZoneTemperature` 实测恒 27.9℃ 不随负载变，弃用。

换机时（可选，只为 CPU 温度）：从 <https://pawnio.eu> 下载 `PawnIO_setup.exe`（或 `https://github.com/namazso/PawnIO.Setup/releases/latest/download/PawnIO_setup.exe`），管理员运行 `PawnIO_setup.exe -install -silent`；未装时脚本自动降级 `cpu.temp_c=null`。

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
  "cpu": {"pct": 6, "temp_c": 40, "name": "i5-14600K", "threads": 14, "cores": 14, "p_cores": 6, "e_cores": 8},
  "gpu": {"name": "RTX 5060 Ti", "name_full": "NVIDIA GeForce RTX 5060 Ti", "pct": 5, "temp_c": 38,
          "vram_used_gb": 2.1, "vram_total_gb": 15.9},
  "mem": {"pct": 47, "used_gb": 15.0, "free_gb": 16.7, "total_gb": 31.7},
  "disks": [
    {"letter": "C", "mount": "C:\\", "label": "Windows", "fs": "NTFS", "pct": 93, "used_gb": 186.6, "free_gb": 13.5, "total_gb": 200.1},
    {"letter": "D", "mount": "D:\\", "label": "", "fs": "NTFS", "pct": 41, "used_gb": 299.5, "free_gb": 431.6, "total_gb": 731.1}
  ],
  "sources": {"cpu_temp": "lhm", "gpu": "nvml"},
  "sample_ms": 15
}
```
