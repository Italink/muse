param(
    [string]$BuildDirectory,
    [string]$Ninja,
    [string]$StemBundle,
    [string]$Ffmpeg,
    [string]$QtRoot = $(if ($env:MUSE_QT_ROOT) { $env:MUSE_QT_ROOT } else { $env:QTDIR }),
    [switch]$EnableTests,
    [switch]$SkipDeploy
)

$ErrorActionPreference = 'Stop'
$repository = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot 'StemBundle.ps1')
if ($StemBundle) { $StemBundle = Assert-MuseStemBundle -Path $StemBundle }
if ($Ffmpeg) {
    if (-not (Test-Path -LiteralPath $Ffmpeg -PathType Leaf)) { throw "Ffmpeg executable not found: $Ffmpeg" }
    $Ffmpeg = (Resolve-Path -LiteralPath $Ffmpeg).Path
}
if (-not $BuildDirectory) { $BuildDirectory = Join-Path $repository 'build/muse-qt' }
if (-not $QtRoot) { throw 'Pass -QtRoot (or set MUSE_QT_ROOT / QTDIR) pointing to Qt 6.12.1 MSVC x64.' }
$QtRoot = (Resolve-Path -LiteralPath $QtRoot).Path
$qmake = Join-Path $QtRoot 'bin/qmake.exe'
if (-not (Test-Path -LiteralPath $qmake)) { throw 'Pass -QtRoot with Qt 6.12.1 MSVC x64.' }
$version = (& $qmake -query QT_VERSION).Trim()
if ($LASTEXITCODE -or $version -ne '6.12.1') { throw "Expected the Qt 6.12.1 release, found: $version" }
if (-not (Test-Path -LiteralPath (Join-Path $QtRoot 'lib/cmake/Qt6WebEngineWidgets/Qt6WebEngineWidgetsConfig.cmake'))) {
    throw 'Install the compatible Qt WebEngine extension and Qt WebChannel.'
}
$output = (New-Item -ItemType Directory -Path $BuildDirectory -Force).FullName
$dependencies = (New-Item -ItemType Directory -Path (Join-Path $output 'dependencies') -Force).FullName
$json = Join-Path $dependencies 'json.hpp'
$bundledJson = Join-Path $repository '3rdparty/nlohmann-json/json.hpp'
if (Test-Path -LiteralPath $bundledJson) { Copy-Item -LiteralPath $bundledJson -Destination $json }
$jsonHash = 'AAF127C04CB31C406E5B04A63F1AE89369FCCDE6D8FA7CDDA1ED4F32DFC5DE63'
if (-not (Test-Path -LiteralPath $json) -or (Get-FileHash -LiteralPath $json).Hash -ne $jsonHash) {
    foreach ($cache in @('build/muse-qt/dependencies/json.hpp', 'build/muse-app/dependencies/json.hpp')) {
        $cached = Join-Path $repository $cache
        if ((Test-Path -LiteralPath $cached) -and (Get-FileHash -LiteralPath $cached).Hash -eq $jsonHash) {
            Copy-Item -LiteralPath $cached -Destination $json
            break
        }
    }
}
if (-not (Test-Path -LiteralPath $json) -or (Get-FileHash -LiteralPath $json).Hash -ne $jsonHash) {
    $download = $json + '.download'
    curl.exe --fail --silent --show-error --location --connect-timeout 10 --max-time 45 --retry 2 --retry-all-errors `
        'https://raw.githubusercontent.com/nlohmann/json/v3.12.0/single_include/nlohmann/json.hpp' -o $download
    if ($LASTEXITCODE -or (Get-FileHash -LiteralPath $download).Hash -ne $jsonHash) { throw 'JSON download or hash verification failed.' }
    Move-Item -LiteralPath $download -Destination $json -Force
}
if (-not $Ffmpeg) {
    $ffmpegArchiveName = 'ffmpeg-9.1-essentials_build.7z'
    $ffmpegHash = '835B9A733445BA7A56A37A26CF7BDE84E2F3CE7DA2A8EC984276BB2ABB1B922C'
    $ffmpegCacheDir = (New-Item -ItemType Directory -Path (Join-Path $output '_deps/ffmpeg') -Force).FullName
    $ffmpegArchive = Join-Path $ffmpegCacheDir $ffmpegArchiveName
    if (-not (Test-Path -LiteralPath $ffmpegArchive) -or (Get-FileHash -LiteralPath $ffmpegArchive).Hash -ne $ffmpegHash) {
        foreach ($cache in @(
            "build/muse-qt/_deps/ffmpeg/$ffmpegArchiveName",
            "build/offline-verify/_deps/ffmpeg/$ffmpegArchiveName",
            "build/muse-qt-stems/_deps/ffmpeg/$ffmpegArchiveName",
            "build/muse-qt/dependencies/$ffmpegArchiveName"
        )) {
            $cached = Join-Path $repository $cache
            if ((Test-Path -LiteralPath $cached -PathType Leaf) -and (Get-FileHash -LiteralPath $cached).Hash -eq $ffmpegHash) {
                Copy-Item -LiteralPath $cached -Destination $ffmpegArchive -Force
                break
            }
        }
    }
}
$enableStems = 'OFF'
if ($StemBundle) {
    $enableStems = 'ON'
}
$tests = if ($EnableTests) { 'ON' } else { 'OFF' }
$configuration = @(
    '-S', $repository, '-B', $output, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
    '-DSPECTRUM_BUILD_DEMOS=OFF', "-DSPECTRUM_BUILD_STEMS=$enableStems", "-DBUILD_TESTING=$tests",
    '-DMUSE_BUILD_APP=ON', '-DMUSE_BUNDLE_FFMPEG=ON', "-DCMAKE_PREFIX_PATH=$QtRoot", "-DQt6_DIR=$QtRoot/lib/cmake/Qt6",
    "-DMUSE_JSON_INCLUDE_DIR=$dependencies"
)
if ($Ffmpeg) { $configuration += "-DMUSE_FFMPEG_EXECUTABLE=$Ffmpeg" }
if ($Ninja) { $configuration += "-DCMAKE_MAKE_PROGRAM=$Ninja" }
$originalPath = $env:PATH
try {
    $env:PATH = "$QtRoot/bin;$env:PATH"
    cmake @configuration
    if ($LASTEXITCODE) { throw 'muse configure failed' }
    $targets = if ($EnableTests) { @() } else { @('--target', 'museApp') }
    cmake --build $output @targets --parallel 12
    if ($LASTEXITCODE) { throw 'muse build failed' }
    $executable = Join-Path $output 'apps/muse/Release/muse.exe'
    $bundledFfmpeg = Join-Path $output 'apps/muse/Release/ffmpeg.exe'
    if (-not (Test-Path -LiteralPath $bundledFfmpeg -PathType Leaf)) { throw 'Bundled ffmpeg.exe is missing from build output.' }
    if (-not $SkipDeploy) {
        & (Join-Path $PSScriptRoot 'deploy-qt.ps1') -Executable $executable -QtRoot $QtRoot `
            -SkipPluginTypes 'generic,networkinformation,position,qmltooling' | Out-Host
    }
    if ($StemBundle) {
        cmake -E copy_directory $StemBundle (Join-Path $output 'apps/muse/Release/stems')
        if ($LASTEXITCODE) { throw 'Stem bundle copy failed' }
    }
    Write-Output $executable
} finally { $env:PATH = $originalPath }
