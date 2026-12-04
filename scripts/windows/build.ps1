param(
    [string]$ToolRoot = '',
    [string]$Target = 'NoH',
    [string]$BuildRoot = '',
    [switch]$ConfigureOnly
)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$projectRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
if (-not $ToolRoot) { $ToolRoot = Join-Path (Split-Path $projectRoot) '_local' }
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
$cmakeExe = Find-CnohTool 'tools\cmake-3.31.10-windows-x86_64\bin\cmake.exe' 'cmake'
$ninjaExe = Find-CnohTool 'tools\ninja-1.13.2\ninja.exe' 'ninja'
$vcpkgRoot = Join-Path $ToolRoot 'tools\vcpkg'
if (-not (Test-Path -LiteralPath (Join-Path $vcpkgRoot 'vcpkg.exe'))) { $vcpkgRoot = $env:VCPKG_ROOT }
if (-not $vcpkgRoot -or -not (Test-Path -LiteralPath (Join-Path $vcpkgRoot 'vcpkg.exe'))) {
    throw 'Cannot find vcpkg. Supply -ToolRoot or set VCPKG_ROOT.'
}
$vswhere = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path -LiteralPath $vswhere)) { throw 'Visual Studio Installer/vswhere.exe is required.' }
$vsRoot = (& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1)
if (-not $vsRoot) { throw 'Install Visual Studio C++ tools and the MSVC v143 toolset.' }
$toolset = Get-ChildItem -LiteralPath (Join-Path $vsRoot 'VC\Tools\MSVC') -Directory |
    Where-Object { $_.Name -match '^14\.[34]\d\.' } | Sort-Object Name -Descending | Select-Object -First 1
if (-not $toolset) { throw 'MSVC v143 is required (14.3x or 14.4x).' }
$toolsetVersion = ($toolset.Name.Split('.')[0..1] -join '.')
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
& $cmakeExe @configureArguments 2>&1 | Tee-Object -FilePath (Join-Path $logRoot 'configure.log')
if ($LASTEXITCODE -ne 0) { throw 'CMake configuration failed; see .local/logs/configure.log.' }
if ($ConfigureOnly) { return }
$parallelJobs = [Math]::Min(8, [Environment]::ProcessorCount)
& $cmakeExe --build $BuildRoot --target $Target --parallel $parallelJobs -- -k 0 2>&1 |
    Tee-Object -FilePath (Join-Path $logRoot 'build.log')
if ($LASTEXITCODE -ne 0) { throw 'Build failed; see .local/logs/build.log.' }
Write-Output "Build succeeded: $Target"
