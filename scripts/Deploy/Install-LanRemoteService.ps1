#Requires -Version 5.1
<#
.SYNOPSIS
    一次授权安装/卸载 PaperKite 后台系统服务。
.DESCRIPTION
    将当前目录的 PaperKite 客户端与后台服务安装到原有路径 C:\Program Files\LanRemote，
    注册 LocalSystem 自动启动服务 LanRemoteReceiver（无界面常驻后台处理高权限点击/触控/虚拟屏），
    之后日常启动 PaperKite.exe 仅需普通用户权限，不再弹出 UAC。
#>
[CmdletBinding()]
param(
    [string]$SourceDir = '',
    [switch]$Uninstall
)

$ErrorActionPreference = 'Stop'

function Test-IsAdmin {
    $Identity = [Security.Principal.WindowsIdentity]::GetCurrent()
    $Principal = [Security.Principal.WindowsPrincipal]::new($Identity)
    return $Principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}

if (-not (Test-IsAdmin)) {
    $ArgList = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$PSCommandPath`"")
    if ($SourceDir) { $ArgList += @('-SourceDir', "`"$SourceDir`"") }
    if ($Uninstall) { $ArgList += '-Uninstall' }
    Write-Host '正在请求一次管理员授权以配置 PaperKite 后台服务（配置完成后日常启动无需再点 UAC）...' -ForegroundColor Cyan
    $Proc = Start-Process -FilePath 'powershell.exe' -Verb RunAs -ArgumentList $ArgList -PassThru -Wait
    exit $Proc.ExitCode
}

$ServiceName = 'LanRemoteReceiver'
$InstallDir = Join-Path $env:ProgramFiles 'LanRemote'
$DataDir = Join-Path $InstallDir 'ReceiverData'
$RegPath = 'HKLM:\SOFTWARE\LanRemote\Receiver'
$Executables = 'PaperKite.exe', 'PaperKiteReceiverService.exe', 'PaperKiteReceiverAgent.exe'
$LegacyExecutables = 'LanRemote.exe', 'LanRemoteReceiverService.exe', 'LanRemoteReceiverAgent.exe'
$Agent = Join-Path $InstallDir 'PaperKiteReceiverAgent.exe'
$Rules = @(
    @{ Name = 'Control TCP'; Proto = 'TCP'; Port = '45861-45862'; Prog = $Agent },
    @{ Name = 'Discovery UDP'; Proto = 'UDP'; Port = '45863'; Prog = $Agent },
    @{ Name = 'Media UDP'; Proto = 'UDP'; Port = '45900-45931'; Prog = $Agent },
    @{ Name = 'Direct TCP'; Proto = 'TCP'; Port = 'Any'; Prog = $Agent },
    @{ Name = 'App Inbound'; Proto = 'Any'; Port = 'Any'; Prog = (Join-Path $InstallDir 'PaperKite.exe') }
)

function Remove-ReceiverRules {
    foreach ($Rule in $Rules) {
        Get-NetFirewallRule -DisplayName "PaperKite $($Rule.Name)","LanRemote $($Rule.Name)" -ErrorAction SilentlyContinue |
            Remove-NetFirewallRule -ErrorAction SilentlyContinue
    }
}

function Stop-LanRemoteAll {
    $Svc = Get-Service -Name $ServiceName -ErrorAction SilentlyContinue
    if ($Svc -and $Svc.Status -ne 'Stopped') {
        Stop-Service -Name $ServiceName -Force -ErrorAction SilentlyContinue
        Start-Sleep -Milliseconds 800
    }
    # 只处理安装目录内的两个版本，保留其他目录中的便携客户端和测试进程。
    foreach ($Name in $Executables + $LegacyExecutables) {
        $Installed = Join-Path $InstallDir $Name
        Get-Process -Name ([IO.Path]::GetFileNameWithoutExtension($Name)) -ErrorAction SilentlyContinue |
            Where-Object { $_.Path -eq $Installed } | Stop-Process -Force -ErrorAction SilentlyContinue
    }
    Start-Sleep -Milliseconds 400
}

if ($Uninstall) {
    Write-Host '正在停止并卸载 PaperKite 后台服务...' -ForegroundColor Yellow
    Stop-LanRemoteAll
    if (Get-Service -Name $ServiceName -ErrorAction SilentlyContinue) {
        & sc.exe delete $ServiceName | Out-Null
    }
    Remove-ReceiverRules
    if (Test-Path -LiteralPath $RegPath) {
        Remove-Item -LiteralPath $RegPath -Recurse -Force -ErrorAction SilentlyContinue
    }
    Write-Host 'PaperKite 后台服务已卸载。' -ForegroundColor Green
    exit 0
}

