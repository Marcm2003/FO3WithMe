<#
.SYNOPSIS
  Installs the FO3 Co-op "Remaster" visual layer (tier 1, see docs\VISUALS.md) into Fallout 3,
  or removes it with -Remove. Purely local: nothing here is synchronised or checked by co-op.

  - ReShade 6.8.0 (32-bit) as d3d9.dll, taken from the official setup's archive without running it.
  - Shaders: crosire/reshade-shaders (slim) and martymcmodding/qUINT, both at pinned commits,
    downloaded from their authors on this PC (qUINT is all-rights-reserved: never vendored).
  - The preset visuals\FO3Coop-Remaster.ini and visuals\ReShade.ini (kept if already there, so
    your own tuning survives; -ResetPreset puts the defaults back).

.PARAMETER GameDir
  Fallout 3 folder. Found through Steam when omitted.
.PARAMETER Remove
  Take the visual layer out again (only files this script installed).
.PARAMETER ResetPreset
  Overwrite FO3Coop-Remaster.ini and ReShade.ini with the defaults from the repository.
#>
param(
  [string]$GameDir,
  [switch]$Remove,
  [switch]$ResetPreset
)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

$ReShadeUrl      = 'https://reshade.me/downloads/ReShade_Setup_6.8.0.exe'
$ReShadeSha256   = '207AEA16205FBF952BC8FE1879966672454CF04002E7AD34237C7990A5B3C0B4'
$ShadersCommit   = 'fd0022170615ce0d8162d219bff07232fa6dd84f'
$ShadersUrl      = "https://github.com/crosire/reshade-shaders/archive/$ShadersCommit.zip"
$ShadersSha256   = 'A3B110BA5118F3B944D74F0B0746C21280071D389ED98D615BF3C4B3A1778586'
$QuintCommit     = '98fed77b26669202027f575a6d8f590426c21ebd'
$QuintUrl        = "https://github.com/martymcmodding/qUINT/archive/$QuintCommit.zip"
$QuintSha256     = '2F6FF2F5DD39FF400C07ECBBFD1156604459F44D9028D07FA6D98B84D4CFBFA9'

function Step($text) { Write-Host "`n== $text" -ForegroundColor Cyan }
function Ok($text) { Write-Host "   ok  $text" -ForegroundColor Green }
function Warn($text) { Write-Host "   !!  $text" -ForegroundColor Yellow }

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
    Invoke-WebRequest -Uri $url -OutFile $file -UseBasicParsing -UserAgent 'Mozilla/5.0'
  }
  $got = (Get-FileHash $file -Algorithm SHA256).Hash
  if ($got -ne $sha256) { Remove-Item $file -Force; throw "Download of $url does not match its pinned hash (got $got)." }
}

function Expand-Pinned($archive, $dest) {
  if (-not (Test-Path $dest)) {
    New-Item -ItemType Directory -Force $dest | Out-Null
    & "$env:SystemRoot\System32\tar.exe" -xf $archive -C $dest
    if ($LASTEXITCODE -ne 0) { Remove-Item $dest -Recurse -Force; throw "Could not extract $archive." }
  }
}

if (-not $GameDir) { $GameDir = Find-GameDir }
Write-Host "Fallout 3: $GameDir"
$visualsDir = Join-Path $PSScriptRoot 'visuals'
if (-not (Test-Path $visualsDir)) { $visualsDir = Join-Path (Split-Path -Parent $PSScriptRoot) 'visuals' }
$cache = Join-Path $env:LOCALAPPDATA 'FO3Coop\setup-cache'
New-Item -ItemType Directory -Force $cache | Out-Null

$d3d9 = Join-Path $GameDir 'd3d9.dll'
$shaderDir = Join-Path $GameDir 'reshade-shaders'
$marker = Join-Path $shaderDir 'installed-by-fo3coop.txt'

# ReShade32.dll from the official setup (a self-extracting archive; it is never run).
$setup = Join-Path $cache 'ReShade_Setup_6.8.0.exe'
Get-Download $ReShadeUrl $ReShadeSha256 $setup
$rdir = Join-Path $cache 'reshade-6.8.0'
if (-not (Test-Path (Join-Path $rdir 'ReShade32.dll'))) {
  New-Item -ItemType Directory -Force $rdir | Out-Null
  & "$env:SystemRoot\System32\tar.exe" -xf $setup -C $rdir ReShade32.dll
  if ($LASTEXITCODE -ne 0) { throw 'Could not take ReShade32.dll out of the ReShade setup.' }
}
$reshade = Join-Path $rdir 'ReShade32.dll'
$reshadeHash = (Get-FileHash $reshade -Algorithm SHA256).Hash

