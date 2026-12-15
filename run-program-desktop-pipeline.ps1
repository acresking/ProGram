$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$status = Join-Path $root 'work/recovery/program-desktop-build-status.txt'
$imageLog = Join-Path $root 'work/recovery/program-desktop-image-build.log'
$imageErrors = Join-Path $root 'work/recovery/program-desktop-image-errors.log'
$clientLog = Join-Path $root 'work/recovery/program-desktop-client-build.log'
$clientErrors = Join-Path $root 'work/recovery/program-desktop-client-errors.log'
$recipe = Join-Path $root 'work/recovery/ProGram.Desktop.Dockerfile'
$context = Join-Path $PSScriptRoot 'Telegram/build/docker/centos_env'

try {
    Set-Content -LiteralPath $status -Value 'Building Linux toolchain image'
    $image = Start-Process -FilePath (Get-Command docker.exe).Source -WindowStyle Hidden `
        -ArgumentList @('buildx','build','--builder','program-builder','--progress=plain','--load',
            '-t','program-desktop-build:latest','-f',"`"$recipe`"","`"$context`"") `
        -RedirectStandardOutput $imageLog -RedirectStandardError $imageErrors -Wait -PassThru
    if ($image.ExitCode) { throw "Toolchain image build failed ($($image.ExitCode))" }

    Set-Content -LiteralPath $status -Value 'Building native ProGram desktop client'
    $clientScript = Join-Path $PSScriptRoot 'build-program-linux.ps1'
    $client = Start-Process -FilePath 'powershell.exe' -WindowStyle Hidden `
        -ArgumentList @('-NoProfile','-ExecutionPolicy','Bypass',"-File `"$clientScript`"") `
        -WorkingDirectory $root -RedirectStandardOutput $clientLog `
        -RedirectStandardError $clientErrors -Wait -PassThru
    if ($client.ExitCode) { throw "Native client build failed ($($client.ExitCode))" }

    Set-Content -LiteralPath $status -Value 'Native build completed; package and runtime verification pending'
} catch {
    Set-Content -LiteralPath $status -Value "FAILED: $($_.Exception.Message)"
    throw
}
