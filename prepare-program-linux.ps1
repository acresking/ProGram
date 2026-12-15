$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path $PSScriptRoot).Path
$root = (Resolve-Path (Join-Path $repo '../..')).Path
$recipe = Join-Path $root 'work/recovery/ProGram.Desktop.Dockerfile'
$template = Join-Path $repo 'Telegram/build/docker/centos_env/gen_dockerfile.py'
$env:DEBUG = ''
$env:LTO = ''
$env:JOBS = '1'
try {
    $rendered = & python $template
    if ($LASTEXITCODE) { throw 'Could not render Dockerfile' }
} finally {
    Remove-Item Env:DEBUG,Env:LTO,Env:JOBS -ErrorAction SilentlyContinue
}
[IO.File]::WriteAllText($recipe, (($rendered -join "`n") + "`n"), [Text.UTF8Encoding]::new($false))

$builder = docker buildx ls --format '{{.Name}}' 2>$null
if ($builder -notcontains 'program-builder') {
    docker buildx create --name program-builder --driver docker-container `
        --buildkitd-config (Join-Path $repo 'buildkitd-program.toml') | Out-Null
    if ($LASTEXITCODE) { throw 'Could not create BuildKit builder' }
}
docker buildx inspect program-builder --bootstrap | Out-Null
if ($LASTEXITCODE) { throw 'Could not start BuildKit builder' }
docker buildx build --builder program-builder --progress=plain --load `
    -t program-desktop-build:latest -f $recipe `
    (Join-Path $repo 'Telegram/build/docker/centos_env')
if ($LASTEXITCODE) { throw 'Could not build Linux toolchain image' }
