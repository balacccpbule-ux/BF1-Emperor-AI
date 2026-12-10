#Requires -Version 5.1
param(
    [ValidateSet('wait', 'inject', 'status', 'order', 'rollback')]
    [string]$Action = 'wait',
    [string]$Order = '',
    [int]$TimeoutSec = 180,
    [string]$RuntimeDir = '',
    [switch]$DryRun
)

$ErrorActionPreference = 'Stop'
try {
    [Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false)
    $OutputEncoding = [System.Text.UTF8Encoding]::new($false)
} catch {}

$repoRoot = Split-Path -Parent $PSScriptRoot

function Test-IsLowIntegrity {
    try {
        $groups = (& whoami.exe /groups 2>$null) -join "`n"
        return ($groups -match 'S-1-16-4096')
    } catch {
        return $false
    }
}

function Find-EmperorDir {
    param([string]$Override)
    $cands = New-Object System.Collections.Generic.List[string]
    if (-not [string]::IsNullOrWhiteSpace($Override)) { $cands.Add($Override.Trim()) }
    $cands.Add((Join-Path $repoRoot 'bin'))
    $cands.Add($repoRoot)
    if (-not [string]::IsNullOrWhiteSpace($env:LOCALAPPDATA)) {
        $cands.Add((Join-Path $env:LOCALAPPDATA 'BF1Emperor\EmperorAI'))
        $cands.Add((Join-Path $env:LOCALAPPDATA 'BF1EmperorAI'))
    }
    $cands.Add('Q:\BF1Launcher\EmperorAI')

    foreach ($d in ($cands | Select-Object -Unique)) {
        if (-not [string]::IsNullOrWhiteSpace($d) -and
            (Test-Path -LiteralPath (Join-Path $d 'EmperorAILoader.exe')) -and
            (Test-Path -LiteralPath (Join-Path $d 'bf1_emperor_ai.dll'))) {
            return $d
        }
    }
    return $null
}

function Stage-ToNormalILIfNeeded {
    param([string]$SrcDir)
    if (-not (Test-IsLowIntegrity)) {
        return $SrcDir
    }
    $baseLocal = if (-not [string]::IsNullOrWhiteSpace($env:LOCALAPPDATA)) {
        $env:LOCALAPPDATA
    } else {
        Join-Path $env:USERPROFILE 'AppData\Local'
    }
    $dst = Join-Path $baseLocal 'BF1EmperorAI'
    if ($SrcDir -ieq $dst) { return $SrcDir }
    if (-not (Test-Path -LiteralPath $dst)) {
        New-Item -ItemType Directory -Path $dst -Force | Out-Null
    }
    foreach ($f in @('bf1_emperor_ai.dll', 'EmperorAILoader.exe')) {
        $srcFile = Join-Path $SrcDir $f
        $dstFile = Join-Path $dst $f
        try {
            Copy-Item -LiteralPath $srcFile -Destination $dstFile -Force -ErrorAction Stop
        } catch {
            $oldFile = "$dstFile.old"
            if (Test-Path -LiteralPath $oldFile) { Remove-Item -LiteralPath $oldFile -Force -ErrorAction SilentlyContinue }
            if (Test-Path -LiteralPath $dstFile) { Move-Item -LiteralPath $dstFile -Destination $oldFile -Force }
            Copy-Item -LiteralPath $srcFile -Destination $dstFile -Force
        }
    }
    Write-Host "[Low-IL] 已将二进制转存至正常完整性目录: $dst" -ForegroundColor Yellow
    return $dst
}

function Test-Bf1ProcessReady {
    param([System.Diagnostics.Process]$Proc)
    try {
        if ($Proc.HasExited) { return $false }
        if ($Proc.MainWindowHandle -eq [IntPtr]::Zero) { return $false }
        $title = [string]$Proc.MainWindowTitle
        if ($title -notmatch 'battlefield') { return $false }
        foreach ($m in $Proc.Modules) {
            if ($m.ModuleName -ieq 'bf1bot.dll') { return $true }
        }
    } catch {}
    return $false
}

