$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path $PSScriptRoot).Path
$root = (Resolve-Path (Join-Path $repo '../..')).Path
$config = Get-Content (Join-Path $root 'work/program-fork/config-private.json') -Raw | ConvertFrom-Json
if (-not $config.api_id -or -not $config.api_hash) { throw 'Missing desktop API credentials' }
$env:PROG_API_ID = [string]$config.api_id
$env:PROG_API_HASH = [string]$config.api_hash
try {
    docker run --rm -v "${repo}:/usr/src/tdesktop" -w /usr/src/tdesktop `
        -e PROG_API_ID -e PROG_API_HASH -e CMAKE_BUILD_PARALLEL_LEVEL=2 program-desktop-build:latest `
        bash -lc 'Telegram/build/docker/centos_env/build.sh -D TDESKTOP_API_ID=$PROG_API_ID -D TDESKTOP_API_HASH=$PROG_API_HASH'
    if ($LASTEXITCODE) { throw "Desktop build failed: $LASTEXITCODE" }
} finally {
    Remove-Item Env:PROG_API_ID,Env:PROG_API_HASH -ErrorAction SilentlyContinue
}
