<#
.SYNOPSIS
    PaperKite PR/发布低延迟回归门禁脚本（L2.6，≤5 分钟）。
.DESCRIPTION
    使用本机回环和隔离配置运行 LatencyLab 合成探针（DirectLan、WebRTC、硬编快速输入），
    导出 CSV 并与基线 JSON 对比。若任一臂的 P50 或 P95 回退超过阈值（默认 5%），返回非零退出码。
#>
[CmdletBinding()]
param(
    [string]$ProbeExe = 'out\windows-x64-nmake\lr_isolated_tests.exe',
    [string]$BaselineJson,
    [string]$OutputDir = 'docs\Evidence\0.6.65-checklist\latency-gate',
    [double]$MaxRegressionRatio = 0.05
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$ResolvedExe = (Resolve-Path -LiteralPath $ProbeExe).Path
$OutDir = [IO.Directory]::CreateDirectory($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDir)).FullName

$Gst = if ($env:LR_GST_ROOT) { $env:LR_GST_ROOT } else { 'H:\RemoteControl\.deps\gst-msvc' }
$Ssl = if ($env:OPENSSL_ROOT_DIR) { $env:OPENSSL_ROOT_DIR } else { 'H:\RemoteControl\.deps\openssl-msvc' }

function Get-Percentile([double[]]$Values, [double]$Fraction) {
    if ($Values.Count -eq 0) { return 0.0 }
    $Sorted = @($Values | Sort-Object)
    $Idx = [int][math]::Ceiling($Fraction * $Sorted.Count) - 1
    if ($Idx -lt 0) { $Idx = 0 }
    if ($Idx -ge $Sorted.Count) { $Idx = $Sorted.Count - 1 }
    return [double]$Sorted[$Idx]
}

$Modes = @('motion-direct', 'motion', 'motion-fast-hardware')
$Results = [ordered]@{}

foreach ($Mode in $Modes) {
    Write-Host "[LatencyGate] Running $Mode ..."
    $Psi = [Diagnostics.ProcessStartInfo]::new()
    $Psi.FileName = $ResolvedExe
    $Psi.Arguments = "--feature $Mode"
    $Psi.UseShellExecute = $false
    $Psi.RedirectStandardOutput = $true
    $Psi.RedirectStandardError = $true
    $Psi.CreateNoWindow = $true
    $Psi.EnvironmentVariables['PATH'] = "$Ssl\bin;$Gst\bin;$env:SystemRoot\System32;$env:SystemRoot"
    $Psi.EnvironmentVariables['GST_PLUGIN_SYSTEM_PATH_1_0'] = "$Gst\lib\gstreamer-1.0"
    $Psi.EnvironmentVariables['GST_REGISTRY_FORK'] = 'no'
    $Psi.EnvironmentVariables['LR_LATENCY_LAB'] = '1'

    $Proc = [Diagnostics.Process]::Start($Psi)
    try {
        $OutTask = $Proc.StandardOutput.ReadToEndAsync()
        $ErrTask = $Proc.StandardError.ReadToEndAsync()
        if (-not $Proc.WaitForExit(90000)) {
            $Proc.Kill()
            throw "Latency gate mode $Mode timed out"
        }
        $Stdout = $OutTask.GetAwaiter().GetResult()
        $Stderr = $ErrTask.GetAwaiter().GetResult()
        ($Stdout + "`n" + $Stderr) | Set-Content -LiteralPath (Join-Path $OutDir "$Mode.log") -Encoding UTF8
        if ($Proc.ExitCode -ne 0) {
            throw "Latency gate mode $Mode failed with exit code $($Proc.ExitCode)"
        }
    } finally {
        $Proc.Dispose()
    }

    $InputMs = [Collections.Generic.List[double]]::new()
    $FirstFrameMs = 0
    foreach ($Line in ($Stdout -split '\r?\n')) {
        $Cols = $Line.Split(',')
        if ($Cols[0] -eq 'motion_core' -and $Cols.Count -ge 5) {
            $Delta = ([int64]$Cols[3] - [int64]$Cols[2]) * 1000.0 / [int64]$Cols[4]
            if ($Delta -ge 0) { $InputMs.Add($Delta) }
        } elseif ($Cols[0] -eq 'session' -and $Cols.Count -ge 2) {
            $FirstFrameMs = [int]$Cols[1]
        }
    }
    $Results[$Mode] = [ordered]@{
        firstFrameMs = $FirstFrameMs
        samples = $InputMs.Count
        inputP50Ms = [math]::Round((Get-Percentile $InputMs.ToArray() 0.50), 4)
        inputP95Ms = [math]::Round((Get-Percentile $InputMs.ToArray() 0.95), 4)
    }
}

$SummaryPath = Join-Path $OutDir 'summary.json'
$Results | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $SummaryPath -Encoding UTF8
Write-Host "[LatencyGate] Summary written to $SummaryPath"
$Results | ConvertTo-Json -Depth 4 | Write-Host

if ($BaselineJson -and (Test-Path -LiteralPath $BaselineJson -PathType Leaf)) {
    $Base = Get-Content -LiteralPath $BaselineJson -Raw -Encoding UTF8 | ConvertFrom-Json
    $Failed = $false
    foreach ($Mode in $Modes) {
        $Cur = $Results[$Mode]
        $Ref = $Base.$Mode
        if (-not $Ref) { continue }
        foreach ($Metric in 'inputP50Ms', 'inputP95Ms') {
            $OldVal = [double]$Ref.$Metric
            $NewVal = [double]$Cur.$Metric
            if ($OldVal -gt 0 -and $NewVal -gt $OldVal * (1.0 + $MaxRegressionRatio)) {
                Write-Error "[REGRESSION] $Mode $Metric regressed: baseline=$OldVal ms, current=$NewVal ms"
                $Failed = $true
            }
        }
    }
    if ($Failed) { exit 2 }
}
exit 0