function Wait-ReadyBf1Pid {
    param([int]$MaxWaitSec = 180)
    $deadline = (Get-Date).AddSeconds($MaxWaitSec)
    $candPid = 0
    $candSince = $null
    while ((Get-Date) -lt $deadline) {
        $procs = @(Get-Process -Name 'BF1OFFLINE' -ErrorAction SilentlyContinue)
        $readyNow = 0
        for ($i = $procs.Count - 1; $i -ge 0; $i--) {
            if (Test-Bf1ProcessReady -Proc $procs[$i]) {
                $readyNow = $procs[$i].Id
                break
            }
        }
        if ($readyNow -gt 0) {
            if ($candPid -ne $readyNow) {
                $candPid = $readyNow
                $candSince = Get-Date
                Write-Host "检测到战地 1 窗口与 bf1bot.dll (PID=$readyNow)，等待 2 秒确认稳定..." -ForegroundColor Cyan
            } elseif ($candSince -and ((Get-Date) - $candSince).TotalSeconds -ge 2.0) {
                return $readyNow
            }
        } else {
            $candPid = 0
            $candSince = $null
        }
        Start-Sleep -Milliseconds 500
    }
    return 0
}

$empDir = Find-EmperorDir -Override $RuntimeDir
if (-not $empDir) {
    Write-Host '错误：未找到 EmperorAILoader.exe 与 bf1_emperor_ai.dll。请先下载 Release 压缩包或运行 build.ps1 编译。' -ForegroundColor Red
    exit 1
}

if ($DryRun) {
    Write-Host "[DryRun] Action=$Action EmperorDir=$empDir LowIL=$(Test-IsLowIntegrity)" -ForegroundColor Green
    exit 0
}

if ($Action -in @('wait', 'inject')) {
    $empDir = Stage-ToNormalILIfNeeded -SrcDir $empDir
}
$loaderExe = Join-Path $empDir 'EmperorAILoader.exe'

switch ($Action) {
    'wait' {
        Write-Host '=== BF1-Emperor-AI 一键挂载器 ===' -ForegroundColor Cyan
        Write-Host "运行目录: $empDir"
        Write-Host "正在等待 BF1OFFLINE.exe 就绪（最多 ${TimeoutSec} 秒）..." -ForegroundColor Yellow
        $pidReady = Wait-ReadyBf1Pid -MaxWaitSec $TimeoutSec
        if ($pidReady -le 0) {
            Write-Host '超时：未检测到已就绪的 BF1OFFLINE.exe（请先启动游戏）。' -ForegroundColor Red
            exit 2
        }
        & $loaderExe inject --pid $pidReady --enable 1
        exit $LASTEXITCODE
    }
    'inject' {
        & $loaderExe inject --enable 1
        exit $LASTEXITCODE
    }
    'status' {
        & $loaderExe status
        exit $LASTEXITCODE
    }
    'order' {
        $ord = $Order.Trim().ToLowerInvariant()
        if ([string]::IsNullOrWhiteSpace($ord)) {
            Write-Host '=== 切换帝皇 AI 战术指令 ===' -ForegroundColor Cyan
            Write-Host '  [1] AUTO   — 自动智能分路 + 4 名贴身近卫 (游戏内热键 F11)'
            Write-Host '  [2] FOLLOW — 10 人小队贴身护卫跟随玩家 (游戏内热键 F9)'
            Write-Host '  [3] CHARGE — 全军全线突击冲点 (游戏内热键 F10)'
            $ch = Read-Host '请输入指令编号 (1/2/3，回车默认 1)'
            if ($ch -eq '2') { $ord = 'follow' }
            elseif ($ch -eq '3') { $ord = 'charge' }
            else { $ord = 'auto' }
        }
        & $loaderExe order $ord
        exit $LASTEXITCODE
    }
    'rollback' {
        & $loaderExe rollback
        exit $LASTEXITCODE
    }
}
