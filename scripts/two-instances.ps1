<#
.SYNOPSIS
  Development check: two Fallout 3 windows on this PC, one hosting and one joining over
  127.0.0.1, each in its own launcher window. Needs a ready install (fo3coop doctor green).

  What to look at afterwards (Documents\My Games\Fallout3\FO3Coop\logs):
    plugin-<host>.log   "hosting", the tick thread, own position every 5 s
    plugin-<guest>.log  "connected", phase changes, the host's position every 5 s
    server.log          handshake, compat check, both players Live
.PARAMETER Build
  Folder with fo3coop.exe (default: whichever of build\win32\bin\Debug and Release was built last).
.PARAMETER Port
  UDP port for this test (default 7850).
.PARAMETER Gamepad
  Play both windows at once: the host with the keyboard and mouse (it ignores the gamepad), the
  guest with the gamepad, also while its window is in the background. Sets bBackground Keyboard=0
  in Fallout.ini, so the keyboard only reaches the window in front.
#>
param(
  [string]$Build,
  [int]$Port = 7850,
  [string]$HostName = 'Host',
  [string]$GuestName = 'Guest',
  [string]$HostColor = '',
  [string]$GuestColor = '',
  [switch]$Gamepad
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
if (-not $Build) {
  # The newest plugin wins: a Debug build left over from earlier must not hide a fresh Release one.
  $newest = $null
  foreach ($c in 'Debug', 'Release') {
    $d = Join-Path $repo "build\win32\bin\$c"
    $dll = Join-Path $d 'fo3coop_fose.dll'
    if (-not (Test-Path (Join-Path $d 'fo3coop.exe')) -or -not (Test-Path $dll)) { continue }
    $t = (Get-Item $dll).LastWriteTimeUtc
    if (-not $newest -or $t -gt $newest) { $newest = $t; $Build = $d }
  }
}
$launcher = Join-Path $Build 'fo3coop.exe'
if (-not (Test-Path $launcher)) { throw 'Build FO3 Co-op first (cmake --build --preset win32-debug).' }

Write-Host "Build: $Build"
# --fix installs this build's plugin, menus and textures, so a rebuild needs no extra step.
& $launcher doctor --fix
if ($LASTEXITCODE -ne 0) { throw 'The install is not ready; see doctor above (scripts\setup-game.ps1 fixes it).' }

# Two full-screen copies fight over the display and the first one hangs: both run windowed.
$prefs = Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'My Games\Fallout3\FalloutPrefs.ini'
if (Test-Path $prefs) {
  $ini = Get-Content -LiteralPath $prefs
  if ($ini -match '^\s*bFull Screen\s*=\s*1') {
    $ini -replace '^\s*bFull Screen\s*=\s*1', 'bFull Screen=0' | Set-Content -LiteralPath $prefs -Encoding Default
    Write-Host 'Fallout 3 set to windowed (bFull Screen=0 in FalloutPrefs.ini). Tick Full screen in the launcher to play full screen again.'
  }
}

$hostArgs = @('host', '--local-only', '--dev-multi', '--port', $Port, '--name', $HostName)
if ($HostColor) { $hostArgs += @('--color', $HostColor) }
$guestArgs = @('join', '--dev-multi', '--server', "127.0.0.1:$Port", '--name', $GuestName)
if ($GuestColor) { $guestArgs += @('--color', $GuestColor) }

if ($Gamepad) {
  # With bBackground Keyboard=1 the keyboard drives both windows at once.
  $ini = Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'My Games\Fallout3\Fallout.ini'
  if (Test-Path $ini) {
    $text = Get-Content -LiteralPath $ini
    if ($text -match '^\s*bBackground Keyboard\s*=\s*1') {
      $text -replace '^\s*bBackground Keyboard\s*=\s*1', 'bBackground Keyboard=0' | Set-Content -LiteralPath $ini -Encoding Default
      Write-Host 'bBackground Keyboard=0 in Fallout.ini: the keyboard only reaches the window in front now.'
    }
  }
  $hostArgs += @('--input', 'keyboard')
  $guestArgs += @('--input', 'gamepad')
  Write-Host "$HostName plays with the keyboard and mouse (keep its window in front), $GuestName with the gamepad."
}

Start-Process -FilePath $launcher -ArgumentList $hostArgs -WorkingDirectory $Build
Start-Sleep -Seconds 3   # the server is up 300 ms after the host launcher starts; the game takes longer
Start-Process -FilePath $launcher -ArgumentList $guestArgs -WorkingDirectory $Build

$logs = Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'My Games\Fallout3\FO3Coop\logs'
Write-Host "Two launchers started. Logs: $logs"
Write-Host "Load a save in both windows. The guest goes Live once the host is in the world; for now (M0) each plays their own save and the logs show the other's position."
