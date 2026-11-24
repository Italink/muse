param(
    [string]$OutputDirectory,
    [string]$Ninja,
    [string]$StemBundle
)

$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = [Text.Encoding]::UTF8
$repository = Split-Path -Parent $PSScriptRoot
if (-not $OutputDirectory) { $OutputDirectory = Join-Path $repository 'build/dist' }

$profile = 'mix'
$buildOptions = @{}
if ($Ninja) { $buildOptions.Ninja = $Ninja }
if ($StemBundle) {
    $StemBundle = (Resolve-Path -LiteralPath $StemBundle).ProviderPath
    $stemManifest = Get-Content -LiteralPath (Join-Path $StemBundle 'manifest.json') -Raw -Encoding UTF8 |
        ConvertFrom-Json
    if ($stemManifest.model -ne 'scnet') { throw 'Use a distributable SCNet stem bundle.' }
    foreach ($asset in @(
        'scnet-0.4875-fp16.onnx', 'scnet-0.975-fp16.onnx', 'scnet-1.95-fp16.onnx',
        'scnet-fp16.weights.bin', 'SCNet-LICENSE.txt', 'SCNet-WEIGHTS-LICENSE-EVIDENCE.md'
    )) {
        if (-not (Test-Path -LiteralPath (Join-Path $StemBundle $asset) -PathType Leaf)) {
            throw "Missing SCNet bundle file: $asset"
        }
    }
    if (-not (Test-Path -LiteralPath (Join-Path $StemBundle 'runtime/licenses') -PathType Container)) {
        throw 'The SCNet bundle must include its runtime licenses.'
    }
    $profile = 'stems'
    $buildOptions.StemBundle = $StemBundle
}

$revision = git -C $repository rev-parse HEAD
if ($LASTEXITCODE) { throw 'Could not read the source revision.' }
$changes = git -C $repository status --porcelain
if ($LASTEXITCODE) { throw 'Could not read the working tree status.' }
$sourcePaths = @(
    'CMakeLists.txt', 'LICENSE', 'cmake', 'apps/muse', 'engine', 'include',
    'wallpapers/README.md', 'wallpapers/spectrum-bars', '.agents/skills/muse-wallpaper',
    'widgets/README.md', 'widgets/now-playing', '.agents/skills/muse-widget',
    '3rdparty/fftw3', '3rdparty/stb_vorbis', '3rdparty/nlohmann-json/LICENSE.MIT',
    'docs/THIRD_PARTY_NOTICES.md', 'docs/muse-preview-readme.md', 'tools/build-muse.ps1', 'tools/package-muse.ps1'
)
$sourceFiles = git -C $repository -c core.quotepath=false ls-files --cached --others --exclude-standard -- @sourcePaths
if ($LASTEXITCODE) { throw 'Could not list the application source files.' }

