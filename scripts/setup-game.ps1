<#
.SYNOPSIS
  Prepares a Fallout 3 GOTY (Steam or GOG) install for FO3 Co-op. Safe to run again: every step
  checks first and skips what is already done.

  1. Fallout3.exe 1.7.0.4 (Steam) or 1.7.0.3 (GOG) → the Anniversary Patcher's 1.7.0.3, with the
     patcher's own delta (c6-dev/FalloutAnniversaryPatcher, pinned commit) applied with the
     official xdelta3. Both give the same file, so Steam and GOG players can play together.
     The original is kept as Fallout3_backup.exe; the result must match the patcher's SHA-1 or
     Fallout3.exe is left as it was.
  2. FOSE 1.3 beta 2 from fose.silverlock.org (hash-checked).
  3. The FO3 Co-op plugin and the load-order fix (fo3coop.exe doctor --fix).

.PARAMETER GameDir
  Fallout 3 folder. Found through Steam when omitted.
.PARAMETER Build
  Folder with fo3coop.exe and fo3coop_fose.dll (default: build\win32\bin\Release, then Debug).
#>
param(
  [string]$GameDir,
  [string]$Build
)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

$PatcherCommit = 'cfffc7130ece6a4d1eea317aa1dd014b36880f60'
$PatchUrl      = "https://raw.githubusercontent.com/c6-dev/FalloutAnniversaryPatcher/$PatcherCommit/code/bin/patch_steam.vcdiff"
$PatchSha256   = 'B12C343AF73C8374D956D989FEBCB87C31D6782FACA7C2A10FCA0B62882FFDE3'
$PatchGogUrl   = "https://raw.githubusercontent.com/c6-dev/FalloutAnniversaryPatcher/$PatcherCommit/code/bin/patch_gog.vcdiff"
$PatchGogSha256 = '6B1DCE2A7D61755CF495C4ED08FE7B66D881B98CF0EAF7776FDA253AC5876529'
$XdeltaUrl     = 'https://github.com/jmacd/xdelta-gpl/releases/download/v3.1.0/xdelta3-3.1.0-x86_64.exe.zip'
$XdeltaSha256  = 'B10E0D1DF3E212E5A2D37D5C088D2F72ECEC760BC3C26CAECA51499C3118B93A'
$FoseUrl       = 'https://fose.silverlock.org/beta/fose_v1_3_beta2.7z'
$FoseSha256    = '67BE7D78FAC301ACAC0491D34020ED2A0B98B9B06CE0B4F5EA26D9DA21351E04'

$ExeSteam1704  = '6D09781426A5C61AED59ADDEC130A8009849E3C7'
$ExePatched    = '2E57141A77A5AEE21518755EB32245663036EEF4'
$ExeGog1703    = 'FEB875F0EEC87D2D4854C56DD9CF1F75EC07A3B3'

function Step($text) { Write-Host "`n== $text" -ForegroundColor Cyan }
function Ok($text) { Write-Host "   ok  $text" -ForegroundColor Green }

