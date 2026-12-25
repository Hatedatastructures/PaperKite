[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Archive,
    [Parameter(Mandatory)][string]$Wix,
    [Parameter(Mandatory)][string]$FirewallExtension,
    [string]$OutputDirectory,
    [string]$UtilExtension
)

$ErrorActionPreference = 'Stop'
$Repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$Archive = (Resolve-Path -LiteralPath $Archive).Path
$Wix = (Resolve-Path -LiteralPath $Wix).Path
$FirewallExtension = (Resolve-Path -LiteralPath $FirewallExtension).Path
if ($UtilExtension) {
    $UtilExtension = (Resolve-Path -LiteralPath $UtilExtension).Path
} else {
    $SiblingUtil = Join-Path (Split-Path -Parent $FirewallExtension) 'WixToolset.Util.wixext.dll'
    $UtilExtension = if (Test-Path -LiteralPath $SiblingUtil -PathType Leaf) { $SiblingUtil }
        else { 'WixToolset.Util.wixext' }
}
if (!$OutputDirectory) { $OutputDirectory = Join-Path $Repo 'dist\windows' }
$Output = [IO.Directory]::CreateDirectory($OutputDirectory).FullName
$Stage = [IO.Directory]::CreateDirectory((Join-Path $Output ('.installer-' + [Guid]::NewGuid().ToString('N')))).FullName
try {
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [IO.Compression.ZipFile]::ExtractToDirectory($Archive, $Stage)
    $App = Join-Path $Stage 'PaperKite'
    $Executables = 'PaperKite.exe', 'PaperKiteReceiverService.exe', 'PaperKiteReceiverAgent.exe', 'paperkite-cli.exe'
    foreach ($File in $Executables + @('flutter_windows.dll', 'sha256.json', 'runtime-manifest.json')) {
        if (!(Test-Path -LiteralPath (Join-Path $App $File) -PathType Leaf)) {
            throw "The Windows Flutter release archive must contain $File."
        }
    }
    $Manifest = Get-Content -LiteralPath (Join-Path $App 'runtime-manifest.json') -Raw -Encoding UTF8 | ConvertFrom-Json
    if ($Manifest.product -cne 'PaperKite') { throw 'Expected a PaperKite release archive.' }
    $Version = $Manifest.version
    if ($Version -notmatch '^\d+\.\d+\.\d+$') { throw 'Expected the packaged client version in major.minor.patch format.' }
    $Inventory = Get-Content -LiteralPath (Join-Path $App 'sha256.json') -Raw -Encoding UTF8 | ConvertFrom-Json
    $Files = Get-ChildItem -LiteralPath $App -Recurse -File
    $Checksums = @{}
    foreach ($Entry in $Inventory) { $Checksums.Add($Entry.path, $Entry.sha256) }
    foreach ($File in $Files) {
        $Relative = $File.FullName.Substring($App.Length + 1).Replace('\', '/')
        if ($Relative -eq 'sha256.json') { continue }
        if ($File.Extension -eq '.exe' -and $Relative -notin $Executables) {
            throw "Unexpected executable in the release ZIP: $Relative."
        }
        if ($Checksums[$Relative] -ine (Get-FileHash -LiteralPath $File.FullName).Hash) {
            throw "Package checksum mismatch for $Relative."
        }
        $Checksums.Remove($Relative)
    }
    if ($Checksums.Count) { throw 'The release ZIP is missing files listed in its inventory.' }

    # MSI compares three version fields. Check the Flutter build number against the EXE separately.
    $VersionInfo = (Get-Item -LiteralPath (Join-Path $App 'PaperKite.exe')).VersionInfo
    $BinaryVersion = "$($VersionInfo.FileMajorPart).$($VersionInfo.FileMinorPart).$($VersionInfo.FileBuildPart)"
    $Pubspec = Get-Content -LiteralPath (Join-Path $Repo 'pubspec.yaml') -Raw -Encoding UTF8
    if ($Pubspec -notmatch '(?m)^version:\s*(\d+\.\d+\.\d+)(?:\+(\d+))?\s*$' -or
        $Version -ne $Matches[1] -or $Version -ne $BinaryVersion -or
        ($Matches[2] -and [int]$Matches[2] -ne $VersionInfo.FilePrivatePart)) {
        throw 'The release ZIP, PaperKite.exe and pubspec.yaml must describe the same release. Rebuild the Windows ZIP.'
    }

    # A ZIP can be supplied independently of the build. Recheck the catalog before enabling the MSI action.
    $BundleVirtualDriver = 0
    $Driver = Join-Path $App 'drivers\SudoVDA'
    if (Test-Path -LiteralPath $Driver -PathType Container) {
        $Dependencies = Get-Content -LiteralPath (Join-Path $App 'dependencies.json') -Raw -Encoding UTF8 | ConvertFrom-Json
        if ($Dependencies.virtualDisplayDriver.path -ne 'drivers/SudoVDA' -or
            (Test-Path -LiteralPath (Join-Path $Driver 'sudovda.cer'))) {
            throw 'Expected a declared SudoVDA driver package without a bundled trust certificate.'
        }
        foreach ($File in 'Install-VirtualDisplayDriver.ps1', 'drivers\SudoVDA\LICENSE.txt',
            'drivers\SudoVDA\SudoVDA.inf', 'drivers\SudoVDA\SudoVDA.dll', 'drivers\SudoVDA\sudovda.cat') {
            if (!(Test-Path -LiteralPath (Join-Path $App $File) -PathType Leaf)) { throw "Missing driver file $File." }
        }
        $Catalog = Join-Path $Driver 'sudovda.cat'
        $SignTool = (Get-Command signtool.exe -ErrorAction Stop).Source
        foreach ($Name in 'SudoVDA.inf', 'SudoVDA.dll') {
            $Report = & $SignTool verify /kp /c $Catalog (Join-Path $Driver $Name) 2>&1
            if ($LASTEXITCODE -ne 0) { throw "Windows driver signing validation failed for ${Name}. $Report" }
        }
        $BundleVirtualDriver = 1
    }
    $BundleGamepadDriver = 0
    $GpDriver = Join-Path $App 'drivers\ViGEmBus'
    if (Test-Path -LiteralPath $GpDriver -PathType Container) {
        foreach ($File in 'Install-GamepadDriver.ps1', 'drivers\ViGEmBus\vigembus.inf',
            'drivers\ViGEmBus\ViGEmBus.sys', 'drivers\ViGEmBus\ViGEmBus.cat') {
            if (!(Test-Path -LiteralPath (Join-Path $App $File) -PathType Leaf)) { throw "Missing gamepad driver file $File." }
        }
        $GpCatalog = Join-Path $GpDriver 'ViGEmBus.cat'
        $SignTool = (Get-Command signtool.exe -ErrorAction Stop).Source
        foreach ($Name in 'vigembus.inf', 'ViGEmBus.sys') {
            $Report = & $SignTool verify /kp /c $GpCatalog (Join-Path $GpDriver $Name) 2>&1
            if ($LASTEXITCODE -ne 0) { throw "Windows driver signing validation failed for ${Name}. $Report" }
        }
        $BundleGamepadDriver = 1
    }

    # 在本次 Stage 内编译原生 Win32 安装动作助手，再由 WiX Binary 嵌入 MSI。
    # 助手不进入发布 ZIP 或 Program Files；安装器只传固定的 Stop 和 Start 动作。
    $InstallerSource = Join-Path $Repo 'packaging\Windows\PaperKiteInstaller.cpp'
    if (!(Test-Path -LiteralPath $InstallerSource -PathType Leaf)) { throw 'Missing PaperKiteInstaller.cpp.' }
    $InstallerHelper = Join-Path $Stage 'PaperKiteInstaller.exe'
    $InstallerObject = Join-Path $Stage 'PaperKiteInstaller.obj'
    $Cl = (Get-Command cl.exe -ErrorAction Stop).Source
    & $Cl /nologo /std:c++20 /MT /utf-8 /EHsc /W4 /O2 /DUNICODE /D_UNICODE `
        "/Fe:$InstallerHelper" "/Fo:$InstallerObject" $InstallerSource
    if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath $InstallerHelper -PathType Leaf)) {
        throw 'The Windows installer action helper could not be compiled with cl.exe.'
    }

    $Ns = 'http://wixtoolset.org/schemas/v4/wxs'
    $Xml = [xml]"<Wix xmlns='$Ns'><Fragment /></Wix>"
    $Fragment = $Xml.DocumentElement.FirstChild
    $DirectoryRef = $Xml.CreateElement('DirectoryRef', $Ns)
    $DirectoryRef.SetAttribute('Id', 'LanRemoteInstall')
    $null = $Fragment.AppendChild($DirectoryRef)
    $Group = $Xml.CreateElement('ComponentGroup', $Ns)
    $Group.SetAttribute('Id', 'Payload')
    $null = $Fragment.AppendChild($Group)
    $Directories = @{ $App = $DirectoryRef }
    $Hasher = [Security.Cryptography.SHA256]::Create()
    try {
        function PathId([string]$Prefix, [string]$Path) {
            $Bytes = [Text.Encoding]::UTF8.GetBytes($Path.ToUpperInvariant())
            $Digest = [BitConverter]::ToString($Hasher.ComputeHash($Bytes)).Replace('-', '')
            return $Prefix + $Digest.Substring(0, 25)
        }
        foreach ($Folder in Get-ChildItem -LiteralPath $App -Recurse -Directory | Sort-Object FullName) {
            $Directory = $Xml.CreateElement('Directory', $Ns)
            $Directory.SetAttribute('Id', (PathId 'Folder' $Folder.FullName.Substring($App.Length + 1)))
            $Directory.SetAttribute('Name', $Folder.Name)
            $null = $Directories[$Folder.Parent.FullName].AppendChild($Directory)
            $Directories.Add($Folder.FullName, $Directory)
        }
        foreach ($File in $Files) {
            if ($File.DirectoryName -eq $App -and $File.Name -in $Executables) { continue }
            $Relative = $File.FullName.Substring($App.Length + 1)
            $Id = PathId 'File' $Relative
            $Component = $Xml.CreateElement('Component', $Ns)
            $Component.SetAttribute('Id', $Id)
            $Component.SetAttribute('Guid', '*')
            $Entry = $Xml.CreateElement('File', $Ns)
            $Entry.SetAttribute('Id', $Id)
            $Entry.SetAttribute('Source', $File.FullName)
            # ZIP 内的中文名保留；MSI 里改用 ASCII 安装名，避免旧版 Windows Installer 的乱码文件名。
            if ($File.DirectoryName -eq $App -and $File.Name -eq '快速开始.md') {
                $Entry.SetAttribute('Name', 'QuickStart.md')
            }
            $Entry.SetAttribute('KeyPath', 'yes')
            $null = $Component.AppendChild($Entry)
            $null = $Directories[$File.DirectoryName].AppendChild($Component)
            $Reference = $Xml.CreateElement('ComponentRef', $Ns)
            $Reference.SetAttribute('Id', $Id)
            $null = $Group.AppendChild($Reference)
        }
    } finally { $Hasher.Dispose() }
    $Payload = Join-Path $Stage 'Payload.wxs'
    $Xml.Save($Payload)
    $Name = "PaperKite-$Version-win11-x64.msi"
    $TemporaryMsi = Join-Path $Stage $Name
    # 每次构建生成独立 ProductCode，配合 MajorUpgrade(AllowSameVersionUpgrades=yes) 确保双击覆盖同版本时必然执行完整卸载替换并重启服务。
    $ProductCode = '{' + [Guid]::NewGuid().ToString('D').ToUpperInvariant() + '}'
    $Args = @('build', '-arch', 'x64', '-d', "ProductVersion=$Version", '-d', "ProductCode=$ProductCode",
        '-d', "PayloadDir=$App", '-d', "AppIcon=$(Join-Path $Repo 'windows\runner\Resources\AppIcon.ico')",
        '-d', "BundleVirtualDriver=$BundleVirtualDriver",
        '-d', "BundleGamepadDriver=$BundleGamepadDriver",
        '-d', "PaperKiteInstallerHelper=$InstallerHelper",
        '-ext', $FirewallExtension, '-ext', $UtilExtension, '-intermediateFolder', (Join-Path $Stage 'wixobj'),
        '-o', $TemporaryMsi, (Join-Path $Repo 'packaging\Windows\Receiver.wxs'), $Payload)
    if ([IO.Path]::GetExtension($Wix) -eq '.dll') { & dotnet --roll-forward Major $Wix @Args }
    else { & $Wix @Args }
    if ($LASTEXITCODE -ne 0) { throw 'Windows Installer build failed.' }
    $Hash = (Get-FileHash -LiteralPath $TemporaryMsi).Hash.ToLowerInvariant()
    $Msi = Join-Path $Output $Name
    Move-Item -Force -LiteralPath $TemporaryMsi -Destination $Msi
    "$Hash  $Name" | Set-Content -LiteralPath "$Msi.sha256" -Encoding ascii
    Write-Host "Windows installer written to $Msi"
} finally {
    $Resolved = (Resolve-Path -LiteralPath $Stage).Path
    if ((Split-Path -Parent $Resolved) -eq $Output -and (Split-Path -Leaf $Resolved) -match '^\.installer-[0-9a-f]{32}$') {
        Remove-Item -LiteralPath $Resolved -Recurse -Force
    }
}
