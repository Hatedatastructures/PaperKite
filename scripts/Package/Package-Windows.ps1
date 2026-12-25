[CmdletBinding()]
param(
    [string]$OutputDirectory,
    [string]$VCRedistDirectory,
    [string]$ApplicationDirectory,
    [string]$FlutterSdk,
    [string]$VirtualDriverDirectory,
    [string]$GamepadDriverDirectory,
    [switch]$ReleasePackage
)

$ErrorActionPreference = 'Stop'
if (!$ApplicationDirectory -or !$FlutterSdk) {
    throw 'Pass -ApplicationDirectory <Flutter Release bundle> and -FlutterSdk <path>, or use Build-FlutterWorkspace.ps1 -FlutterSdk <path> -ReleasePackage.'
}
$Repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$Layout = Join-Path $Repo 'packaging\Windows'
$Manifest = Get-Content (Join-Path $Layout 'runtime-manifest.json') -Raw | ConvertFrom-Json
$App = (Resolve-Path -LiteralPath $ApplicationDirectory).Path
$Gst = $env:LR_GST_ROOT
$Executables = 'PaperKite.exe', 'PaperKiteReceiverService.exe', 'PaperKiteReceiverAgent.exe', 'paperkite-cli.exe'
foreach ($Executable in $Executables) {
    if (!(Test-Path -LiteralPath (Join-Path $App $Executable) -PathType Leaf)) {
        throw "Missing $Executable. Build the Release Flutter desktop application before packaging."
    }
}
$VersionInfo = (Get-Item -LiteralPath (Join-Path $App 'PaperKite.exe')).VersionInfo
$DesktopVersion = "$($VersionInfo.FileMajorPart).$($VersionInfo.FileMinorPart).$($VersionInfo.FileBuildPart)"
if ($DesktopVersion -eq '0.0.0') { throw 'The Flutter executable has no release version.' }
if (!(Test-Path -LiteralPath (Join-Path $App 'flutter_windows.dll') -PathType Leaf) -or
    !(Test-Path -LiteralPath (Join-Path $App 'data\flutter_assets\NOTICES.Z') -PathType Leaf)) {
    throw 'Staged Flutter engine and application notices are required.'
}
if (!$Gst) { throw 'Set LR_GST_ROOT to the GStreamer MSVC x64 SDK.' }
$Gst = (Resolve-Path -LiteralPath $Gst).Path
$Openssl = (Resolve-Path -LiteralPath $env:OPENSSL_ROOT_DIR).Path
$Boost = (Resolve-Path -LiteralPath $env:LR_BOOST_INCLUDE).Path
$OpensslVersion = (Select-String -LiteralPath (Join-Path $Openssl 'include\openssl\opensslv.h') -Pattern '^\s*#\s*define\s+OPENSSL_VERSION_STR\s+"([^"]+)"').Matches.Groups[1].Value
if ([version]$OpensslVersion -lt [version]$Manifest.tls.minimumVersion) {
    throw "Build this release with the OpenSSL $($Manifest.tls.minimumVersion) LTS security update or later."
}
if (!$VCRedistDirectory -and $env:VCToolsRedistDir) {
    $VCRedistDirectory = Join-Path $env:VCToolsRedistDir 'x64\Microsoft.VC143.CRT'
}
if (!$VCRedistDirectory -or !(Test-Path (Join-Path $VCRedistDirectory 'msvcp140.dll'))) {
    throw 'Set -VCRedistDirectory to the x64 Microsoft.VC143.CRT redistributable directory.'
}
$Dumpbin = (Get-Command dumpbin.exe -ErrorAction Stop).Source
$Inspection = & (Join-Path $Gst 'bin\gst-inspect-1.0.exe') --version
if ($LASTEXITCODE -ne 0) { throw 'Could not read the GStreamer SDK version.' }
$GstVersion = ($Inspection | Select-String '^GStreamer\s+(.+)$').Matches.Groups[1].Value
if ($GstVersion -ne $Manifest.media.version) {
    throw "GStreamer $($Manifest.media.version) is required for this release manifest. The SDK reports $GstVersion."
}

if (!$OutputDirectory) { $OutputDirectory = Join-Path $Repo 'dist\windows' }
New-Item -ItemType Directory -Force -Path $OutputDirectory | Out-Null
$Output = (Resolve-Path -LiteralPath $OutputDirectory).Path
$Stage = New-Item -ItemType Directory -Path (Join-Path $Output ('.stage-' + [guid]::NewGuid().ToString('N')))
$Package = New-Item -ItemType Directory -Path (Join-Path $Stage.FullName 'PaperKite')
$PackageRoot = $Package.FullName

