# Smoke-test startup and audio decoding from a deployed package on a clean PATH.
param(
    [Parameter(Mandatory = $true)][string]$FixtureFfmpeg,
    [string]$DistDir = "dist/mamPod",
    [string]$PlayTest = "build/play_test.exe"
)
$ErrorActionPreference = "Stop"
$dist = (Resolve-Path -LiteralPath $DistDir).Path
$generator = (Resolve-Path -LiteralPath $FixtureFfmpeg).Path
$playTestExe = (Resolve-Path -LiteralPath $PlayTest).Path
$probe = Join-Path $dist "play_test.exe"
if (Test-Path -LiteralPath $probe) { throw "$probe is already present" }

$tempRoot = (Resolve-Path -LiteralPath ([IO.Path]::GetTempPath())).Path
$work = Join-Path $tempRoot ("mampod-package-" + [guid]::NewGuid())
New-Item -ItemType Directory -Path $work | Out-Null
$fixtures = [ordered]@{ "test.mp3" = "libmp3lame"; "aac.m4a" = "aac"; "alac.m4a" = "alac"; "test.aiff" = "pcm_s16be" }
$environment = @{
    PATH = "$env:SystemRoot\System32;$env:SystemRoot"
    QT_QPA_PLATFORM = "windows"
    QT_QPA_PLATFORM_PLUGIN_PATH = $null
    QT_PLUGIN_PATH = $null
    QT_MEDIA_BACKEND = $null
    MAMPOD_NO_DEVICE_WATCH = "1"
    MAMPOD_DATA_DIR = $work
    TEMP = $work
    TMP = $work
}
$previous = @{}
$app = $null
try {
    foreach ($file in $fixtures.Keys) {
        & $generator -nostdin -v error -y -f lavfi -i sine=duration=3 -c:a $fixtures[$file] (Join-Path $work $file)
        if ($LASTEXITCODE -ne 0) { throw "Could not generate $file" }
    }

    foreach ($name in $environment.Keys) {
        $previous[$name] = [Environment]::GetEnvironmentVariable($name)
        [Environment]::SetEnvironmentVariable($name, $environment[$name])
    }

    $app = Start-Process -FilePath (Join-Path $dist "mamPod.exe") -WorkingDirectory $dist -WindowStyle Hidden -PassThru
    if (!$app.WaitForInputIdle(5000) -or $app.WaitForExit(1000)) { throw "Packaged mamPod did not start" }
    Write-Output "Packaged mamPod started with a Windows-only PATH"

    & (Join-Path $dist "ffmpeg.exe") -version | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "Packaged ffmpeg.exe failed to start" }

    Copy-Item -LiteralPath $playTestExe -Destination $probe
    foreach ($file in $fixtures.Keys) {
        Write-Output "Checking $file"
        & $probe (Join-Path $work $file) --buffer
        if ($LASTEXITCODE -ne 0) { throw "Packaged playback failed for $file" }
    }
} finally {
    if ($app -and !$app.HasExited) { Stop-Process -InputObject $app -Force; $app.WaitForExit() }
    foreach ($name in $previous.Keys) {
        [Environment]::SetEnvironmentVariable($name, $previous[$name])
    }
    Remove-Item -LiteralPath $probe -ErrorAction SilentlyContinue
    $resolvedWork = (Resolve-Path -LiteralPath $work).Path
    if ($resolvedWork -eq $work -and (Split-Path -Parent $resolvedWork) -eq $tempRoot) {
        Remove-Item -LiteralPath $resolvedWork -Recurse -Force
    }
}