if ($Remove) {
  Step 'Removing the visual layer'
  if ((Test-Path $d3d9) -and (Get-FileHash $d3d9 -Algorithm SHA256).Hash -eq $reshadeHash) {
    Remove-Item $d3d9 -Force; Ok 'd3d9.dll (ReShade) removed'
  } elseif (Test-Path $d3d9) {
    Warn 'd3d9.dll is not the ReShade this script installed; left alone.'
  }
  if (Test-Path $marker) { Remove-Item $shaderDir -Recurse -Force; Ok 'reshade-shaders removed' }
  foreach ($f in 'ReShade.ini', 'FO3Coop-Remaster.ini', 'ReShade.log', 'ReShade.log1', 'ReShade.log2') {
    $p = Join-Path $GameDir $f
    if (Test-Path $p) { Remove-Item $p -Force }
  }
  Ok 'done — Fallout 3 renders as it shipped'
  exit 0
}

# ——— ReShade ———
Step 'ReShade 6.8.0'
if (Test-Path $d3d9) {
  if ((Get-FileHash $d3d9 -Algorithm SHA256).Hash -ne $reshadeHash) {
    throw "$d3d9 already exists and is not ReShade 6.8.0 (an ENB, another ReShade or a wrapper such as RTX Remix?). Remove it first; nothing was changed."
  }
  Ok 'already installed'
} else {
  Copy-Item $reshade $d3d9
  Ok 'installed as d3d9.dll'
}

# ——— Shaders ———
Step 'Shaders (reshade-shaders slim + qUINT)'
$sz = Join-Path $cache "reshade-shaders-$ShadersCommit.zip"
$qz = Join-Path $cache "qUINT-$QuintCommit.zip"
Get-Download $ShadersUrl $ShadersSha256 $sz
Get-Download $QuintUrl $QuintSha256 $qz
$sx = Join-Path $cache "reshade-shaders-$ShadersCommit"
$qx = Join-Path $cache "qUINT-$QuintCommit"
Expand-Pinned $sz $sx
Expand-Pinned $qz $qx
foreach ($sub in 'Shaders', 'Textures') { New-Item -ItemType Directory -Force (Join-Path $shaderDir $sub) | Out-Null }
Copy-Item (Join-Path $sx "reshade-shaders-$ShadersCommit\Shaders\*") (Join-Path $shaderDir 'Shaders') -Recurse -Force
Copy-Item (Join-Path $sx "reshade-shaders-$ShadersCommit\Textures\*") (Join-Path $shaderDir 'Textures') -Recurse -Force
Copy-Item (Join-Path $qx "qUINT-$QuintCommit\Shaders\*") (Join-Path $shaderDir 'Shaders') -Recurse -Force
Set-Content -Path $marker -Encoding utf8 -Value "reshade-shaders $ShadersCommit`r`nqUINT $QuintCommit"
Ok "installed in $shaderDir"

# ——— Preset ———
Step 'Preset'
foreach ($f in 'ReShade.ini', 'FO3Coop-Remaster.ini') {
  $dst = Join-Path $GameDir $f
  if ($ResetPreset -or -not (Test-Path $dst)) { Copy-Item (Join-Path $visualsDir $f) $dst -Force; Ok "$f written" }
  else { Ok "$f kept (yours; -ResetPreset restores the defaults)" }
}

# ——— Things ReShade needs from the game's own settings ———
Step 'Game settings'
$ini = Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'My Games\Fallout3\FALLOUT.INI'
if (Test-Path $ini) {
  $ms = Select-String -Path $ini -Pattern '^\s*iMultiSample\s*=\s*(\d+)' | Select-Object -First 1
  if ($ms -and [int]$ms.Matches[0].Groups[1].Value -gt 0) {
    Warn 'Antialiasing is on in the Fallout 3 launcher. Turn it off (Options > Antialiasing: Off): ReShade cannot read a multisampled depth buffer, so ambient occlusion and the depth-aware effects stay dark. DLDSR gives you better antialiasing anyway (docs\VISUALS.md).'
  } else { Ok 'antialiasing is off (depth buffer readable)' }
} else {
  Warn 'FALLOUT.INI not found: start Fallout 3 once from Steam first.'
}

Write-Host "`nIn game: Home opens ReShade, Scroll Lock compares with and without." -ForegroundColor Cyan