function Copy-File([string]$Source, [string]$Relative) {
    $Target = Join-Path $PackageRoot $Relative
    [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($Target)) | Out-Null
    Copy-Item -LiteralPath $Source -Destination $Target
}

function Copy-SudoVdaPackage([string]$Source) {
    $Destination = 'drivers\SudoVDA'
    # Only ship the signed payload and its license. Never distribute a local trust certificate.
    foreach ($Name in 'SudoVDA.inf', 'SudoVDA.dll', 'sudovda.cat', 'LICENSE.txt') {
        Copy-File (Join-Path $Source $Name) (Join-Path $Destination $Name)
    }
    $Driver = Join-Path $PackageRoot $Destination
    $Inf = Join-Path $Driver 'SudoVDA.inf'
    $Catalog = Join-Path $Driver 'sudovda.cat'
    $Definition = Get-Content -LiteralPath $Inf -Raw
    if ($Definition -notmatch '(?im)^\s*[^;\r\n]+,\s*root\\sudomaker\\sudovda\s*$' -or
        $Definition -notmatch '(?im)^\s*CatalogFile(?:\.NTamd64)?\s*=\s*SudoVDA\.cat\s*$' -or
        $Definition -notmatch '(?im)^\[[^\]\r\n]+\.NTamd64(?:\.[^\]\r\n]+)?\]') {
        throw 'Expected the x64 SudoVDA driver package for ROOT\SUDOMAKER\SUDOVDA.'
    }
    $Signature = Get-AuthenticodeSignature -LiteralPath $Catalog
    if ($Signature.Status -ne 'Valid' -or !$Signature.SignerCertificate) {
        throw "Windows cannot trust the SudoVDA catalog: $($Signature.StatusMessage)"
    }
    $SignTool = (Get-Command signtool.exe -ErrorAction Stop).Source
    foreach ($Name in 'SudoVDA.inf', 'SudoVDA.dll') {
        $Report = & $SignTool verify /kp /c $Catalog (Join-Path $Driver $Name) 2>&1
        if ($LASTEXITCODE -ne 0) { throw "The driver catalog does not pass Windows driver signing validation for ${Name}. $Report" }
    }
    [ordered]@{ path = 'drivers/SudoVDA'; catalogSigner = $Signature.SignerCertificate.Subject; bundledCertificate = $false }
}

