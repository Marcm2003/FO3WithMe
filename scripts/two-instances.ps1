<#
.SYNOPSIS
  Development check: two Fallout 3 windows on this PC, one hosting and one joining over
  127.0.0.1, each in its own launcher window. Needs a ready install (fo3coop doctor green).

  What to look at afterwards (Documents\My Games\Fallout3\FO3Coop\logs):
    plugin-<host>.log   "hosting", the tick thread, own position every 5 s
    plugin-<guest>.log  "connected", phase changes, the host's position every 5 s
    server.log          handshake, compat check, both players Live
.PARAMETER Build
  Folder with fo3coop.exe (default: build\win32\bin\Debug, then Release).
.PARAMETER Port
  UDP port for this test (default 7850).
#>
param(
  [string]$Build,
  [int]$Port = 7850,
  [string]$HostName = 'Host',
  [string]$GuestName = 'Guest',
  [string]$HostColor = '',
  [string]$GuestColor = ''
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
if (-not $Build) {
  foreach ($c in 'Debug', 'Release') {
    $d = Join-Path $repo "build\win32\bin\$c"
    if (Test-Path (Join-Path $d 'fo3coop.exe')) { $Build = $d; break }
  }
}
$launcher = Join-Path $Build 'fo3coop.exe'
if (-not (Test-Path $launcher)) { throw 'Build FO3 Co-op first (cmake --build --preset win32-debug).' }

& $launcher doctor
if ($LASTEXITCODE -ne 0) { throw 'The install is not ready; see doctor above (scripts\setup-game.ps1 fixes it).' }

$hostArgs = @('host', '--local-only', '--dev-multi', '--port', $Port, '--name', $HostName)
if ($HostColor) { $hostArgs += @('--color', $HostColor) }
$guestArgs = @('join', '--dev-multi', '--server', "127.0.0.1:$Port", '--name', $GuestName)
if ($GuestColor) { $guestArgs += @('--color', $GuestColor) }

Start-Process -FilePath $launcher -ArgumentList $hostArgs -WorkingDirectory $Build
Start-Sleep -Seconds 3   # the server is up 300 ms after the host launcher starts; the game takes longer
Start-Process -FilePath $launcher -ArgumentList $guestArgs -WorkingDirectory $Build

$logs = Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'My Games\Fallout3\FO3Coop\logs'
Write-Host "Two launchers started. Logs: $logs"
Write-Host "Load a save in both windows. The guest goes Live once the host is in the world; for now (M0) each plays their own save and the logs show the other's position."
