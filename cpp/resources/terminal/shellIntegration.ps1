# PaperKite Shell Integration for PowerShell / pwsh (non-invasive, loaded under -NoProfile)
# Emits VS Code compatible OSC 633 (A/B/C/D/E/P) + OSC 133;D compatibility without touching user profiles.

$Global:__pk_nonce = $env:PAPERKITE_SHELL_NONCE
Remove-Item Env:PAPERKITE_SHELL_NONCE -ErrorAction SilentlyContinue
$Global:__pk_last_cmd = ''
$Global:__pk_last_exit_code = $null
$Global:__pk_orig_prompt = $function:prompt
$Global:__pk_esc = [char]27
$Global:__pk_bel = [char]7

function Global:__pk_escape_osc([string]$Text) {
    if ($null -eq $Text) { return '' }
    return $Text.Replace('\', '\\').Replace(';', '\x3b').Replace("`r", '').Replace("`n", '\x0a')
}

function Global:prompt {
    $RealSuccess = $?
    $SavedLastExit = $Global:LASTEXITCODE
    if ($RealSuccess) {
        $RealExit = 0
    } elseif ($null -ne $SavedLastExit -and [int]$SavedLastExit -ne 0 -and $SavedLastExit -ne $Global:__pk_last_exit_code) {
        $RealExit = [int]$SavedLastExit
    } else {
        $RealExit = 1
    }
    $Global:__pk_last_exit_code = $SavedLastExit
    $Out = ''
    try {
        $Cwd = __pk_escape_osc $PWD.ProviderPath
        $Out += "$($Global:__pk_esc)]633;D;$RealExit$($Global:__pk_bel)"
        $Out += "$($Global:__pk_esc)]133;D;$RealExit$($Global:__pk_bel)"
        $Out += "$($Global:__pk_esc)]633;P;Cwd=$Cwd$($Global:__pk_bel)"
        $Out += "$($Global:__pk_esc)]633;P;IsWindows=True$($Global:__pk_bel)"
        $Out += "$($Global:__pk_esc)]633;P;HasRichCommandDetection=True$($Global:__pk_bel)"
        $Out += "$($Global:__pk_esc)]633;A$($Global:__pk_bel)"
        if ($Global:__pk_orig_prompt) {
            $Out += (& $Global:__pk_orig_prompt)
        } else {
            $Out += "PS $($PWD.ProviderPath)> "
        }
        $Out += "$($Global:__pk_esc)]633;B$($Global:__pk_bel)"
    } catch {
        $Out = "PS> "
    }
    $Global:LASTEXITCODE = $SavedLastExit
    return $Out
}

try {
    if (Get-Module -Name PSReadLine) {
        Set-PSReadLineKeyHandler -Chord Enter -ScriptBlock {
            try {
                $Line = ''
                $Cursor = 0
                [Microsoft.PowerShell.PSConsoleReadLine]::GetBufferState([ref]$Line, [ref]$Cursor)
                if ($Line) {
                    $Escaped = __pk_escape_osc $Line
                    $Seq = "$($Global:__pk_esc)]633;E;$Escaped;$($Global:__pk_nonce)$($Global:__pk_bel)$($Global:__pk_esc)]633;C$($Global:__pk_bel)"
                    [Console]::Write($Seq)
                }
            } finally {
                [Microsoft.PowerShell.PSConsoleReadLine]::AcceptLine()
            }
        } | Out-Null
    }
} catch {}
