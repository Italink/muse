param(
    [string]$EmsdkDir = "",
    [string]$OutDir = "",
    [switch]$DisableSimd
)

$ErrorActionPreference = "Stop"
$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
if (-not $OutDir) {
    $OutDir = Join-Path $RepoRoot "apps\muse-web\wasm"
}

$emccCmd = Get-Command em++ -ErrorAction SilentlyContinue
$emcc = if ($emccCmd) { $emccCmd.Source } else { "" }
if (-not $emcc) {
    $candidates = @()
    if ($EmsdkDir) { $candidates += $EmsdkDir }
    if ($env:EMSDK) { $candidates += $env:EMSDK }
    $candidates += @(
        (Join-Path $RepoRoot "build\emsdk"),
        "C:\emsdk",
        "$env:USERPROFILE\emsdk"
    )
    foreach ($dir in $candidates) {
        foreach ($name in @("em++.exe", "em++.bat")) {
            $probe = Join-Path $dir "upstream\emscripten\$name"
            if (Test-Path $probe) {
                $emcc = $probe
                break
            }
        }
        if ($emcc) { break }
    }
}

if (-not $emcc) {
    throw "em++ not found. Install emsdk (e.g. build\emsdk) or add em++ to PATH."
}

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$outJs = Join-Path $OutDir "muse-dsp.js"

$sources = @(
    (Join-Path $RepoRoot "engine\muse\Analysis.cpp"),
    (Join-Path $RepoRoot "engine\muse\private\RhythmTracker.cpp"),
    (Join-Path $RepoRoot "engine\muse\wasm\MuseWasmBridge.cpp")
)

$flags = @(
    "-std=c++17",
    "-O3",
    "-flto",
    "-DSPECTRUM_BUILTIN_FFT",
    "-I$(Join-Path $RepoRoot 'include')",
    "-I$(Join-Path $RepoRoot 'engine\muse')",
    "-sMODULARIZE=1",
    "-sEXPORT_NAME=createMuseDspModule",
    "-sENVIRONMENT=web,worker,node",
    "-sALLOW_MEMORY_GROWTH=1",
    "-sINITIAL_MEMORY=16777216",
    "-sFILESYSTEM=0",
    "-sASSERTIONS=0",
    "-sNO_EXIT_RUNTIME=1",
    "-sEXPORTED_FUNCTIONS=['_malloc','_free','_muse_wasm_create','_muse_wasm_destroy','_muse_wasm_reset','_muse_wasm_configure','_muse_wasm_push_interleaved','_muse_wasm_push_planar','_muse_wasm_band_count','_muse_wasm_bands_f32','_muse_wasm_beat_pulse','_muse_wasm_onset_pulse','_muse_wasm_rms_db','_muse_wasm_auto_gain_db','_muse_wasm_tempo_bpm','_muse_wasm_total_samples']",
    "-sEXPORTED_RUNTIME_METHODS=['HEAPF32']"
)

if (-not $DisableSimd) {
    $sources += (Join-Path $RepoRoot "engine\muse\private\ToneKernelWasmSimd.cpp")
    $flags += @("-msimd128", "-DSPECTRUM_WASM_SIMD_BACKEND")
}

Write-Host "Building muse C++ core -> WebAssembly..."
Write-Host "Compiler: $emcc"
Write-Host "Output:   $outJs"

& $emcc @sources @flags -o $outJs
if ($LASTEXITCODE -ne 0) {
    throw "emcc failed with exit code $LASTEXITCODE"
}

Get-Item (Join-Path $OutDir "muse-dsp.*") | Select-Object Name, Length
