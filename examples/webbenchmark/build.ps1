param(
    [string]$EmsdkPath = '',
    [int]$Jobs = 12,
    [switch]$NativeOnly,
    [switch]$ReuseSnapshot
)
$ErrorActionPreference = 'Stop'
$repoRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
    $vsRoot = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vsRoot) { throw 'MSVC C++ tools are required.' }
    & (Join-Path $vsRoot 'Common7/Tools/Launch-VsDevShell.ps1') -Arch amd64 -HostArch amd64 -SkipAutomaticLocation
    $env:Path = (Join-Path $vsRoot 'Common7/IDE/CommonExtensions/Microsoft/CMake/Ninja') + ';' + $env:Path
}
if (-not (Get-Command ninja.exe -ErrorAction SilentlyContinue)) { throw 'Ninja must be available on PATH.' }
$snapshotRoot = Join-Path $repoRoot 'build/web-benchmark/muse-source'
if ($ReuseSnapshot) {
    if (-not (Test-Path (Join-Path $snapshotRoot 'manifest.json'))) { throw 'No Muse source snapshot exists. Run once without -ReuseSnapshot.' }
} else {
    $sourceManifest = @{}
    foreach ($tree in @('src/muse', 'include/spectrum')) {
        Get-ChildItem -LiteralPath (Join-Path $repoRoot $tree) -Recurse -File |
            Where-Object { $_.Extension -in '.cpp', '.h', '.inl' } | ForEach-Object {
                $relative = $_.FullName.Substring($repoRoot.Length + 1).Replace('\', '/')
                $destination = Join-Path $snapshotRoot $relative
                New-Item -ItemType Directory -Force (Split-Path -Parent $destination) | Out-Null
                Copy-Item -LiteralPath $_.FullName -Destination $destination -Force
                $sourceManifest[$relative] = (Get-FileHash -Algorithm SHA256 -LiteralPath $destination).Hash.ToLowerInvariant()
            }
    }
    $sourceManifest | ConvertTo-Json | Set-Content -Encoding UTF8 -LiteralPath (Join-Path $snapshotRoot 'manifest.json')
}
function Invoke-BenchBuild([string]$Name, [string[]]$Options, [switch]$Web) {
    $directory = Join-Path $repoRoot "build/web-benchmark/obj/$Name"
    $arguments = @('-S', $PSScriptRoot, '-B', $directory, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
        '-DCMAKE_POLICY_VERSION_MINIMUM=3.5', "-DSPECTRUM_BENCH_SOURCE_ROOT=$snapshotRoot", '-Wno-deprecated', '-Wno-author') + $Options
    $ErrorActionPreference = 'Continue'
    if ($Web) { & emcmake.bat cmake @arguments 2>&1 | ForEach-Object { $_.ToString() } }
    else { & cmake @arguments 2>&1 | ForEach-Object { $_.ToString() } }
    if ($LASTEXITCODE) { throw "Configure failed: $Name" }
    & cmake --build $directory --parallel $Jobs
    if ($LASTEXITCODE) { throw "Build failed: $Name" }
    if ($Web) {
        $assets = Join-Path $repoRoot "build/web-benchmark/assets/$Name"
        New-Item -ItemType Directory -Force $assets | Out-Null
        Copy-Item -LiteralPath (Join-Path $directory 'spectrum-bench.mjs') -Destination $assets
        if (-not ($Name -eq 'javascript')) { Copy-Item -LiteralPath (Join-Path $directory 'spectrum-bench.wasm') -Destination $assets }
    }
}
Invoke-BenchBuild 'native-avx2' @('-DSPECTRUM_WEB_SIMD=ON')
Invoke-BenchBuild 'native-scalar' @('-DSPECTRUM_WEB_SIMD=OFF')
if ($NativeOnly) { return }
if (-not $EmsdkPath) { $EmsdkPath = Join-Path $repoRoot 'build/toolchains/emsdk' }
if (-not (Test-Path (Join-Path $EmsdkPath 'emsdk_env.ps1'))) { throw 'Install and activate Emscripten first; pass -EmsdkPath if needed.' }
$env:EMSDK_QUIET = '1'
. (Join-Path $EmsdkPath 'emsdk_env.ps1')
Invoke-BenchBuild 'wasm-simd' @('-DSPECTRUM_WEB_SIMD=ON') -Web
Invoke-BenchBuild 'wasm-scalar' @('-DSPECTRUM_WEB_SIMD=OFF') -Web
Invoke-BenchBuild 'javascript' @('-DSPECTRUM_WEB_SIMD=OFF', '-DSPECTRUM_WEB_JS=ON') -Web
