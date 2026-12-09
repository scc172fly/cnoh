param(
    [switch]$BotMatch,
    [switch]$Quick,
    [string]$BuildRoot = '',
    [ValidatePattern('^Hero_[a-zA-Z0-9_]+$')]
    [string]$BotHero = 'Hero_Pyromancer'
)
$ErrorActionPreference = 'Stop'
$projectRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
if (-not $BuildRoot) { $BuildRoot = Join-Path $projectRoot '.local\build\win64' }
if ($Quick -and !$BotMatch) { throw 'Use Start-Bot-Match.cmd -Quick for a short 1v1.' }
if (Get-Process -Name NoH -ErrorAction SilentlyContinue) { throw 'A game is already running. Exit it before starting another match.' }
$contentDirectory = Join-Path $projectRoot 'Heroes of Newerth'
$gameExecutable = Join-Path $contentDirectory 'NoH.exe'
if (-not (Test-Path -LiteralPath $gameExecutable)) { throw 'Build cNoH with Build-cNoH.cmd first.' }
$env:PATH = (Join-Path $BuildRoot 'vcpkg_installed\x64-windows\bin') + ';' + $BuildRoot + ';' + $env:PATH
$profile = if ($BotMatch) { 'cnoh-bot-match' } else { 'cnoh-local' }
$startupCommands = 'Set host_language zh; Set net_name LocalPlayer; Set vid_fullscreen false; Set vid_resolution 1600,900; Set vid_bpp 32; Set vid_refreshRate 144; Set host_maxFPS 60; Set host_timeScale 1; Set cg_lockCameraGame true; Set cg_altLockCamera false; Set cg_lockCameraMod 0; Set cam_edgeScroll false'
if ($BotMatch) {
    $shortMatch = if ($Quick) { 'true' } else { 'false' }
    $startupCommands += "; Set sv_localHeroBotHero $BotHero; Set cnohLocalShortMatch $shortMatch"
}
$gameArguments = @('-config', $profile, '-noconfig', '-execute', ('"{0}"' -f $startupCommands))
if ($BotMatch) { $gameArguments += @('-autoexec', '"Exec /scripts/local-bot-match.cfg"') }
$gameProcess = Start-Process -FilePath $gameExecutable -WorkingDirectory $contentDirectory -ArgumentList $gameArguments -PassThru
Write-Output "Started cNoH, process ID: $($gameProcess.Id)"
