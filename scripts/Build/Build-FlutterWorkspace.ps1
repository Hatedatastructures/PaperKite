[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$FlutterSdk,
    [switch]$DeveloperShell,
    [switch]$RunChecks,
    [switch]$Package,
    [switch]$ReleasePackage,
    [string]$VCRedistDirectory,
    [string]$VirtualDriverDirectory,
    [ValidateSet('NMake Makefiles','Ninja')][string]$Generator = 'NMake Makefiles',
    [int]$MaxJobs = 0,
    [int]$MaxLinkJobs = 1
)

$ErrorActionPreference = 'Stop'
$Repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$App = $Repo
$Sdk = (Resolve-Path -LiteralPath $FlutterSdk).Path
$Flutter = Join-Path $Sdk 'bin\flutter.bat'
if (!(Test-Path -LiteralPath $Flutter -PathType Leaf)) { throw 'Set -FlutterSdk to the Flutter SDK root.' }
if ($VCRedistDirectory) { $VCRedistDirectory = (Resolve-Path -LiteralPath $VCRedistDirectory).Path }
if ($VirtualDriverDirectory) { $VirtualDriverDirectory = (Resolve-Path -LiteralPath $VirtualDriverDirectory).Path }
foreach ($Key in 'LR_GST_ROOT','OPENSSL_ROOT_DIR','LR_BOOST_INCLUDE') {
    $Path = [Environment]::GetEnvironmentVariable($Key)
    if (!$Path -or !(Test-Path -LiteralPath $Path -PathType Container)) { throw "Set $Key to the x64 SDK directory." }
}

function Invoke-BuildTool([string]$Tool, [string[]]$Arguments) {
    & $Tool @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Tool failed with exit code $LASTEXITCODE." }
}

$SavedAnalytics = $env:FLUTTER_SUPPRESS_ANALYTICS
$env:FLUTTER_SUPPRESS_ANALYTICS = 'true'
Push-Location $App
try {
    Invoke-BuildTool $Flutter @('pub','get')
    if ($RunChecks) {
        Invoke-BuildTool $Flutter @('analyze','--no-pub')
        Invoke-BuildTool $Flutter @('test','--no-pub')
    }
    if ($DeveloperShell) {
        if ($Generator -eq 'Ninja') {
            Get-Command cl.exe,ninja.exe -ErrorAction Stop | Out-Null
        } else {
            Get-Command cl.exe,nmake.exe -ErrorAction Stop | Out-Null
        }
        $Cmake = (Get-Command cmake -ErrorAction Stop).Source
        # Flutter writes its generated CMake inputs before it checks for a registered VS installation.
        $Output = & $Flutter build windows --config-only --release --no-pub *>&1
        $ConfigureResult = $LASTEXITCODE
        $Output | ForEach-Object { Write-Host $_ }
        $Generated = Join-Path $App 'windows\flutter\ephemeral\generated_config.cmake'
        if ($ConfigureResult -and (($Output -join [Environment]::NewLine) -notmatch 'Unable to find suitable Visual Studio toolchain' -or
                !(Test-Path -LiteralPath $Generated -PathType Leaf))) {
            throw 'Could not generate the Flutter build configuration.'
        }
        $Out = [IO.Directory]::CreateDirectory((Join-Path $Repo 'out')).FullName
        $Build = Join-Path $Out 'FlutterWindows'
        $Bundle = [IO.Path]::GetFullPath((Join-Path $Out 'FlutterBundle'))
        if ((Split-Path -LiteralPath $Bundle) -ne $Out) { throw 'Unexpected application staging directory.' }
        $ConfigureArguments = @('-S','windows','-B',$Build,'-G',$Generator,'-DCMAKE_BUILD_TYPE=Release',
            "-DCMAKE_INSTALL_PREFIX=$Bundle","-DLR_GST_ROOT=$env:LR_GST_ROOT",
            "-DLR_BOOST_INCLUDE=$env:LR_BOOST_INCLUDE","-DOPENSSL_ROOT_DIR=$env:OPENSSL_ROOT_DIR")
        if ($Generator -eq 'Ninja' -and $MaxJobs -gt 0) {
            $LinkCap = [math]::Max(1, $MaxLinkJobs)
            $ConfigureArguments += @("-DCMAKE_JOB_POOLS=compile=$MaxJobs;link=$LinkCap",
                '-DCMAKE_JOB_POOL_COMPILE=compile','-DCMAKE_JOB_POOL_LINK=link')
        }
        $Cache = Join-Path $Build 'CMakeCache.txt'
        if (Test-Path -LiteralPath $Cache -PathType Leaf)
        {
            $CachedSource = Select-String -LiteralPath $Cache -Pattern '^CMAKE_HOME_DIRECTORY:INTERNAL=' |
                Select-Object -First 1 -ExpandProperty Line
            $CachedGenerator = Select-String -LiteralPath $Cache -Pattern '^CMAKE_GENERATOR:INTERNAL=' |
                Select-Object -First 1 -ExpandProperty Line
            $ExpectedSource = [IO.Path]::GetFullPath((Join-Path $App 'windows'))
            $SourceMoved = $CachedSource -and
                -not [IO.Path]::GetFullPath($CachedSource.Substring($CachedSource.IndexOf('=') + 1)).Equals(
                    $ExpectedSource, [StringComparison]::OrdinalIgnoreCase)
            $GeneratorChanged = $CachedGenerator -and
                -not $CachedGenerator.Substring($CachedGenerator.IndexOf('=') + 1).Equals(
                    $Generator, [StringComparison]::OrdinalIgnoreCase)
            if ($SourceMoved -or $GeneratorChanged)
            {
                # A moved Flutter project or switched generator leaves the fixed build directory stale.
                $ConfigureArguments = @('--fresh') + $ConfigureArguments
            }
        }
        Invoke-BuildTool $Cmake $ConfigureArguments
        if ($Generator -eq 'Ninja') {
            # flutter_assemble unpacks flutter_windows.dll.lib without declaring it as an OUTPUT/BYPRODUCTS.
            # Populate ephemeral engine files before Ninja validates the full runner link graph.
            $AssembleArguments = @('--build',$Build,'--config','Release','--target','flutter_assemble')
            if ($MaxJobs -gt 0) { $AssembleArguments += @('--parallel',"$MaxJobs") }
            Invoke-BuildTool $Cmake $AssembleArguments
        }
        $BuildArguments = @('--build',$Build,'--config','Release')
        if ($Generator -eq 'Ninja' -and $MaxJobs -gt 0) {
            $BuildArguments += @('--parallel',"$MaxJobs")
        }
        Invoke-BuildTool $Cmake $BuildArguments
        Invoke-BuildTool $Cmake @('--install',$Build,'--config','Release','--prefix',$Bundle)
    } else {
        Invoke-BuildTool $Flutter @('build','windows','--release','--no-pub')
        $Bundle = Join-Path $App 'build\windows\x64\runner\Release'
    }
    if ($Package -or $ReleasePackage) {
        $PackageArgs = @{
            ApplicationDirectory = $Bundle
            FlutterSdk = $Sdk
            VCRedistDirectory = $VCRedistDirectory
            VirtualDriverDirectory = $VirtualDriverDirectory
            OutputDirectory = if ($ReleasePackage) { Join-Path $Repo 'dist\windows' } else { Join-Path $Repo 'out\flutter-release' }
            ReleasePackage = $ReleasePackage
        }
        & (Join-Path $Repo 'scripts\Package\Package-Windows.ps1') @PackageArgs
    }
} finally {
    Pop-Location
    $env:FLUTTER_SUPPRESS_ANALYTICS = $SavedAnalytics
}
