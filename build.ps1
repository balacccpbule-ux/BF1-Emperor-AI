#Requires -Version 5.1
param(
    [string]$Compiler,
    [string]$DeployDir
)
$ErrorActionPreference = 'Stop'

$projRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
$binDir   = Join-Path $projRoot 'bin'

function Find-GppCompiler {
    param([string]$Override)
    $cands = New-Object System.Collections.Generic.List[string]
    if (-not [string]::IsNullOrWhiteSpace($Override)) { $cands.Add($Override.Trim()) }
    $cands.Add('K:\TDM\bin\g++.exe')
    $cmd = Get-Command 'g++.exe' -ErrorAction SilentlyContinue
    if ($cmd -and $cmd.Source) { $cands.Add($cmd.Source) }
    $cands.Add('C:\msys64\ucrt64\bin\g++.exe')
    $cands.Add('C:\msys64\mingw64\bin\g++.exe')
    $cands.Add('C:\TDM-GCC-64\bin\g++.exe')
    foreach ($c in ($cands | Select-Object -Unique)) {
        if (-not [string]::IsNullOrWhiteSpace($c) -and (Test-Path -LiteralPath $c)) {
            return $c
        }
    }
    return $null
}

$gpp = Find-GppCompiler -Override $Compiler
if (-not $gpp) {
    throw 'x64 MinGW/TDM g++.exe not found. Pass -Compiler <path-to-g++.exe> or add g++ to PATH.'
}

New-Item -ItemType Directory -Force -Path $binDir | Out-Null

$dllSrc = Join-Path $projRoot 'src\bf1_emperor_ai.cpp'
$dllOut = Join-Path $binDir 'bf1_emperor_ai.dll'
$ldrSrc = Join-Path $projRoot 'src\emperor_loader.cpp'
$ldrOut = Join-Path $binDir 'EmperorAILoader.exe'

Write-Host "[1/3] Compiling bf1_emperor_ai.dll (x64) via $gpp..."
& $gpp -shared -O2 -Wall -Wextra -std=c++17 -D_WIN32_WINNT=0x0601 $dllSrc -o $dllOut
if ($LASTEXITCODE -ne 0) { throw "DLL build failed ($LASTEXITCODE)" }

Write-Host "[2/3] Compiling EmperorAILoader.exe (x64)..."
& $gpp -O2 -Wall -Wextra -std=c++17 -D_WIN32_WINNT=0x0601 $ldrSrc -o $ldrOut -static
if ($LASTEXITCODE -ne 0) { throw "Loader build failed ($LASTEXITCODE)" }

if ([string]::IsNullOrWhiteSpace($DeployDir) -and (Test-Path -LiteralPath 'Q:\BF1Launcher\EmperorAI')) {
    $DeployDir = 'Q:\BF1Launcher\EmperorAI'
}

if (-not [string]::IsNullOrWhiteSpace($DeployDir)) {
    Write-Host "[3/3] Deploying to Normal-IL runtime dir: $DeployDir"
    New-Item -ItemType Directory -Force -Path $DeployDir | Out-Null
    $dstDll = Join-Path $DeployDir 'bf1_emperor_ai.dll'
    $oldDll = "$dstDll.old"
    if (Test-Path -LiteralPath $oldDll) {
        Remove-Item -LiteralPath $oldDll -Force -ErrorAction SilentlyContinue
    }
    try {
        Copy-Item -LiteralPath $dllOut -Destination $dstDll -Force -ErrorAction Stop
    } catch {
        if (Test-Path -LiteralPath $dstDll) {
            Move-Item -LiteralPath $dstDll -Destination $oldDll -Force
        }
        Copy-Item -LiteralPath $dllOut -Destination $dstDll -Force
    }
    Copy-Item -LiteralPath $ldrOut -Destination (Join-Path $DeployDir 'EmperorAILoader.exe') -Force
    Get-ChildItem -LiteralPath $DeployDir | Where-Object { $_.Name -match 'bf1_emperor_ai|EmperorAILoader' } | Select-Object FullName, Length
} else {
    Write-Host "[3/3] Built cleanly into: $binDir"
    Get-ChildItem -LiteralPath $binDir | Select-Object FullName, Length
}
