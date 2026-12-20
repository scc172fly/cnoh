param(
    [switch]$Quick,
    [switch]$Classic,
    [switch]$FiveVsFive,
    [ValidateSet('balanced', 'melee', 'ranged', 'summons')]
    [string]$Lineup = 'balanced'
)

$ErrorActionPreference = 'Stop'
if ($Quick -and ($Classic -or $FiveVsFive)) {
    throw 'Use -Quick only for a non-classic 1v1.'
}
$projectRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$localRoot = Join-Path $projectRoot '.local'
$logRoot = Join-Path $localRoot 'logs'
New-Item -ItemType Directory -Path $logRoot -Force | Out-Null

try {
    $lock = [IO.File]::Open((Join-Path $localRoot 'build-and-run.lock'), 'OpenOrCreate', 'ReadWrite', 'None')
} catch [IO.IOException] {
    throw 'Could not lock the one-click build. Check for another running build-and-run instance.'
}

try {
    Start-Transcript -LiteralPath (Join-Path $logRoot 'build-and-run.log') -Force | Out-Null
    $transcribing = $true
    if (Get-Process -Name NoH -ErrorAction SilentlyContinue) {
        throw 'A game is already running. Exit it before rebuilding.'
    }
    & (Join-Path $PSScriptRoot 'prepare-toolchain.ps1') -ToolRoot $localRoot
    & (Join-Path $PSScriptRoot 'build.ps1')
    & (Join-Path $PSScriptRoot 'start.ps1') -BotMatch -Quick:$Quick -Classic:$Classic -FiveVsFive:$FiveVsFive -Lineup $Lineup
} finally {
    if ($transcribing) { Stop-Transcript | Out-Null }
    $lock.Dispose()
}
