# build_flash.ps1 — 后台构建 / 可选烧录，输出写文件，绝不让日志走管道
#
# 为什么要有它（2026-12-07）：
#   改 Kconfig 后全量编译会吐出几千行 "Building C object ..."（几 MB）。
#   如果这些输出经过管道（`| Select-String` 之类），管道缓冲满了、读端消费不及，
#   写端就阻塞 —— 表现为 **CPU 掉到 0、命令却不返回**，只能手动杀进程重来。
#   这里把 idf.py 的全部输出用 `*>` 直接写进文件（不经过管道），
#   脚本自身只打印：真实错误行 + 耗时 + 产物时间。输出总量恒定在几 KB。
#
# 用法：
#   .\tools\build_flash.ps1                # 只构建
#   .\tools\build_flash.ps1 -Flash         # 构建 + 烧录
#   .\tools\build_flash.ps1 -Flash -Port COM7 -Baud 1500000
#   .\tools\build_flash.ps1 -Tail 80       # 结尾多打印几行日志

param(
    [switch]$Flash,
    [string]$Port = "COM7",
    [int]$Baud = 1500000,
    [int]$Tail = 25
)

# ★ 必须是 Continue：idf.py 经常往 stderr 写提示（如 Kconfig 的 NOTE），
#   在 'Stop' 下 PS 5.1 会把它当成 NativeCommandError 直接中止脚本 —— 明明构建没问题。
#   成功与否一律看 $LASTEXITCODE。
$ErrorActionPreference = 'Continue'
$proj = Split-Path -Parent $PSScriptRoot
$log  = Join-Path $proj "build_last.log"

# ---- IDF 环境（Git Bash 跑不了 export.sh，必须走这套）----
$env:IDF_PATH              = "D:\esp\.espressif\v6.1\esp-idf"
$env:IDF_TOOLS_PATH        = "D:\esp\.espressif"
$env:IDF_PYTHON_ENV_PATH   = "C:\Espressif\tools\python\v6.1\venv"
& "C:\Espressif\tools\Microsoft.v6.1.PowerShell_profile.ps1" *> $null

Push-Location $proj
try {
    $bin = Join-Path $proj "build\p4_desktop.bin"
    $binBefore = if (Test-Path $bin) { (Get-Item $bin).LastWriteTime } else { [datetime]::MinValue }

    # ---------- 1) 构建：输出直接落文件，不过管道 ----------
    $t0 = Get-Date
    Write-Host "[1/2] 构建中……（完整日志：$log）" -ForegroundColor Cyan
    # 关键：`*>` 把所有流重定向到文件，idf.py 的 stdout 是文件而不是管道
    & idf.py build *> $log
    $buildExit = $LASTEXITCODE
    $sec = ((Get-Date) - $t0).TotalSeconds

    # ---------- 2) 结果：只挑有用的几行打印 ----------
    $binAfter = if (Test-Path $bin) { (Get-Item $bin).LastWriteTime } else { [datetime]::MinValue }
    $errs = Select-String -Path $log -Pattern '(?i)\berror\b|fatal error|ninja: build stopped|FAILED' |
            Select-Object -First 20

    if ($buildExit -ne 0) {
        Write-Host "[×] 构建失败（退出码 $buildExit，耗时 $([math]::Round($sec,1)) 秒）" -ForegroundColor Red
        if ($errs) { Write-Host "---- 错误行 ----" -ForegroundColor Red; $errs | ForEach-Object { "  " + $_.Line } }
        else       { Write-Host "---- 日志末尾 ----" -ForegroundColor Red; Get-Content $log -Tail $Tail }
        exit 1
    }

    if ($binAfter -gt $binBefore) {
        Write-Host ("[√] 构建成功  {0:N1} 秒   产物已更新 {1:HH:mm:ss}" -f $sec, $binAfter) -ForegroundColor Green
    } else {
        Write-Host ("[√] 构建成功  {0:N1} 秒   产物未变（无改动）  最后 {1:HH:mm:ss}" -f $sec, $binAfter) -ForegroundColor Green
    }

    if (-not $Flash) { return }

    # ---------- 3) 烧录 ----------
    $flog = Join-Path $proj "flash_last.log"
    $t1 = Get-Date
    Write-Host "[2/2] 烧录中……（$Port @ $Baud）" -ForegroundColor Cyan
    & idf.py -p $Port -b $Baud flash *> $flog
    $flashExit = $LASTEXITCODE
    $fsec = ((Get-Date) - $t1).TotalSeconds

    if ($flashExit -ne 0) {
        Write-Host "[×] 烧录失败（退出码 $flashExit）" -ForegroundColor Red
        Select-String -Path $flog -Pattern '(?i)error|failed|not found' | Select-Object -First 10 |
            ForEach-Object { "  " + $_.Line }
        Get-Content $flog -Tail $Tail
        exit 1
    }
    if (Select-String -Path $flog -Pattern 'Hash of data verified' -Quiet) {
        Write-Host ("[√] 烧录完成  {0:N1} 秒（Hash verified）" -f $fsec) -ForegroundColor Green
    } else {
        Write-Host ("[?] 烧录进程结束  {0:N1} 秒，但日志里没看到 Hash verified" -f $fsec) -ForegroundColor Yellow
        Get-Content $flog -Tail $Tail
    }
}
finally {
    Pop-Location
}


