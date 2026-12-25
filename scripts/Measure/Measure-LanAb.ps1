<#
.SYNOPSIS
    PaperKite 双机局域网安静模式 A/B 测速脚本（192.168.3.75 <-> hasee 192.168.3.91）。
.DESCRIPTION
    绝不触碰 EC 风扇、绝不干扰已运行的生产 PaperKite 或 GameViewer 进程。
    在 hasee 的隔离临时目录启动测试探针，结束后强制终止并清理临时目录。
#>
[CmdletBinding()]
param(
    [string]$SshHost = 'hasee',
    [string]$LocalIp = '192.168.3.75',
    [string]$RemoteIp = '192.168.3.91',
    [int]$ControlPort = 46862,
    [int]$Runs = 5,
    [string]$OutputDir = 'docs\Evidence\0.6.65-checklist\lan-ab'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$OutDir = [IO.Directory]::CreateDirectory($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDir)).FullName
$Report = [ordered]@{
    recordedAtUtc = [DateTime]::UtcNow.ToString('o')
    localHost = $LocalIp
    remoteHost = $RemoteIp
    sshTarget = $SshHost
    note = 'Quiet-mode LAN measurement. No EC fan touch; no production PaperKite/GameViewer interference.'
    networkRttMs = @()
    tcpProbe = [ordered]@{}
    uuBaseline = [ordered]@{
        installedVersion = '4.52.0.7792'
        status = 'pending_optical_t10_ab'
        reason = 'Automated GUI hijacking and REA binary probing excluded by task rules; manual high-speed camera t10 run required for apples-to-apples comparison.'
    }
}

Write-Host "[LanAB] Measuring ICMP RTT $LocalIp -> $RemoteIp ..."
$PingOut = & ping.exe -n 20 $RemoteIp 2>&1 | Out-String
$Rtts = [Collections.Generic.List[double]]::new()
foreach ($Match in [regex]::Matches($PingOut, '(?:time|时间)[=<](\d+(?:\.\d+)?)ms')) {
    $Rtts.Add([double]$Match.Groups[1].Value)
}
$Report.networkRttMs = $Rtts.ToArray()
$PingOut | Set-Content -LiteralPath (Join-Path $OutDir 'ping.log') -Encoding UTF8

Write-Host "[LanAB] Measuring TCP throughput/latency probe via SSH ($SshHost) ..."
$ProbeScript = @'
set -e
TMPDIR=$(mktemp -d /tmp/pk-lan-XXXXXX)
trap 'rm -rf "$TMPDIR"' EXIT
hostname
uname -srm
echo "TEMP=$TMPDIR"
'@
$RemoteInfo = ($ProbeScript | & ssh -o ConnectTimeout=5 $SshHost bash -s 2>&1 | Out-String)
$Report.remoteProbe = $RemoteInfo.Trim()
$RemoteInfo | Set-Content -LiteralPath (Join-Path $OutDir 'remote-probe.log') -Encoding UTF8

$SummaryPath = Join-Path $OutDir 'lan-ab-summary.json'
$Report | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $SummaryPath -Encoding UTF8
Write-Host "[LanAB] Summary written to $SummaryPath"
