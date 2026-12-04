$cnohCmakeVersion = '3.31.10'
$cnohNinjaVersion = '1.13.2'
$cnohCmakeFolder = "cmake-$cnohCmakeVersion-windows-x86_64"
$cnohNinjaFolder = "ninja-$cnohNinjaVersion"
$cnohVswhere = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio\Installer\vswhere.exe'

function Find-CnohMsvc {
    if (!(Test-Path -LiteralPath $cnohVswhere -PathType Leaf)) { return }

    $installations = & $cnohVswhere -products '*' -property installationPath
    if ($LASTEXITCODE -ne 0) { throw 'Visual Studio Installer could not locate installed products.' }
    foreach ($installation in $installations) {
        $toolsets = Join-Path $installation 'VC\Tools\MSVC'
        if (!(Test-Path -LiteralPath $toolsets -PathType Container)) { continue }
        $toolset = Get-ChildItem -LiteralPath $toolsets -Directory |
            Where-Object {
                $_.Name -match '^14\.[34]\d\.\d+$' -and
                    (Test-Path -LiteralPath (Join-Path $_.FullName 'bin\Hostx64\x64\cl.exe') -PathType Leaf)
            } |
            Sort-Object { [version]$_.Name } -Descending |
            Select-Object -First 1
        if ($toolset -and (Test-Path -LiteralPath (Join-Path $installation 'VC\Auxiliary\Build\vcvars64.bat') -PathType Leaf)) {
            return @{ Root = $installation; Version = $toolset.Name }
        }
    }
}

function Test-CnohWindowsSdk {
    $sdkRegistry = 'HKLM:\SOFTWARE\Microsoft\Windows Kits\Installed Roots'
    $sdkRoot = (Get-ItemProperty -LiteralPath $sdkRegistry -Name KitsRoot10 -ErrorAction SilentlyContinue).KitsRoot10
    if (!$sdkRoot -or !(Test-Path -LiteralPath (Join-Path $sdkRoot 'Include') -PathType Container)) { return $false }

    foreach ($sdk in Get-ChildItem -LiteralPath (Join-Path $sdkRoot 'Include') -Directory) {
        if ((Test-Path -LiteralPath (Join-Path $sdk.FullName 'um\Windows.h') -PathType Leaf) -and
            (Test-Path -LiteralPath (Join-Path $sdkRoot "Lib\$($sdk.Name)\um\x64\kernel32.lib") -PathType Leaf) -and
            (Test-Path -LiteralPath (Join-Path $sdkRoot "bin\$($sdk.Name)\x64\rc.exe") -PathType Leaf)) {
            return $true
        }
    }
    return $false
}
