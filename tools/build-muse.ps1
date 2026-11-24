param(
    [string]$BuildDirectory,
    [string]$Ninja,
    [string]$StemBundle
)

$ErrorActionPreference = 'Stop'
$repository = Split-Path -Parent $PSScriptRoot
if (-not $BuildDirectory) { $BuildDirectory = Join-Path $repository 'build/muse-app' }
$output = (New-Item -ItemType Directory -Path $BuildDirectory -Force).FullName
$dependencies = (New-Item -ItemType Directory -Path (Join-Path $output 'dependencies') -Force).FullName

function Get-VerifiedFile($Uri, $Path, $Sha256) {
    if ((Test-Path -LiteralPath $Path) -and (Get-FileHash -LiteralPath $Path).Hash -eq $Sha256) {
        return
    }
    curl.exe --fail --silent --show-error --location --connect-timeout 10 --max-time 45 --retry 2 $Uri -o $Path
    if ($LASTEXITCODE -or (Get-FileHash -LiteralPath $Path).Hash -ne $Sha256) {
        throw "Dependency download or hash verification failed: $Uri"
    }
}

$webviewVersion = '1.0.3650.58'
$package = "microsoft.web.webview2.$webviewVersion.nupkg"
$archive = Join-Path $dependencies 'webview2.zip'
$sdk = Join-Path $dependencies "webview2-$webviewVersion"
$json = Join-Path $dependencies 'json.hpp'
$enableStems = 'OFF'
if ($StemBundle) {
    $StemBundle = (Resolve-Path -LiteralPath $StemBundle).Path
    foreach ($asset in @('manifest.json', 'runtime/onnxruntime.dll', 'runtime/DirectML.dll')) {
        if (-not (Test-Path -LiteralPath (Join-Path $StemBundle $asset) -PathType Leaf)) {
            throw "Missing stem asset: $asset"
        }
    }
    $enableStems = 'ON'
}
Get-VerifiedFile "https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/$webviewVersion/$package" $archive '911A472128C82AC8BAA0C486C23342CC9DD6E7DC50D754E676726642CA065C60'
if (-not (Test-Path -LiteralPath (Join-Path $sdk 'build/native/include/WebView2.h'))) {
    Expand-Archive -LiteralPath $archive -DestinationPath $sdk -Force
}
$bundledJson = Join-Path $repository '3rdparty/nlohmann-json/json.hpp'
if (Test-Path -LiteralPath $bundledJson -PathType Leaf) {
    Copy-Item -LiteralPath $bundledJson -Destination $json
}
Get-VerifiedFile 'https://raw.githubusercontent.com/nlohmann/json/v3.12.0/single_include/nlohmann/json.hpp' $json 'AAF127C04CB31C406E5B04A63F1AE89369FCCDE6D8FA7CDDA1ED4F32DFC5DE63'

$configuration = @(
    '-S', $repository, '-B', $output, '-G', 'Ninja',
    '-DCMAKE_BUILD_TYPE=Release', '-DSPECTRUM_BUILD_DEMOS=OFF',
    "-DSPECTRUM_BUILD_STEMS=$enableStems", '-DBUILD_TESTING=OFF', '-DMUSE_BUILD_APP=ON',
    "-DMUSE_WEBVIEW2_SDK=$sdk", "-DMUSE_JSON_INCLUDE_DIR=$dependencies"
)
if ($Ninja) { $configuration += "-DCMAKE_MAKE_PROGRAM=$Ninja" }
cmake @configuration
if ($LASTEXITCODE) { throw 'muse configure failed' }
cmake --build $output --target museApp --parallel
if ($LASTEXITCODE) { throw 'muse build failed' }
if ($StemBundle) {
    cmake -E copy_directory $StemBundle (Join-Path $output 'apps/muse/Release/stems')
    if ($LASTEXITCODE) { throw 'Stem bundle copy failed' }
}
Write-Output (Join-Path $output 'apps/muse/Release/muse.exe')
