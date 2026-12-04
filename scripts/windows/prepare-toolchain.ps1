param([Parameter(Mandatory = $true)][string]$ToolRoot)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'toolchain.ps1')
$projectRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$toolsDirectory = Join-Path $ToolRoot 'tools'
$bootstrapCache = Join-Path $ToolRoot 'cache\bootstrap'
New-Item -ItemType Directory -Path $toolsDirectory, $bootstrapCache -Force | Out-Null
[Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12

function Save-CnohDownload([string]$Url, [string]$Destination, [string]$Sha256) {
    if ((Test-Path -LiteralPath $Destination -PathType Leaf) -and
        (!$Sha256 -or (Get-FileHash -LiteralPath $Destination -Algorithm SHA256).Hash -eq $Sha256)) { return }

    $partial = "$Destination.partial"
    $progressPreference = 'SilentlyContinue'
    $curl = Get-Command curl.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    for ($attempt = 1; $attempt -le 3; $attempt++) {
        try {
            Write-Host "Downloading $([IO.Path]::GetFileName($Destination))"
            if ($curl) {
                & $curl.Source --fail --location --silent --show-error --connect-timeout 15 --max-time 900 --speed-limit 1024 --speed-time 60 --output $partial $Url
                if ($LASTEXITCODE -ne 0) { throw "Download failed for $Url (curl exit $LASTEXITCODE)" }
            } else {
                Invoke-WebRequest -Uri $Url -UseBasicParsing -OutFile $partial -TimeoutSec 900
            }
            if ($Sha256 -and (Get-FileHash -LiteralPath $partial -Algorithm SHA256).Hash -ne $Sha256) {
                throw "Checksum mismatch for $Url"
            }
            Move-Item -LiteralPath $partial -Destination $Destination -Force
            return
        } catch {
            if ($attempt -eq 3) { throw }
            Write-Warning "Download attempt $attempt failed. Retrying. $($_.Exception.Message)"
            Start-Sleep -Seconds 2
        }
    }
}

function Move-CnohPreparedTool([string]$Staged, [string]$Destination) {
    if (Test-Path -LiteralPath $Destination) {
        $previous = Join-Path $bootstrapCache ("incomplete-" + [IO.Path]::GetFileName($Destination) + "-" + [guid]::NewGuid())
        [IO.Directory]::Move($Destination, $previous)
    }
    [IO.Directory]::Move($Staged, $Destination)
}

function Install-CnohArchive($Package) {
    $destination = Join-Path $toolsDirectory $Package.Folder
    if (Test-Path -LiteralPath (Join-Path $destination $Package.Executable) -PathType Leaf) { return }

    $zip = Join-Path $bootstrapCache $Package.Archive
    Save-CnohDownload $Package.Url $zip $Package.Sha256
    $staging = Join-Path $bootstrapCache ("extract-" + [guid]::NewGuid())
    Expand-Archive -LiteralPath $zip -DestinationPath $staging
    $unpacked = $staging
    if ($Package.ArchiveRoot) { $unpacked = Join-Path $staging $Package.ArchiveRoot }
    if (!(Test-Path -LiteralPath (Join-Path $unpacked $Package.Executable) -PathType Leaf)) {
        throw "Expected executable missing from $($Package.Archive)"
    }
    Move-CnohPreparedTool $unpacked $destination
    if ($unpacked -ne $staging -and !(Get-ChildItem -LiteralPath $staging -Force | Select-Object -First 1)) {
        [IO.Directory]::Delete($staging)
    }
}

$cmakeReleaseSeries = ([version]$cnohCmakeVersion).ToString(2)
Install-CnohArchive @{
    Folder = $cnohCmakeFolder
    Archive = "$cnohCmakeFolder.zip"
    ArchiveRoot = $cnohCmakeFolder
    Executable = 'bin\cmake.exe'
    Url = "https://cmake.org/files/v$cmakeReleaseSeries/$cnohCmakeFolder.zip"
    Sha256 = '13d1a463d7130df5339baedd63d8ae990aaf385062b2f42f372796143ae94086'
}
Install-CnohArchive @{
    Folder = $cnohNinjaFolder
    Archive = "$cnohNinjaFolder-win.zip"
    Executable = 'ninja.exe'
    Url = "https://github.com/ninja-build/ninja/releases/download/v$cnohNinjaVersion/ninja-win.zip"
    Sha256 = '07fc8261b42b20e71d1720b39068c2e14ffcee6396b76fb7a795fb460b78dc65'
}

$portableGit = Join-Path $toolsDirectory 'mingit\cmd\git.exe'
$git = Get-Command git.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
if (!$git) {
    Install-CnohArchive @{
        Folder = 'mingit'
        Archive = 'MinGit-2.56.1.2-64-bit.zip'
        Executable = 'cmd\git.exe'
        Url = 'https://github.com/git-for-windows/git/releases/download/v2.56.1.windows.2/MinGit-2.56.1.2-64-bit.zip'
        Sha256 = 'e9a9cad9be796c049d2bf709aadb728d85615011675b8e0c67548bda66f30d28'
    }
    $env:PATH = "$(Split-Path $portableGit);$env:PATH"
    $git = Get-Command git.exe -CommandType Application | Select-Object -First 1
}

function Test-CnohVcpkg([string]$Directory, [string]$Baseline) {
    if (!(Test-Path -LiteralPath (Join-Path $Directory '.git')) -or
        !(Test-Path -LiteralPath (Join-Path $Directory 'vcpkg.exe') -PathType Leaf) -or
        !(Test-Path -LiteralPath (Join-Path $Directory 'scripts\buildsystems\vcpkg.cmake') -PathType Leaf)) { return $false }
    $ErrorActionPreference = 'Continue'
    $isShallow = & $git.Source -C $Directory rev-parse --is-shallow-repository 2>$null
    if ($LASTEXITCODE -ne 0 -or $isShallow -ne 'false') { return $false }
    & $git.Source -C $Directory cat-file -e "$($Baseline):versions/baseline.json" 2>$null
    return $LASTEXITCODE -eq 0
}

$manifest = Get-Content -LiteralPath (Join-Path $projectRoot 'vcpkg.json') -Raw | ConvertFrom-Json
$baseline = $manifest.'builtin-baseline'
if ($baseline -notmatch '\A[0-9a-f]{40}\z') { throw 'vcpkg.json must specify a full builtin-baseline commit.' }
$vcpkg = Join-Path $toolsDirectory 'vcpkg'
if (!(Test-CnohVcpkg $vcpkg $baseline)) {
    Write-Host 'Preparing vcpkg'
    $vcpkgRevision = '8f363bdc11359ede4bc51e5eb32a2617538049c8'
    $staging = Join-Path $bootstrapCache ("vcpkg-" + [guid]::NewGuid())
    & $git.Source init -q $staging
    if ($LASTEXITCODE -ne 0) { throw 'Could not initialize vcpkg.' }
    # Versioned ports can use trees outside the pinned checkouts. Fetch the history that contains them.
    & $git.Source -C $staging fetch -q --no-tags https://github.com/microsoft/vcpkg.git $vcpkgRevision $baseline
    if ($LASTEXITCODE -ne 0) { throw 'Could not fetch vcpkg and the project dependency baseline.' }
    & $git.Source -C $staging checkout -q --detach $vcpkgRevision
    if ($LASTEXITCODE -ne 0) { throw 'Could not check out the pinned vcpkg revision.' }
    $vcpkgBinaryUrl = 'https://github.com/microsoft/vcpkg-tool/releases/download/2026-10-29/vcpkg.exe'
    $vcpkgBinarySha256 = '191ee64b0887af80aad3eff6c5e888ab733d3ef2182885ed4747b4574c201834'
    Save-CnohDownload $vcpkgBinaryUrl (Join-Path $staging 'vcpkg.exe') $vcpkgBinarySha256
    New-Item -ItemType File -Path (Join-Path $staging 'vcpkg.disable-metrics') -Force | Out-Null
    if (!(Test-CnohVcpkg $staging $baseline)) {
        throw 'vcpkg bootstrapping failed.'
    }
    Move-CnohPreparedTool $staging $vcpkg
}

if (!(Find-CnohMsvc) -or !(Test-CnohWindowsSdk)) {
    Write-Host 'Preparing Visual Studio 2022 Build Tools and the Windows SDK. Windows may request administrator approval.'
    $installer = Join-Path $bootstrapCache 'vs_BuildTools.exe'
    Save-CnohDownload 'https://aka.ms/vs/17/release/vs_BuildTools.exe' $installer
    $signature = Get-AuthenticodeSignature -LiteralPath $installer
    if ($signature.Status -ne 'Valid' -or $signature.SignerCertificate.Subject -notmatch '(^|,\s*)O=Microsoft Corporation(,|$)') {
        throw 'Could not verify the Microsoft signature on the Visual Studio installer.'
    }
    $installerArguments = @('--wait', '--passive', '--norestart',
        '--add', 'Microsoft.VisualStudio.Workload.VCTools',
        '--add', 'Microsoft.VisualStudio.Component.VC.Tools.x86.x64',
        '--add', 'Microsoft.VisualStudio.Component.Windows11SDK.26100')
    if (Test-Path -LiteralPath $cnohVswhere -PathType Leaf) {
        $existingBuildTools = & $cnohVswhere -latest -version '[17.0,18.0)' -products Microsoft.VisualStudio.Product.BuildTools -property installationPath
        if ($LASTEXITCODE -ne 0) { throw 'Could not query the existing Visual Studio Build Tools installation.' }
        if ($existingBuildTools) { $installerArguments = @('modify', '--installPath', '"' + $existingBuildTools + '"') + $installerArguments }
    }
    $setup = Start-Process -FilePath $installer -Verb RunAs -ArgumentList $installerArguments -Wait -PassThru
    if ($setup.ExitCode -eq 3010) { throw 'Build Tools installed. Restart Windows, then run Build-Run-cNoH.cmd again.' }
    if ($setup.ExitCode -ne 0) { throw "The Visual Studio Build Tools installer exited with code $($setup.ExitCode)." }
    if (!(Find-CnohMsvc) -or !(Test-CnohWindowsSdk)) { throw 'MSVC v143 or the Windows SDK is still unavailable after setup.' }
}

Write-Host "Build dependencies are ready in $ToolRoot"