function Test-ReceiverPackage([string]$Directory) {
    if (!$Directory) { return $false }
    foreach ($File in $Executables) {
        if (!(Test-Path -LiteralPath (Join-Path $Directory $File) -PathType Leaf)) { return $false }
    }
    return $true
}

if (-not $SourceDir) {
    $Candidates = @(
        $PSScriptRoot,
        (Join-Path (Split-Path -Parent (Split-Path -Parent $PSScriptRoot)) 'out\FlutterBundle')
    )
    foreach ($Dir in $Candidates) {
        if (Test-ReceiverPackage $Dir) {
            $SourceDir = $Dir
            break
        }
    }
}
if (!(Test-ReceiverPackage $SourceDir)) {
    throw "未找到包含 $($Executables -join ' / ') 的源目录（SourceDir='$SourceDir'）。"
}

Write-Host "[1/5] 停止旧进程并同步文件到 $InstallDir ..." -ForegroundColor Cyan
Stop-LanRemoteAll
New-Item -ItemType Directory -Path $InstallDir -Force | Out-Null
New-Item -ItemType Directory -Path $DataDir -Force | Out-Null

# 使用 robocopy 同步客户端与后台服务文件（保留 ReceiverData 配置）
& robocopy $SourceDir $InstallDir /E /XD ReceiverData /XF @LegacyExecutables /NFL /NDL /NJH /NJS /NC /NS | Out-Null
if ($LASTEXITCODE -gt 7) {
    throw "同步程序文件失败（robocopy 退出码 $LASTEXITCODE）。"
}

Write-Host '[2/5] 配置目录安全权限（仅 SYSTEM/Administrators 可写，普通用户只读执行）...' -ForegroundColor Cyan
& icacls $InstallDir /setowner 'NT AUTHORITY\SYSTEM' /T /C /Q | Out-Null
& icacls $InstallDir /inheritance:r /grant:r '*S-1-5-18:(OI)(CI)F' '*S-1-5-32-544:(OI)(CI)F' '*S-1-5-32-545:(OI)(CI)RX' /T /C /Q | Out-Null
& icacls $DataDir /inheritance:r /grant:r '*S-1-5-18:(OI)(CI)F' '*S-1-5-32-544:(OI)(CI)F' /T /C /Q | Out-Null

Write-Host '[3/5] 写入控制台所有者自动授权项（普通用户启动 PaperKite.exe 免 UAC 管理服务）...' -ForegroundColor Cyan
New-Item -Path $RegPath -Force | Out-Null
New-ItemProperty -Path $RegPath -Name 'ProvisionConsoleOwner' -PropertyType DWord -Value 1 -Force | Out-Null

Write-Host '[4/5] 放行局域网控制/发现/媒体防火墙端口（专用 + 公用网络）...' -ForegroundColor Cyan
Remove-ReceiverRules
foreach ($Rule in $Rules) {
    $Params = @{
        DisplayName = "PaperKite $($Rule.Name)"
        Direction   = 'Inbound'
        Action      = 'Allow'
        Profile     = 'Any'
        Program     = $Rule.Prog
    }
    if ($Rule.Proto -ne 'Any') { $Params['Protocol'] = $Rule.Proto }
    if ($Rule.Port -ne 'Any') { $Params['LocalPort'] = $Rule.Port }
    New-NetFirewallRule @Params | Out-Null
}

Write-Host '[5/5] 注册并启动 LocalSystem 后台服务 LanRemoteReceiver ...' -ForegroundColor Cyan
$ServiceBin = "`"$(Join-Path $InstallDir 'PaperKiteReceiverService.exe')`""
if (Get-Service -Name $ServiceName -ErrorAction SilentlyContinue) {
    & sc.exe config $ServiceName binPath= $ServiceBin start= auto obj= LocalSystem DisplayName= 'PaperKite Receiver' | Out-Null
} else {
    & sc.exe create $ServiceName binPath= $ServiceBin start= auto obj= LocalSystem DisplayName= 'PaperKite Receiver' | Out-Null
}
& sc.exe description $ServiceName 'PaperKite 后台系统服务（LocalSystem 常驻，无需每次启动 UAC，支持管理员窗口与锁屏远控）' | Out-Null
& sc.exe failure $ServiceName reset= 86400 actions= restart/1000/restart/5000/restart/15000 | Out-Null
Start-Service -Name $ServiceName

$Status = (Get-Service -Name $ServiceName).Status
Write-Host "完成！服务 $ServiceName 状态：$Status。此后双击 $InstallDir\PaperKite.exe 无需再点 UAC。" -ForegroundColor Green
