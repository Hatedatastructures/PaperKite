param(
    [Parameter(Mandatory)][string]$Device,
    [Parameter(Mandatory)][ValidatePattern('^[a-zA-Z0-9_-]+$')][string]$Label,
    [string]$Adb = 'adb',
    [string]$OutputDir = (Join-Path $PSScriptRoot '../../build/motion')
)

# 只控制独立测量包，不清空 logcat 或设备的帧统计。
$ErrorActionPreference = 'Stop'
$Package = 'org.lanremote.lanremote.motionprobe'
function Invoke-ProbeDevice([string]$Command) {
    $Result = & $Adb -s $Device shell $Command
    if ($LASTEXITCODE -ne 0) { throw "ADB failed ($LASTEXITCODE)" }
    return $Result
}
if ((Invoke-ProbeDevice "pm list packages $Package") -notcontains "package:$Package") {
    throw 'Install the separate .motionprobe APK first.'
}
if ((Invoke-ProbeDevice 'dumpsys window policy') -match '^\s*(showing|inputRestricted|mIsShowing)=true') {
    throw 'Unlock the tablet before measuring.'
}
$null = New-Item -ItemType Directory -Path $OutputDir -Force
$Prefix = Join-Path $OutputDir $Label
$Launch = Invoke-ProbeDevice "am start -S -W -n $Package/org.lanremote.lanremote.MainActivity"
if ($Launch -match 'Error:|Exception') { throw ($Launch -join ' ') }
$AppProcess = (Invoke-ProbeDevice "pidof $Package").Trim()
if ($AppProcess -notmatch '^\d+$') {throw 'Probe is not running.'}
$Display = Invoke-ProbeDevice 'dumpsys display' | Select-String 'mActiveSfDisplayMode=' | Select-Object -First 1
$ModeHz = 0.0
if ($Display) {
    $Display.Line | Set-Content "$Prefix-display.txt" -Encoding utf8
    if ($Display.Line -match 'vsyncRate=([0-9.]+)') { $ModeHz = [double]$Matches[1] }
}
$Times = [Collections.Generic.HashSet[long]]::new()
$Periods = [Collections.Generic.HashSet[long]]::new()
$Watch = [Diagnostics.Stopwatch]::StartNew()
$Layer = ''
$NextLog = 2
while ($Watch.Elapsed.TotalSeconds -lt 55) {
    if (!$Layer) {
        $Match = (Invoke-ProbeDevice 'dumpsys SurfaceFlinger --list') | Select-String '((?:[0-9a-fA-F]+ )?SurfaceView\[org\.lanremote\.lanremote\.motionprobe/org\.lanremote\.lanremote\.MainActivity\]\(BLAST\)#\d+)' | Select-Object -First 1
        if ($Match) { $Layer = $Match.Matches[0].Groups[1].Value }
    }
    if ($Layer) {
        # Android 保留最近约 127 帧。分批读取该应用图层，按实际呈现时间去重。
        $Statistics = Invoke-ProbeDevice "dumpsys SurfaceFlinger --latency '$Layer'"
        foreach ($Line in $Statistics) {
            if ($Line -match '^(\d+)\s*$') { $null = $Periods.Add([long]$Matches[1]) }
            elseif ($Line -match '^\d+\s+(\d+)\s+\d+\s*$') {
                $Stamp = [long]$Matches[1]
                if ($Stamp -gt 0 -and $Stamp -lt [long]::MaxValue) { $null = $Times.Add($Stamp) }
            }
        }
    }
    if ($Watch.Elapsed.TotalSeconds -ge $NextLog) {
        $Log = @(Invoke-ProbeDevice "logcat -d --pid=$AppProcess -s flutter:I" | Select-String 'PKMOTION ' | ForEach-Object { $_.Line -replace '^.*PKMOTION ', '' })
        if ($Log -match '^(done|error) ') { break }
        $NextLog += 3
    }
    Start-Sleep -Milliseconds 345
}
$Log | Set-Content "$Prefix-flutter.txt" -Encoding utf8
$Timestamps = @($Times | Sort-Object)
$Timestamps | Set-Content "$Prefix-present-ns.txt" -Encoding utf8
Write-Output "Probe PID $AppProcess, frames $($Timestamps.Count), periods (ns) $($Periods -join ', ')"
Write-Output $Log
if (!($Log -match '^done ')) {throw 'Probe did not finish.'}
$Summary = foreach ($Line in $Log) {
    if (!$Line.StartsWith('{')) {continue}
    $Data = $Line | ConvertFrom-Json
    # Flutter 在静止期可能仍报告省电档。按实测显示模式算预算，保留两者以便复查。
    $Hz = if ($ModeHz -gt 0) { $ModeHz } else { $Data.hz }
    $Gaps = [Collections.Generic.List[double]]::new()
    $Count = 0
    foreach ($Start in $Data.startsUs) {
        # 与 Dart 端保持同一口径，排除两次操作之间的静止区间。
        $Last = 0L
        foreach ($Stamp in $Timestamps) {
            if ($Stamp -lt $Start*1000L) {continue}
            if ($Stamp -ge ($Start+180000L)*1000L) {break}
            if ($Last) { $Gaps.Add(($Stamp-$Last)/1000000.0) }
            $Last = $Stamp
            $Count++
        }
    }
    $Gaps.Sort()
    $Total = ($Gaps | Measure-Object -Sum).Sum
    [pscustomobject]@{
        Scene = $Data.scene
        Hz = [math]::Round($Hz,2)
        FlutterReportedHz = [math]::Round($Data.hz,2)
        Actions = $Data.actions
        FlutterFrames = $Data.frames
        FlutterFps = [math]::Round($Data.fps,1)
        BuildP95ms = $Data.buildP95ms
        RasterP95ms = $Data.rasterP95ms
        OverBudget = if ([math]::Abs($Hz - $Data.hz) -lt 0.5) { $Data.overBudget }
        PresentedFrames = $Count
        PresentIntervals = $Gaps.Count
        PresentFps = if ($Total -gt 0) { [math]::Round($Gaps.Count*1000/$Total,1) }
        PresentP95ms = if ($Gaps.Count) { [math]::Round($Gaps[[math]::Ceiling($Gaps.Count*.95)-1],3) }
        LongGaps = @($Gaps | Where-Object {$_ -gt 1500/$Hz}).Count
    }
}
$Summary | ConvertTo-Json | Set-Content "$Prefix.json" -Encoding utf8
$Summary | Format-Table -AutoSize | Out-String -Width 220 | Write-Output
if (!$Timestamps.Count) { Write-Warning 'No SurfaceFlinger timestamps. Only Flutter timings are available.' }
if ($Summary.Count -ne 5 -or ($Summary | Where-Object { $_.FlutterFrames -lt $_.Actions })) {throw 'Incomplete timing data.'}