Add-Type -AssemblyName System.IO.Compression.FileSystem
$destination = (New-Item -ItemType Directory -Path $OutputDirectory -Force).FullName
$tempRoot = Get-Item -LiteralPath ([IO.Path]::GetTempPath())
$stageDirectory = New-Item -ItemType Directory -Path (Join-Path $tempRoot.FullName ('muse-' + [Guid]::NewGuid().ToString('N')))
$stage = $stageDirectory.FullName
try {
    $source = Join-Path $stage 'source'
    foreach ($relativePath in $sourceFiles) {
        $original = Join-Path $repository $relativePath
        if (-not (Test-Path -LiteralPath $original -PathType Leaf)) { continue }
        $copy = Join-Path $source $relativePath
        [void][IO.Directory]::CreateDirectory((Split-Path -Parent $copy))
        Copy-Item -LiteralPath $original -Destination $copy
    }
    $build = Join-Path $stage 'build'
    $downloadCache = Join-Path $repository 'build/muse-app/dependencies'
    $downloads = (New-Item -ItemType Directory -Path (Join-Path $build 'dependencies') -Force).FullName
    foreach ($asset in @('webview2.zip', 'json.hpp')) {
        $cached = Join-Path $downloadCache $asset
        if (Test-Path -LiteralPath $cached -PathType Leaf) {
            Copy-Item -LiteralPath $cached -Destination $downloads
        }
    }
    & (Join-Path $source 'tools/build-muse.ps1') -BuildDirectory $build @buildOptions | Out-Host

    $app = Join-Path $build 'apps/muse/Release'
    $exe = Join-Path $app 'muse.exe'
    $reader = [IO.BinaryReader]::new([IO.File]::OpenRead($exe))
    try {
        $reader.BaseStream.Position = 0x3c
        $reader.BaseStream.Position = $reader.ReadInt32() + 4
        if ($reader.ReadUInt16() -ne 0x8664) { throw 'Build the preview with an x64 MSVC toolchain.' }
    } finally { $reader.Dispose() }

    $package = (New-Item -ItemType Directory -Path (Join-Path $stage 'package')).FullName
    foreach ($asset in @('muse.exe', 'hub', 'wallpapers', 'widgets')) {
        Copy-Item -LiteralPath (Join-Path $app $asset) -Destination $package -Recurse
    }
    if ($StemBundle) { Copy-Item -LiteralPath (Join-Path $app 'stems') -Destination $package -Recurse }
    Copy-Item -LiteralPath (Join-Path $source '.agents') -Destination $package -Recurse
    Copy-Item -LiteralPath (Join-Path $source 'wallpapers/README.md') -Destination (Join-Path $package 'wallpapers')
    Copy-Item -LiteralPath (Join-Path $source 'widgets/README.md') -Destination (Join-Path $package 'widgets')
    Copy-Item -LiteralPath (Join-Path $source 'docs/muse-preview-readme.md') -Destination (Join-Path $package 'README.md')

    $licenses = (New-Item -ItemType Directory -Path (Join-Path $package 'licenses')).FullName
    $sdk = Get-ChildItem -LiteralPath (Join-Path $build 'dependencies') -Directory -Filter 'webview2-*' |
        Select-Object -First 1
    Copy-Item -LiteralPath (Join-Path $source '3rdparty/fftw3/COPYING') -Destination (Join-Path $licenses 'FFTW-COPYING')
    Copy-Item -LiteralPath (Join-Path $source '3rdparty/stb_vorbis/LICENSE') -Destination (Join-Path $licenses 'stb_vorbis-LICENSE')
    Copy-Item -LiteralPath (Join-Path $source '3rdparty/nlohmann-json/LICENSE.MIT') -Destination (Join-Path $licenses 'nlohmann-json-LICENSE.MIT')
    Copy-Item -LiteralPath (Join-Path $sdk.FullName 'LICENSE.txt') -Destination (Join-Path $licenses 'WebView2-LICENSE.txt')
    Copy-Item -LiteralPath (Join-Path $sdk.FullName 'NOTICE.txt') -Destination (Join-Path $licenses 'WebView2-NOTICE.txt')
    Copy-Item -LiteralPath (Join-Path $source 'docs/THIRD_PARTY_NOTICES.md') -Destination $licenses
    $projectLicense = Join-Path $source 'LICENSE'
    if (Test-Path -LiteralPath $projectLicense -PathType Leaf) {
        Copy-Item -LiteralPath $projectLicense -Destination $package
    }

    Copy-Item -LiteralPath (Join-Path $build 'dependencies/json.hpp') -Destination (Join-Path $source '3rdparty/nlohmann-json/json.hpp')
    $sourceArchive = Join-Path $package 'muse-source.zip'
    [IO.Compression.ZipFile]::CreateFromDirectory($source, $sourceArchive)
    [ordered]@{
        revision = $revision
        workingTreeDirty = [bool]$changes
        builtAt = [DateTimeOffset]::UtcNow.ToString('o')
        architecture = 'x64'
        profile = $profile
        webView2Sdk = $sdk.Name.Substring('webview2-'.Length)
        sourceSha256 = (Get-FileHash -LiteralPath $sourceArchive -Algorithm SHA256).Hash
    } | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $package 'build-info.json') -Encoding UTF8

    $timestamp = Get-Date -Format 'yyyyMMdd-HHmmssfff'
    $archiveName = "muse-windows-x64-$profile-$($revision.Substring(0, 12))-$timestamp.zip"
    $stagedArchive = Join-Path $stage $archiveName
    [IO.Compression.ZipFile]::CreateFromDirectory($package, $stagedArchive)
    $hash = (Get-FileHash -LiteralPath $stagedArchive -Algorithm SHA256).Hash.ToLowerInvariant()
    $stagedChecksum = $stagedArchive + '.sha256'
    "$hash  $archiveName" | Set-Content -LiteralPath $stagedChecksum -Encoding ASCII
    $archive = Join-Path $destination $archiveName
    Move-Item -LiteralPath $stagedArchive -Destination $archive
    try {
        Move-Item -LiteralPath $stagedChecksum -Destination ($archive + '.sha256')
    } catch {
        Remove-Item -LiteralPath $archive
        throw
    }
    Write-Output $archive
} finally {
    $cleanup = Get-Item -LiteralPath $stage -Force -ErrorAction SilentlyContinue
    if ($cleanup -and $cleanup.PSIsContainer -and $cleanup.Parent.FullName -eq $tempRoot.FullName -and
        $cleanup.Name -eq $stageDirectory.Name -and
        -not ($cleanup.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        Remove-Item -LiteralPath $cleanup.FullName -Recurse -Force
    }
}
