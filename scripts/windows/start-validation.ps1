param(
    [Parameter(Mandatory=$true)]
    [ValidateSet('cnoh-bot-items-validation','cnoh-bot-sustain-validation','cnoh-bot-shop-validation','cnoh-bot-danger-validation','cnoh-bot-match-validation')]
    [string]$Profile,
    [string]$BuildRoot = '',
    [ValidateRange(0, 100)]
    [int]$VolumePercent = 15
)
$ErrorActionPreference = 'Stop'
$projectRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
if (-not $BuildRoot) { $BuildRoot = Join-Path $projectRoot '.local\build\win64' }
$testGames = @(Get-CimInstance Win32_Process -Filter "Name='NoH.exe'" |
    Where-Object { $_.CommandLine -match '-config (cnoh|codex)-bot-(items|sustain|shop|danger|match)-validation' })
if ($testGames) { throw 'Another native bot validation is running.' }
$testPort = 11985
$listeners = [System.Net.NetworkInformation.IPGlobalProperties]::GetIPGlobalProperties().GetActiveUdpListeners()
if ($listeners.Port -contains $testPort) { throw "Validation port $testPort is already in use." }
$contentDirectory = Join-Path $projectRoot 'Heroes of Newerth'
$gameExecutable = Join-Path $contentDirectory 'NoH.exe'
if (-not (Test-Path -LiteralPath $gameExecutable)) { throw 'Build cNoH with Build-cNoH.cmd first.' }
$env:PATH = (Join-Path $BuildRoot 'vcpkg_installed\x64-windows\bin') + ';' + $BuildRoot + ';' + $env:PATH
$volume = ($VolumePercent / 100.0).ToString('0.00', [Globalization.CultureInfo]::InvariantCulture)
$gameArguments = @('-config', $Profile, '-noconfig', '-execute',
    ('"Set svr_port 11985; Set host_language zh; Set net_name BotValidation; Set vid_fullscreen false; Set vid_resolution 960,540; Set vid_bpp 32; Set vid_refreshRate 60; Set host_maxFPS 60; Set cam_edgeScroll false; Set cg_constrainCursor false; Set sound_masterVolume ' + $volume + '"'),
    '-autoexec', ('"Exec /scripts/' + $Profile + '.cfg"'))
$gameProcess = Start-Process -FilePath $gameExecutable -WindowStyle Hidden -WorkingDirectory $contentDirectory -ArgumentList $gameArguments -PassThru
Write-Output "Started cNoH validation, process ID: $($gameProcess.Id), port: $testPort"
