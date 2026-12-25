<#
.SYNOPSIS
    安装、校验或卸载 PaperKite 所需的 ViGEmBus 虚拟 Xbox 手柄驱动（WHQL 签名）。
.DESCRIPTION
    需要管理员权限。兼容 PowerShell 5.1 与 PowerShell 7+：
    1. -CheckOnly 只读检查系统是否已存在 ViGEmBus 设备节点；
    2. 安装前使用 Windows Authenticode 校验目录签名有效性；
    3. 绝不复制或引入未签名/第三方闭源专有驱动。
#>
[CmdletBinding()]
param(
    [string]$DriverDir,
    [switch]$CheckOnly,
    [switch]$Uninstall
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Find-ViGEmBusDevice {
    Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object {
        $_.InstanceId -like '*VIGEM*' -or
        $_.FriendlyName -like '*Virtual Gamepad Emulation*' -or
        $_.FriendlyName -like '*ViGEmBus*'
    }
}

function Ensure-Admin {
    $Identity = [Security.Principal.WindowsIdentity]::GetCurrent()
    $Principal = New-Object Security.Principal.WindowsPrincipal($Identity)
    if (-not $Principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        throw '安装或卸载 ViGEmBus 虚拟手柄驱动需要管理员权限。'
    }
}

if ($CheckOnly) {
    $Existing = @(Find-ViGEmBusDevice)
    $Healthy = @($Existing | Where-Object { $_.Status -eq 'OK' })
    if ($Healthy.Count -gt 0) {
        Write-Host "[OK] ViGEmBus 虚拟手柄驱动已就绪: $($Healthy[0].FriendlyName) ($($Healthy[0].InstanceId))"
        exit 0
    }
    if ($Existing.Count -gt 0) {
        Write-Host "[WARN] 检测到 ViGEmBus 设备但状态异常: $($Existing[0].Status)"
        exit 2
    }
    Write-Host '[MISSING] 未检测到 ViGEmBus 虚拟手柄驱动。'
    exit 1
}

Ensure-Admin

if ($Uninstall) {
    $OemDrivers = & pnputil.exe /enum-drivers 2>&1 | Out-String
    foreach ($Block in ($OemDrivers -split '(\r?\n){2,}')) {
        if ($Block -match 'vigembus\.inf' -and $Block -match 'oem\d+\.inf') {
            $OemName = $Matches[0]
            Write-Host "卸载 ViGEmBus DriverStore 驱动包: $OemName"
            & pnputil.exe /delete-driver $OemName /uninstall /force | Out-Host
        }
    }
    Write-Host '[OK] ViGEmBus 驱动卸载完成。'
    exit 0
}

$ExistingHealthy = @(Find-ViGEmBusDevice | Where-Object { $_.Status -eq 'OK' })
if ($ExistingHealthy.Count -gt 0) {
    Write-Host "[OK] ViGEmBus 已就绪，跳过重复安装: $($ExistingHealthy[0].FriendlyName)"
    exit 0
}

$Path = if ($DriverDir) { $DriverDir } else { Join-Path $PSScriptRoot 'drivers\ViGEmBus' }
foreach ($Name in 'vigembus.inf', 'ViGEmBus.sys', 'ViGEmBus.cat') {
    if (!(Test-Path -LiteralPath (Join-Path $Path $Name) -PathType Leaf)) {
        throw "指定的 ViGEmBus 驱动目录缺少 $Name。"
    }
}
$Sig = Get-AuthenticodeSignature -LiteralPath (Join-Path $Path 'ViGEmBus.cat')
if ($Sig.Status -ne 'Valid') {
    throw "Windows 不信任 ViGEmBus 目录签名: $($Sig.StatusMessage)"
}
$Inf = Join-Path (Resolve-Path -LiteralPath $Path).Path 'vigembus.inf'
Write-Host "注册 ViGEmBus 驱动包: $Inf"
& pnputil.exe /add-driver $Inf /install | Out-Host
if ($LASTEXITCODE -ne 0 -and $LASTEXITCODE -ne 259 -and $LASTEXITCODE -ne 3010) {
    throw "pnputil 注册 ViGEmBus 失败，退出码: $LASTEXITCODE"
}
Write-Host '[OK] ViGEmBus 驱动安装完成。'
