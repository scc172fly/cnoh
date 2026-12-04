param(
    [string]$ToolRoot = '',
    [string]$Target = 'NoH',
    [string]$BuildRoot = '',
    [switch]$ConfigureOnly
)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
. (Join-Path $PSScriptRoot 'toolchain.ps1')
$projectRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
if (-not $ToolRoot) { $ToolRoot = Join-Path $projectRoot '.local' }
if (-not $BuildRoot) { $BuildRoot = Join-Path $projectRoot '.local\build\win64' }
$logRoot = Join-Path $projectRoot '.local\logs'
New-Item -ItemType Directory -Path $logRoot -Force | Out-Null

function Find-CnohTool([string]$RelativePath, [string]$CommandName) {
    $candidate = Join-Path $ToolRoot $RelativePath
    if (Test-Path -LiteralPath $candidate) { return $candidate }
    $command = Get-Command $CommandName -ErrorAction SilentlyContinue
    if ($command) { return $command.Source }
    throw "Cannot find $CommandName. Supply -ToolRoot or install it on PATH."
}
$cmakeExe = Find-CnohTool "tools\$cnohCmakeFolder\bin\cmake.exe" 'cmake'
$ninjaExe = Find-CnohTool "tools\$cnohNinjaFolder\ninja.exe" 'ninja'
$vcpkgRoot = Join-Path $ToolRoot 'tools\vcpkg'
if (-not (Test-Path -LiteralPath (Join-Path $vcpkgRoot 'vcpkg.exe'))) { $vcpkgRoot = $env:VCPKG_ROOT }
if (-not $vcpkgRoot -or -not (Test-Path -LiteralPath (Join-Path $vcpkgRoot 'vcpkg.exe'))) {
    throw 'Cannot find vcpkg. Supply -ToolRoot or set VCPKG_ROOT.'
}
$msvc = Find-CnohMsvc
if (!$msvc) { throw 'MSVC v143 is required. Run Build-Run-cNoH.cmd to prepare the build dependencies.' }
$vsRoot = $msvc.Root
$toolsetVersion = ($msvc.Version.Split('.')[0..1] -join '.')
$compilerEntry = Join-Path $PSScriptRoot 'enter-msvc.cmd'
$compilerCommand = 'call "' + $compilerEntry + '" "' + $vsRoot + '" "' + $toolsetVersion + '"'
$compilerEnvironment = & $env:ComSpec /d /c $compilerCommand
if ($LASTEXITCODE -ne 0) { throw 'MSVC environment initialization failed.' }
foreach ($entry in $compilerEnvironment) {
    if ($entry -match '^([^=]+)=(.*)$') {
        [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], 'Process')
    }
}
$env:PATH = (Split-Path $cmakeExe) + ';' + (Split-Path $ninjaExe) + ';' + $env:PATH
$gitDirectory = Join-Path $ToolRoot 'tools\mingit\cmd'
if (Test-Path -LiteralPath (Join-Path $gitDirectory 'git.exe') -PathType Leaf) {
    $env:PATH = "$gitDirectory;$env:PATH"
}
$env:VCPKG_ROOT = $vcpkgRoot
$env:VCPKG_DOWNLOADS = Join-Path $ToolRoot 'cache\downloads'
$env:VCPKG_DEFAULT_BINARY_CACHE = Join-Path $ToolRoot 'cache\binaries'
$env:VCPKG_VISUAL_STUDIO_PATH = $vsRoot
$env:VCPKG_DISABLE_METRICS = '1'
$env:VSLANG = '2052'
foreach ($directory in @($env:VCPKG_DOWNLOADS, $env:VCPKG_DEFAULT_BINARY_CACHE)) {
    New-Item -ItemType Directory -Path $directory -Force | Out-Null
}
Write-Output "cNoH source: $projectRoot"
Write-Output "Build directory: $BuildRoot"
Write-Output "MSVC toolset: $env:VCToolsVersion"
$configureArguments = @(
    '-S', $projectRoot, '-B', $BuildRoot, '-G', 'Ninja',
    "-DCMAKE_MAKE_PROGRAM=$ninjaExe",
    "-DCMAKE_TOOLCHAIN_FILE=$vcpkgRoot/scripts/buildsystems/vcpkg.cmake",
    "-DCMAKE_USER_MAKE_RULES_OVERRIDE=$projectRoot/cmake/msvc-include-prefix.cmake",
    "-DCMAKE_PROJECT_INCLUDE=$projectRoot/cmake/windows-resources.cmake",
    '-DCMAKE_BUILD_TYPE=RelWithDebInfo',
    '-DCMAKE_CXX_FLAGS=/DWIN32 /D_WINDOWS /DUNICODE /D_UNICODE /EHsc /FIfunctional /D_CRT_RAND_S= /U_HAS_DEPRECATED_ALLOCATOR_MEMBERS /D_HAS_DEPRECATED_ALLOCATOR_MEMBERS=0',
    '-DVCPKG_TARGET_TRIPLET=x64-windows', '-DVCPKG_HOST_TRIPLET=x64-windows',
    "-DVCPKG_OVERLAY_TRIPLETS=$projectRoot/cmake/triplets",
    '-DK2_NOVID=OFF', '-DK2_NOSOUND=OFF'
)
function Invoke-CnohCMake([string[]]$CmakeArguments, [string]$LogFile) {
    # Windows PowerShell can emit native stderr as error records even when CMake succeeds.
    $ErrorActionPreference = 'Continue'
    & $cmakeExe @CmakeArguments 2>&1 | ForEach-Object { [string]$_ } | Tee-Object -FilePath (Join-Path $logRoot $LogFile)
    if ($LASTEXITCODE -ne 0) { throw "CMake exited with code $LASTEXITCODE. See .local/logs/$LogFile." }
}

Invoke-CnohCMake $configureArguments 'configure.log'
if ($ConfigureOnly) { return }
$parallelJobs = [Math]::Min(8, [Environment]::ProcessorCount)
$buildArguments = @('--build', $BuildRoot, '--target', $Target, '--parallel', $parallelJobs, '--', '-k', '0')
Invoke-CnohCMake $buildArguments 'build.log'
Write-Output "Build succeeded: $Target"
