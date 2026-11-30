# Run from any directory. The private working copy contains public firmware only.
param([string]$CacheDir = (Join-Path $env:LOCALAPPDATA 'FruitJamPages/artifacts'), [string]$Node = 'node')
$ErrorActionPreference='Stop'
function RunGit {
    & git @args
    if ($LASTEXITCODE) { throw "git command failed ($LASTEXITCODE)" }
}
if (!(Test-Path -LiteralPath $CacheDir)) {
    New-Item -ItemType Directory -Force (Split-Path -Parent $CacheDir) | Out-Null
    RunGit clone --branch master https://github.com/speccy88/fruitjam-linux-firmware $CacheDir
}
Push-Location $CacheDir
try {
    if ((RunGit branch --show-current) -ne 'master' -or (RunGit remote get-url origin) -ne 'https://github.com/speccy88/fruitjam-linux-firmware') {
        throw 'Expected dedicated artifact repository on master'
    }
    RunGit pull --ff-only origin master
    & $Node (Join-Path $PSScriptRoot 'sync.mjs') firmware
    if ($LASTEXITCODE) { throw 'Release validation failed' }
    RunGit add -- firmware/latest.uf2 firmware/manifest.json
    git diff --cached --quiet
    if ($LASTEXITCODE -eq 1) {
        RunGit -c user.name='Fruit Jam release sync' -c user.email='speccy88@users.noreply.github.com' commit -m 'Sync verified Fruit Jam Linux release'
    }
    RunGit push origin master
} finally { Pop-Location }
