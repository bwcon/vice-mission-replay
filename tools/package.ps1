# Makes dist\MissionReplay-VERSION.zip for a release. Run it after tools\mission-replay\build.cmd.
# The zip has the list of mission parts. It does not have the start places, the start rules, the story steps and the recaps: players make
# these from their own game with "Get lists.cmd".
param([Parameter(Mandatory)][string]$Version)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$stage = Join-Path $root "dist\MissionReplay-$Version"
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
New-Item -ItemType Directory -Force (Join-Path $stage 'MissionReplay\tools') | Out-Null
Copy-Item (Join-Path $root 'tools\mission-replay\build\MissionReplay.asi') $stage
# The manifest tells ViceHook's update check this version. Its version must be the one of this release, and so must kVersion.
$manifest = Join-Path $root 'tools\mission-replay\MissionReplay.manifest.ini'
if ((Get-Content $manifest) -notcontains "version = $Version") { throw "MissionReplay.manifest.ini: set version = $Version" }
if (-not (Select-String -Quiet -SimpleMatch "kVersion = ""$Version""" (Join-Path $root 'tools\mission-replay\MissionReplay.cpp'))) { throw "MissionReplay.cpp: set kVersion = ""$Version""" }
Copy-Item $manifest $stage
foreach ($f in 'README.md', 'CHANGELOG.md', 'LICENSE', 'THIRD_PARTY.md') { Copy-Item (Join-Path $root $f) (Join-Path $stage 'MissionReplay') }
Copy-Item (Join-Path $root 'tools\mission-replay\third_party\LICENSE-vicehook.txt') (Join-Path $stage 'MissionReplay')
foreach ($f in 'tools\stages\stages.txt', 'tools\stages\LICENSE-openrage.txt', 'tools\lists\Get lists.cmd') {
    Copy-Item (Join-Path $root $f) (Join-Path $stage 'MissionReplay')
}
Copy-Item (Join-Path $root 'tools\mission-replay\ui') (Join-Path $stage 'MissionReplay\ui') -Recurse  # the pictures and fonts of the menu
foreach ($f in 'get-lists.ps1', 'missions.txt') { Copy-Item (Join-Path $root "tools\lists\$f") (Join-Path $stage 'MissionReplay\tools') }  # never the folder game: it is data of the game
# Not Compress-Archive: PowerShell 5 writes \ in the paths, and Linux tools read them wrong.
Remove-Item "$stage.zip" -Force -ErrorAction SilentlyContinue
& "$env:SystemRoot\System32\tar.exe" -a -c -f "$stage.zip" -C $stage MissionReplay.asi MissionReplay.manifest.ini MissionReplay
if ($LASTEXITCODE) { throw 'tar failed' }
Get-FileHash "$stage.zip" -Algorithm SHA256 | Format-List Path, Hash