try {
    # Incremental Flutter installs leave old executables and scripts in the bundle.
    $IgnoredExtensions = '.pdb', '.lib', '.exp', '.recipe', '.iobj', '.ipdb', '.appxrecipe', '.map', '.ps1'
    foreach ($File in Get-ChildItem -LiteralPath $App -File -Recurse) {
        if ($File.Extension -in $IgnoredExtensions) { continue }
        $Relative = $File.FullName.Substring($App.Length + 1)
        if ($Relative -like 'drivers\SudoVDA\*') { continue }
        if ($File.Extension -eq '.exe' -and $Relative -notin $Executables) { continue }
        Copy-File $File.FullName $Relative
    }
    foreach ($Plugin in $Manifest.media.plugins) {
        Copy-File (Join-Path $Gst "lib\gstreamer-1.0\$Plugin") "gstreamer\lib\gstreamer-1.0\$Plugin"
    }
    foreach ($Runtime in Get-ChildItem -LiteralPath $VCRedistDirectory -Filter '*.dll' -File) {
        Copy-File $Runtime.FullName $Runtime.Name
    }

    $GstBinaries = [Collections.Generic.List[string]]::new()
    $Imports = [Collections.Generic.List[object]]::new()
    $Pending = [Collections.Generic.Queue[IO.FileInfo]]::new()
    foreach ($File in Get-ChildItem -LiteralPath $PackageRoot -Recurse -File) {
        if ($File.Extension -in '.exe', '.dll') { $Pending.Enqueue($File) }
    }

    # Resolve GStreamer and TLS imports transitively.
    while ($Pending.Count -gt 0) {
        $Binary = $Pending.Dequeue()
        $Report = & $Dumpbin /nologo /dependents $Binary.FullName
        if ($LASTEXITCODE) { throw "Could not inspect dependencies of $($Binary.Name)." }
        $Dependencies = @($Report | ForEach-Object {
            if ($_ -match '^\s+([A-Za-z0-9_.+-]+\.dll)\s*$') { $Matches[1] }
        } | Sort-Object -Unique)
        if ($Binary.Name -eq 'PaperKite.exe' -and
            ('libssl-3-x64.dll' -notin $Dependencies -or 'libcrypto-3-x64.dll' -notin $Dependencies)) {
            throw 'Build PaperKite with the shared MSVC x64 OpenSSL libraries.'
        }
        foreach ($Dependency in $Dependencies) {
            $Staged = Join-Path $PackageRoot $Dependency
            if ((Test-Path -LiteralPath $Staged) -or $Dependency -match '^(api-ms-|ext-ms-)') { continue }

            $Candidate = Join-Path $Gst "bin\$Dependency"
            if ($Dependency -match '^lib(crypto|ssl)-') {
                $Candidate = Join-Path $Openssl "bin\$Dependency"
                if (!(Test-Path -LiteralPath $Candidate -PathType Leaf)) {
                    throw "OpenSSL is missing the shared x64 library $Dependency."
                }
            }
            if (Test-Path -LiteralPath $Candidate -PathType Leaf) {
                Copy-File $Candidate $Dependency
                if ($Dependency -notmatch '^lib(crypto|ssl)-') { $GstBinaries.Add($Dependency) }
                $Pending.Enqueue((Get-Item -LiteralPath $Staged))
                continue
            }
            if ($Dependency -match '^(msvcp140|vcruntime140|vccorlib140|concrt140|vcomp140)' -or
                !(Test-Path -LiteralPath (Join-Path $env:SystemRoot "System32\$Dependency"))) {
                throw "$($Binary.Name) depends on a DLL absent from the package and Windows System32 ($Dependency)."
            }
        }
        $Imports.Add([ordered]@{
            path = $Binary.FullName.Substring($PackageRoot.Length + 1).Replace('\','/')
            imports = $Dependencies
        })
    }

    Copy-File (Join-Path $Boost 'LICENSE_1_0.txt') 'licenses\Boost-LICENSE_1_0.txt'
    $GstLicenses = @('gstreamer-1.0','gst-plugins-base-1.0','gst-plugins-bad-1.0','gst-plugins-rs',
        'glib','libffi','libnice','libsrtp','openh264','opus','orc','pcre2','proxy-libintl','zlib')
    foreach ($Notice in $GstLicenses) {
        $Directory = Join-Path $Gst "share\licenses\$Notice"
        foreach ($File in Get-ChildItem -LiteralPath $Directory -File) {
            Copy-File $File.FullName "licenses\gstreamer\$Notice\$($File.Name)"
        }
    }
    $OpensslLicense = Join-Path $Openssl 'LICENSE.txt'
    if (Test-Path -LiteralPath $OpensslLicense) {
        Copy-File $OpensslLicense 'licenses\OpenSSL-LICENSE.txt'
    } else {
        Copy-File (Join-Path $Openssl 'share\licenses\openssl\Apache-2.0.txt') 'licenses\OpenSSL-LICENSE.txt'
    }

    $FlutterVersion = Get-Content -LiteralPath (Join-Path $FlutterSdk 'bin\cache\flutter.version.json') -Raw | ConvertFrom-Json
    Copy-File (Join-Path $FlutterSdk 'LICENSE') 'licenses\Flutter-LICENSE.txt'
    Copy-File (Join-Path $FlutterSdk 'bin\cache\artifacts\engine\windows-x64-release\license.windows_flutter.md') 'licenses\Flutter-Windows-Engine.md'
    $Manifest.version = $DesktopVersion
    $Manifest | ConvertTo-Json -Depth 9 |
        Set-Content -LiteralPath (Join-Path $PackageRoot 'runtime-manifest.json') -Encoding utf8
    Copy-File (Join-Path $Layout 'THIRD-PARTY-NOTICES.md') 'THIRD-PARTY-NOTICES.md'
    Copy-File (Join-Path $Repo 'QuickStart.md') '快速开始.md'
    $QuirksFile = Join-Path $Layout 'codec_quirks.json'
    if (Test-Path -LiteralPath $QuirksFile -PathType Leaf) {
        Copy-File $QuirksFile 'codec_quirks.json'
    }
    # 现有自动化仍可使用仓库中的脚本入口，交付包内使用产品名。
    Copy-File (Join-Path $Repo 'scripts\Deploy\Set-LanRemoteFirewall.ps1') 'Set-PaperKiteFirewall.ps1'
    Copy-File (Join-Path $Repo 'scripts\Deploy\Install-LanRemoteService.ps1') 'Install-PaperKiteService.ps1'
    $DaemonDex = Join-Path $Repo 'android\app\src\main\assets\phone_host_daemon.dex'
    if (Test-Path -LiteralPath $DaemonDex -PathType Leaf) {
        Copy-File $DaemonDex 'phone_host_daemon.dex'
    }

    $VcRuntimeVersion = (Get-Item -LiteralPath (Join-Path $VCRedistDirectory 'msvcp140.dll')).VersionInfo.FileVersion
    $BoostVersion = (Select-String -LiteralPath (Join-Path $Boost 'boost\version.hpp') -Pattern '^#define BOOST_LIB_VERSION "([^"]+)"').Matches.Groups[1].Value.Replace('_','.')
    $Dependencies = [ordered]@{
        architecture = 'x64'
        version = $DesktopVersion
        gstreamerVersion = $GstVersion
        gstreamerRuntimeDlls = @($GstBinaries | Sort-Object)
        gstreamerPluginDlls = $Manifest.media.plugins
        openSSLVersion = $OpensslVersion
        boostVersion = $BoostVersion
        visualCRuntimeVersion = $VcRuntimeVersion
        binaryImports = $Imports
        flutter = [ordered]@{
            framework = $FlutterVersion.frameworkVersion
            engine = $FlutterVersion.engineRevision
            dart = $FlutterVersion.dartSdkVersion
        }
    }
    if ($VirtualDriverDirectory) {
        $Dependencies['virtualDisplayDriver'] = Copy-SudoVdaPackage (Resolve-Path -LiteralPath $VirtualDriverDirectory).Path
        Copy-File (Join-Path $Repo 'scripts\Deploy\Install-VirtualDisplayDriver.ps1') 'Install-VirtualDisplayDriver.ps1'
    }
    if ($GamepadDriverDirectory) {
        $GpSource = (Resolve-Path -LiteralPath $GamepadDriverDirectory).Path
        $GpDest = 'drivers\ViGEmBus'
        foreach ($Name in 'vigembus.inf', 'ViGEmBus.sys', 'ViGEmBus.cat') {
            Copy-File (Join-Path $GpSource $Name) (Join-Path $GpDest $Name)
        }
        $GpCat = Join-Path $PackageRoot (Join-Path $GpDest 'ViGEmBus.cat')
        $GpSig = Get-AuthenticodeSignature -LiteralPath $GpCat
        if ($GpSig.Status -ne 'Valid') {
            throw "Windows cannot trust the ViGEmBus catalog: $($GpSig.StatusMessage)"
        }
        $SignTool = (Get-Command signtool.exe -ErrorAction Stop).Source
        foreach ($Name in 'vigembus.inf', 'ViGEmBus.sys') {
            $Report = & $SignTool verify /kp /c $GpCat (Join-Path $PackageRoot (Join-Path $GpDest $Name)) 2>&1
            if ($LASTEXITCODE -ne 0) { throw "ViGEmBus signing validation failed for ${Name}. $Report" }
        }
        Copy-File (Join-Path $Repo 'scripts\Deploy\Install-GamepadDriver.ps1') 'Install-GamepadDriver.ps1'
        $Dependencies['gamepadDriver'] = [ordered]@{ path = 'drivers/ViGEmBus'; catalogSigner = $GpSig.SignerCertificate.Subject }
    }
    $Dependencies | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $PackageRoot 'dependencies.json') -Encoding utf8
    $Inventory = foreach ($File in Get-ChildItem -LiteralPath $PackageRoot -Recurse -File | Sort-Object FullName) {
        [ordered]@{
            path = $File.FullName.Substring($PackageRoot.Length + 1).Replace('\','/')
            sha256 = (Get-FileHash -LiteralPath $File.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
        }
    }
    ConvertTo-Json -InputObject @($Inventory) -Depth 3 |
        Set-Content -LiteralPath (Join-Path $PackageRoot 'sha256.json') -Encoding utf8

    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $Variant = if (!$ReleasePackage) { '-flutter-preview' } else { '' }
    $ArchiveName = "PaperKite-$DesktopVersion$Variant-win11-x64.zip"
    $TemporaryZip = Join-Path $Stage.FullName $ArchiveName
    [IO.Compression.ZipFile]::CreateFromDirectory($PackageRoot, $TemporaryZip, [IO.Compression.CompressionLevel]::Optimal, $true)
    $Archive = Join-Path $Output $ArchiveName
    $Checksum = (Get-FileHash -LiteralPath $TemporaryZip -Algorithm SHA256).Hash.ToLowerInvariant()
    Move-Item -LiteralPath $TemporaryZip -Destination $Archive -Force
    "$Checksum  $ArchiveName" | Set-Content -LiteralPath "$Archive.sha256" -Encoding ascii
    Write-Host "Windows x64 release written to $Archive"
    Write-Host "SHA-256 $Checksum"
} finally {
    $StagingPath = (Resolve-Path -LiteralPath $Stage.FullName).Path
    if ((Split-Path -LiteralPath $StagingPath) -eq $Output -and $Stage.Name -match '^\.stage-[0-9a-f]{32}$') {
        Remove-Item -LiteralPath $StagingPath -Recurse -Force
    }
}
