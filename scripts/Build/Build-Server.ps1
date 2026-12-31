[CmdletBinding()]
param(
    [ValidateSet('Windows','Linux','Both')][string]$Platform = 'Both',
    [switch]$DeveloperShell,
    [switch]$RunTests,
    [string]$VCRedistDirectory,
    [string]$LinuxHub,
    [string]$LinuxImages,
    [string]$LinuxNotices,
    [string]$OutputDirectory,
    [ValidateSet('NMake Makefiles','Ninja')][string]$Generator = 'NMake Makefiles',
    [int]$MaxJobs = 0,
    [int]$MaxLinkJobs = 1
)
$ErrorActionPreference = 'Stop'
$Repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
function Invoke-Checked([string]$Program, [string[]]$Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE) { throw "$Program failed with exit code $LASTEXITCODE" }
}
$ArgsForPackage = @{ Platform=$Platform; VCRedistDirectory=$VCRedistDirectory;
    LinuxHub=$LinuxHub; LinuxImages=$LinuxImages; LinuxNotices=$LinuxNotices; OutputDirectory=$OutputDirectory }
if ($Platform -in 'Windows','Both') {
    if ($DeveloperShell) {
        $Build = Join-Path $Repo 'out\HubWindows'
        $Binaries = $Build
        $GeneratorArgs = @('-G',$Generator)
        if ($Generator -eq 'Ninja' -and $MaxJobs -gt 0) {
            $LinkCap = [math]::Max(1, $MaxLinkJobs)
            $GeneratorArgs += @("-DCMAKE_JOB_POOLS=compile=$MaxJobs;link=$LinkCap",
                '-DCMAKE_JOB_POOL_COMPILE=compile','-DCMAKE_JOB_POOL_LINK=link')
        }
        $Cache = Join-Path $Build 'CMakeCache.txt'
        if (Test-Path -LiteralPath $Cache -PathType Leaf) {
            $CachedGenerator = Select-String -LiteralPath $Cache -Pattern '^CMAKE_GENERATOR:INTERNAL=' |
                Select-Object -First 1 -ExpandProperty Line
            if ($CachedGenerator -and
                -not $CachedGenerator.Substring($CachedGenerator.IndexOf('=') + 1).Equals(
                    $Generator, [StringComparison]::OrdinalIgnoreCase)) {
                $GeneratorArgs = @('--fresh') + $GeneratorArgs
            }
        }
    } else {
        $Build = Join-Path $Repo 'out\HubVisualStudio'
        $Binaries = Join-Path $Build 'Release'
        $GeneratorArgs = @('-G','Visual Studio 17 2022','-A','x64')
    }
    $PreviousPath = $env:PATH
    try {
        $env:PATH = (Join-Path $env:OPENSSL_ROOT_DIR 'bin') + ';' + $PreviousPath
        $Source = Join-Path $Repo 'servers\Hub'
        Invoke-Checked cmake (@('-S',$Source,'-B',$Build) + $GeneratorArgs + @('-DCMAKE_BUILD_TYPE=Release',
            "-DOPENSSL_ROOT_DIR=$env:OPENSSL_ROOT_DIR","-DHUB_BOOST_INCLUDE_DIR=$env:LR_BOOST_INCLUDE",
            "-DBUILD_TESTING=$(if ($RunTests) {'ON'} else {'OFF'})"))
        $BuildArgs = @('--build',$Build,'--config','Release')
        if ($DeveloperShell -and $Generator -eq 'Ninja' -and $MaxJobs -gt 0) {
            $BuildArgs += @('--parallel',"$MaxJobs")
        }
        Invoke-Checked cmake $BuildArgs
        if ($RunTests) { Invoke-Checked ctest @('--test-dir',$Build,'-C','Release','--no-tests=error','--output-on-failure') }
        Push-Location (Join-Path $Repo 'servers\Turn')
        try {
            if ($RunTests) { Invoke-Checked go @('test','-mod=readonly','./...') }
            Invoke-Checked go @('build','-mod=readonly','-trimpath','-o',(Join-Path $Binaries 'lanremote-turn.exe'),'.')
        } finally { Pop-Location }
    } finally { $env:PATH = $PreviousPath }
    $ArgsForPackage.WindowsBinaries = $Binaries
}
& (Join-Path $Repo 'scripts\Package\Package-Server.ps1') @ArgsForPackage
