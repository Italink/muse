param([string]$QtRoot = $env:QTDIR, [string]$ModelBundle, [string]$RuntimeDirectory, [int]$Jobs = 12)
$ErrorActionPreference = 'Stop'
$visualizerRoot = $PSScriptRoot
$repositoryRoot = [IO.Path]::GetFullPath((Join-Path $visualizerRoot '../..'))
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
    $visualStudioRoot = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $visualStudioRoot) { throw 'MSVC C++ tools are required.' }
    & (Join-Path $visualStudioRoot 'Common7/Tools/Launch-VsDevShell.ps1') -Arch amd64 -HostArch amd64 -SkipAutomaticLocation
    $env:Path = (Join-Path $visualStudioRoot 'Common7/IDE/CommonExtensions/Microsoft/CMake/Ninja') + ';' + $env:Path
}
if (-not $QtRoot) {
    $previousCache = Join-Path $repositoryRoot 'build/windows-msvc-release/CMakeCache.txt'
    if (Test-Path -LiteralPath $previousCache) {
        $qtEntry = Get-Content -LiteralPath $previousCache | Where-Object { $_ -match '^Qt6_DIR:PATH=' } | Select-Object -First 1
        if ($qtEntry) { $QtRoot = [IO.Path]::GetFullPath((Join-Path ($qtEntry -replace '^Qt6_DIR:PATH=', '') '../../..')) }
    }
}
if (-not $QtRoot -or -not (Test-Path -LiteralPath (Join-Path $QtRoot 'lib/cmake/Qt6/Qt6Config.cmake'))) {
    throw 'Set QTDIR or pass -QtRoot with a Qt 6 installation.'
}
$bridgeBuild = Join-Path $repositoryRoot 'build/wallpaper'
$bridgeObjects = Join-Path $bridgeBuild 'obj'
$engineCache = Join-Path $repositoryRoot 'build/windows-msvc-release/CMakeCache.txt'
$cacheEntries = @{}
if (Test-Path -LiteralPath $engineCache) {
    foreach ($entry in Get-Content -LiteralPath $engineCache) {
        if ($entry -match '^(SPECTRUM_ORT_INCLUDE_DIR|SPECTRUM_STEM_MODEL_DIR|SPECTRUM_STEM_RUNTIME_DIR):[^=]+=(.+)$') {
            $cacheEntries[$Matches[1]] = $Matches[2]
        }
    }
}
if (-not $ModelBundle) { $ModelBundle = $cacheEntries['SPECTRUM_STEM_MODEL_DIR'] }
if (-not $ModelBundle) {
    $ModelBundle = Join-Path $repositoryRoot 'build/windows-msvc-release/examples/algorithmconsole/stems'
    if (-not (Test-Path -LiteralPath $ModelBundle -PathType Container)) {
        $ModelBundle = Join-Path $repositoryRoot 'build/web-native/stems'
    }
}
if (-not $RuntimeDirectory) { $RuntimeDirectory = $cacheEntries['SPECTRUM_STEM_RUNTIME_DIR'] }
if (-not $RuntimeDirectory) { $RuntimeDirectory = Join-Path $ModelBundle 'runtime' }
foreach ($required in @('scnet-0.4875-fp16.onnx', 'scnet-fp16.weights.bin', 'SCNet-LICENSE.txt', 'SCNet-WEIGHTS-LICENSE-EVIDENCE.md', 'SCNet-WEIGHTS-LICENSE-SNAPSHOT.jsonl')) {
    if (-not (Test-Path -LiteralPath (Join-Path $ModelBundle $required))) { throw "Missing stem bundle file: $required. Pass -ModelBundle with the exported SCNet bundle." }
}
if (-not (Test-Path -LiteralPath (Join-Path $RuntimeDirectory 'onnxruntime.dll'))) { throw 'Pass -RuntimeDirectory with ONNX Runtime and DirectML.' }
$configureArgs = @('-S', (Join-Path $visualizerRoot 'native'), '-B', $bridgeObjects, '-G', 'Ninja',
    '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_POLICY_VERSION_MINIMUM=3.5', "-DCMAKE_PREFIX_PATH=$QtRoot",
    "-DCMAKE_RUNTIME_OUTPUT_DIRECTORY=$bridgeBuild")
if ($cacheEntries['SPECTRUM_ORT_INCLUDE_DIR']) { $configureArgs += "-DSPECTRUM_ORT_INCLUDE_DIR=$($cacheEntries['SPECTRUM_ORT_INCLUDE_DIR'])" }
& cmake @configureArgs
if ($LASTEXITCODE) { throw 'Native bridge configuration failed.' }
& cmake --build $bridgeObjects --target SpectrumWebBridge --parallel $Jobs
if ($LASTEXITCODE) { throw 'Native bridge build failed.' }
$bridgeExecutable = Join-Path $bridgeBuild 'SpectrumWebBridge.exe'
& (Join-Path $repositoryRoot 'tools/deploy-qt.ps1') -Executable $bridgeExecutable -QtRoot $QtRoot | Out-Host
$stemDestination = Join-Path $bridgeBuild 'stems'
New-Item -ItemType Directory -Path $stemDestination -Force | Out-Null
foreach ($bundleFile in Get-ChildItem -LiteralPath $ModelBundle -File) {
    if ($bundleFile.Name -in @('scnet-0.4875-fp16.onnx', 'scnet-fp16.weights.bin', 'manifest.json') -or $bundleFile.Name -match 'LICENSE|NOTICE') {
        Copy-Item -LiteralPath $bundleFile.FullName -Destination $stemDestination -Force
    }
}
$runtimeDestination = Join-Path $stemDestination 'runtime'
New-Item -ItemType Directory -Path $runtimeDestination -Force | Out-Null
Get-ChildItem -LiteralPath $RuntimeDirectory | ForEach-Object { Copy-Item -LiteralPath $_.FullName -Destination $runtimeDestination -Recurse -Force }

$originalPath = $env:Path
try {
    $env:Path = "${env:WINDIR}\System32;${env:WINDIR}"
    & $bridgeExecutable --devices | Out-Null
    if ($LASTEXITCODE -ne 0) { throw ('Native bridge startup failed after deployment (0x{0:X8}).' -f $LASTEXITCODE) }
} finally {
    $env:Path = $originalPath
}
