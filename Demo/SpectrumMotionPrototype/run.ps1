param(
    [switch]$Build,
    [string]$AudioFile,
    [string]$OutputDeviceId
)

$ErrorActionPreference = 'Stop'
$prototypeRoot = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$prototypeExe = Join-Path $prototypeRoot 'build/windows-msvc-release/Demo/SpectrumMotionPrototype/SpectrumMotionPrototype.exe'

if ($Build -or -not (Test-Path -LiteralPath $prototypeExe)) {
    $prototypeEnv = 'E:/Qt/qtbase-dev/enable-dev-env.ps1'
    if (Test-Path -LiteralPath $prototypeEnv) { . $prototypeEnv }
    Push-Location -LiteralPath $prototypeRoot
    try {
        cmake --preset windows-msvc-release
        if ($LASTEXITCODE -ne 0) { throw 'CMake configure failed.' }
        cmake --build --preset windows-msvc-release --target SpectrumMotionPrototype --parallel 8
        if ($LASTEXITCODE -ne 0) { throw 'Prototype build failed.' }
        windeployqt --release --no-translations $prototypeExe
        if ($LASTEXITCODE -ne 0) { throw 'Qt deployment failed.' }
    } finally {
        Pop-Location
    }
}

$prototypeArgs = @()
if ($AudioFile) {
    $prototypeArgs = @('--file', (Resolve-Path -LiteralPath $AudioFile).Path)
}
if ($OutputDeviceId) { $prototypeArgs += @('--output-device', $OutputDeviceId) }
& $prototypeExe @prototypeArgs