function Find-GameDir {
  $steam = (Get-ItemProperty 'HKCU:\Software\Valve\Steam' -ErrorAction SilentlyContinue).SteamPath
  $libs = @()
  if ($steam) {
    $libs += $steam
    $vdf = Join-Path $steam 'steamapps\libraryfolders.vdf'
    if (Test-Path $vdf) {
      $libs += Select-String -Path $vdf -Pattern '"path"\s+"([^"]+)"' | ForEach-Object { $_.Matches[0].Groups[1].Value -replace '\\\\', '\' }
    }
  }
  foreach ($lib in $libs) {
    foreach ($name in 'Fallout 3 goty', 'Fallout 3') {
      $dir = Join-Path $lib "steamapps\common\$name"
      if (Test-Path (Join-Path $dir 'Fallout3.exe')) { return $dir }
    }
  }
  throw 'Fallout 3 not found in any Steam library. Pass -GameDir.'
}

function Get-Download($url, $sha256, $file) {
  if (-not (Test-Path $file) -or (Get-FileHash $file -Algorithm SHA256).Hash -ne $sha256) {
    Invoke-WebRequest -Uri $url -OutFile $file -UseBasicParsing
  }
  $got = (Get-FileHash $file -Algorithm SHA256).Hash
  if ($got -ne $sha256) { Remove-Item $file -Force; throw "Download of $url does not match its pinned hash (got $got)." }
}

if (-not $GameDir) { $GameDir = Find-GameDir }
$exe = Join-Path $GameDir 'Fallout3.exe'
Write-Host "Fallout 3: $GameDir"

$cache = Join-Path $env:LOCALAPPDATA 'FO3Coop\setup-cache'
New-Item -ItemType Directory -Force $cache | Out-Null

# ——— 1. Executable ———
Step 'Fallout3.exe 1.7.0.3'
$sha = (Get-FileHash $exe -Algorithm SHA1).Hash
if ($sha -eq $ExePatched) {
  Ok 'already 1.7.0.3 (Anniversary Patcher)'
} elseif ($sha -eq $ExeSteam1704 -or $sha -eq $ExeGog1703) {
  if ($sha -eq $ExeSteam1704) {
    $from = "Steam's 1.7.0.4"; $patch = 'patch_steam.vcdiff'; $restore = 'Steam''s "Verify integrity"'
    Get-Download $PatchUrl $PatchSha256 (Join-Path $cache $patch)
  } else {
    $from = "GOG's 1.7.0.3"; $patch = 'patch_gog.vcdiff'; $restore = 'GOG Galaxy''s "Verify / Repair"'
    Get-Download $PatchGogUrl $PatchGogSha256 (Join-Path $cache $patch)
  }
  Get-Download $XdeltaUrl $XdeltaSha256 (Join-Path $cache 'xdelta3.zip')
  $xdir = Join-Path $cache 'xdelta3'
  if (-not (Test-Path $xdir)) { Expand-Archive (Join-Path $cache 'xdelta3.zip') -DestinationPath $xdir }
  $xdelta = Get-ChildItem $xdir -Filter 'xdelta3*.exe' -Recurse | Select-Object -First 1
  if (-not $xdelta) { throw 'xdelta3.exe not found in its archive.' }

  $backup = Join-Path $GameDir 'Fallout3_backup.exe'
  if (-not (Test-Path $backup)) { Copy-Item $exe $backup }
  if ((Get-FileHash $backup -Algorithm SHA1).Hash -ne $sha) { throw "$backup exists but is not $from; not touching anything." }

  $out = Join-Path $cache 'Fallout3.patched.exe'
  & $xdelta.FullName -d -f -s $backup (Join-Path $cache $patch) $out
  if ($LASTEXITCODE -ne 0) { throw "xdelta3 failed ($LASTEXITCODE). Fallout3.exe was not changed." }
  if ((Get-FileHash $out -Algorithm SHA1).Hash -ne $ExePatched) { throw 'The patched executable does not match the Anniversary Patcher''s. Fallout3.exe was not changed.' }
  Copy-Item $out $exe -Force
  Ok "patched $from to 1.7.0.3 (original kept as Fallout3_backup.exe; $restore also restores it)"
} else {
  throw "Fallout3.exe has an unknown SHA-1 ($sha). This script handles Steam's 1.7.0.4 and GOG's 1.7.0.3; verify the game files in Steam or GOG Galaxy and run it again."
}

# ——— 2. FOSE ———
Step 'FOSE 1.3 beta 2'
$fose = Join-Path $GameDir 'fose_1_7.dll'
$foseArchive = Join-Path $cache 'fose_v1_3_beta2.7z'
Get-Download $FoseUrl $FoseSha256 $foseArchive
$fdir = Join-Path $cache 'fose'
if (-not (Test-Path $fdir)) {
  New-Item -ItemType Directory -Force $fdir | Out-Null
  & "$env:SystemRoot\System32\tar.exe" -xf $foseArchive -C $fdir
  if ($LASTEXITCODE -ne 0) { throw 'Could not extract the FOSE archive.' }
}
foreach ($f in 'fose_1_7.dll', 'fose_1_7ng.dll', 'fose_editor_1_5.dll', 'fose_loader.exe') {
  Copy-Item (Join-Path $fdir $f) (Join-Path $GameDir $f) -Force
}
Ok "installed ($fose)"

# ——— 3. Plugin + load order ———
Step 'FO3 Co-op plugin and load order'
$repo = Split-Path -Parent $PSScriptRoot
if (-not $Build) {
  foreach ($d in $repo, (Join-Path $repo 'build\win32\bin\Release'), (Join-Path $repo 'build\win32\bin\Debug')) {
    if (Test-Path (Join-Path $d 'fo3coop.exe')) { $Build = $d; break }
  }
}
if (-not $Build -or -not (Test-Path (Join-Path $Build 'fo3coop.exe'))) { throw 'Build FO3 Co-op first (cmake --build --preset win32-release).' }
& (Join-Path $Build 'fo3coop.exe') doctor --fix --game-dir $GameDir
exit $LASTEXITCODE
