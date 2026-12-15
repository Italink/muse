param(
    [string]$OutputDirectory,
    [string]$Ninja,
    [string]$StemBundle,
    [string]$Ffmpeg,
    [string]$QtRoot = $(if ($env:MUSE_QT_ROOT) { $env:MUSE_QT_ROOT } else { $env:QTDIR })
)

$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = [Text.Encoding]::UTF8
$repository = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot 'StemBundle.ps1')
if ($StemBundle) { $StemBundle = Assert-MuseStemBundle -Path $StemBundle -RequireLicenses }
if (-not $OutputDirectory) { $OutputDirectory = Join-Path $repository 'build/dist' }

$profile = 'mix'
$buildOptions = @{}
if (-not $QtRoot) { throw 'Pass -QtRoot (or set MUSE_QT_ROOT / QTDIR) pointing to Qt 6.12.1 MSVC x64.' }
$QtRoot = (Resolve-Path -LiteralPath $QtRoot).Path
$buildOptions.QtRoot = $QtRoot
if ($Ninja) { $buildOptions.Ninja = $Ninja }
if ($StemBundle) {
    $profile = 'stems'
    $buildOptions.StemBundle = $StemBundle
}
if ($Ffmpeg) {
    if (-not (Test-Path -LiteralPath $Ffmpeg -PathType Leaf)) { throw "Ffmpeg executable not found: $Ffmpeg" }
    $Ffmpeg = (Resolve-Path -LiteralPath $Ffmpeg).Path
    $buildOptions.Ffmpeg = $Ffmpeg
}

$revision = git -C $repository rev-parse HEAD
if ($LASTEXITCODE) { throw 'Could not read the source revision.' }
$changes = git -C $repository status --porcelain
if ($LASTEXITCODE) { throw 'Could not read the working tree status.' }
$sourcePaths = @(
    'CMakeLists.txt', 'LICENSE', 'THIRD_PARTY_NOTICES.md', 'README.md', 'README.zh-CN.md', 'CONTRIBUTING.md', 'SECURITY.md',
    'AGENTS.md', 'CONTEXT.md', 'cmake', 'apps/muse', 'engine', 'include', 'tests',
    'wallpapers/README.md', 'wallpapers/spectrum-bars', '.agents/skills/muse-wallpaper', '.agents/skills/muse-wallpaper-loop',
    '.agents/skills/muse-control', '.agents/skills/muse-design', '.agents/skills/muse-render',
    'widgets/README.md', 'widgets/spectrum', 'widgets/clock', 'widgets/media', '.agents/skills/muse-widget',
    '3rdparty/fftw3', '3rdparty/stb_vorbis', '3rdparty/nlohmann-json/LICENSE.MIT', '3rdparty/nlohmann-json/README.md', '3rdparty/qt-release',
    'docs/THIRD_PARTY_NOTICES.md', 'docs/muse-preview-readme.md', 'docs/muse-mcp.md', 'tools/build-muse.ps1',
    'tools/build-muse-icon.py', 'tools/run-hidden-desktop.py', 'tools/package-muse.ps1', 'tools/StemBundle.ps1', 'tools/deploy-qt.ps1', 'tools/sync-widget-schema.py',
    '3rdparty/zstd-runtime/LICENSE', 'docs/agents', 'docs/adr'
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
    $downloadCache = Join-Path $repository 'build/muse-qt/dependencies'
    $downloads = (New-Item -ItemType Directory -Path (Join-Path $build 'dependencies') -Force).FullName
    foreach ($asset in @('json.hpp')) {
        $cached = Join-Path $downloadCache $asset
        if (Test-Path -LiteralPath $cached -PathType Leaf) {
            Copy-Item -LiteralPath $cached -Destination $downloads
        }
    }
    if (-not $Ffmpeg) {
        $ffmpegArchiveName = 'ffmpeg-9.1-essentials_build.7z'
        $ffmpegHash = '835B9A733445BA7A56A37A26CF7BDE84E2F3CE7DA2A8EC984276BB2ABB1B922C'
        foreach ($cache in @(
            "build/muse-qt/_deps/ffmpeg/$ffmpegArchiveName",
            "build/offline-verify/_deps/ffmpeg/$ffmpegArchiveName",
            "build/muse-qt-stems/_deps/ffmpeg/$ffmpegArchiveName",
            "build/muse-qt/dependencies/$ffmpegArchiveName"
        )) {
            $cachedFfmpeg = Join-Path $repository $cache
            if ((Test-Path -LiteralPath $cachedFfmpeg -PathType Leaf) -and (Get-FileHash -LiteralPath $cachedFfmpeg).Hash -eq $ffmpegHash) {
                $ffmpegTargetDir = (New-Item -ItemType Directory -Path (Join-Path $build '_deps/ffmpeg') -Force).FullName
                Copy-Item -LiteralPath $cachedFfmpeg -Destination (Join-Path $ffmpegTargetDir $ffmpegArchiveName) -Force
                break
            }
        }
    }
    & (Join-Path $source 'tools/build-muse.ps1') -BuildDirectory $build @buildOptions | Out-Host

    $app = Join-Path $build 'apps/muse/Release'
    $exe = Join-Path $app 'muse.exe'
    $bundledFfmpeg = Join-Path $app 'ffmpeg.exe'
    if (-not (Test-Path -LiteralPath $bundledFfmpeg -PathType Leaf)) { throw 'Bundled ffmpeg.exe is missing from the release staging directory.' }
    foreach ($binary in @($exe, $bundledFfmpeg)) {
        $reader = [IO.BinaryReader]::new([IO.File]::OpenRead($binary))
        try {
            $reader.BaseStream.Position = 0x3c
            $reader.BaseStream.Position = $reader.ReadInt32() + 4
            if ($reader.ReadUInt16() -ne 0x8664) { throw "Expected an x64 Windows PE executable: $binary" }
        } finally { $reader.Dispose() }
    }

    $package = (New-Item -ItemType Directory -Path (Join-Path $stage 'package')).FullName
    Get-ChildItem -LiteralPath $app | Copy-Item -Destination $package -Recurse
    cmake -E copy_directory (Join-Path $source '.agents') (Join-Path $package '.agents')
    if ($LASTEXITCODE) { throw 'Could not copy bundled Agent skills.' }
    $agentDocs = (New-Item -ItemType Directory -Path (Join-Path $package 'docs') -Force).FullName
    cmake -E copy_directory (Join-Path $source 'docs/agents') (Join-Path $agentDocs 'agents')
    if ($LASTEXITCODE) { throw 'Could not copy Agent documentation.' }
    Copy-Item -LiteralPath (Join-Path $source 'docs/muse-mcp.md') -Destination $agentDocs
    cmake -E copy_directory (Join-Path $source 'docs/adr') (Join-Path $agentDocs 'adr')
    if ($LASTEXITCODE) { throw 'Could not copy architecture decisions.' }
    Copy-Item -LiteralPath (Join-Path $source 'wallpapers/README.md') -Destination (Join-Path $package 'wallpapers')
    Copy-Item -LiteralPath (Join-Path $source 'widgets/README.md') -Destination (Join-Path $package 'widgets')
    Copy-Item -LiteralPath (Join-Path $source 'docs/muse-preview-readme.md') -Destination (Join-Path $package 'README.md')

    $licenses = (New-Item -ItemType Directory -Path (Join-Path $package 'licenses')).FullName
    Copy-Item -LiteralPath (Join-Path $source '3rdparty/fftw3/COPYING') -Destination (Join-Path $licenses 'FFTW-COPYING')
    Copy-Item -LiteralPath (Join-Path $source '3rdparty/fftw3/COPYRIGHT') -Destination (Join-Path $licenses 'FFTW-COPYRIGHT')
    Copy-Item -LiteralPath (Join-Path $source '3rdparty/fftw3/AUTHORS') -Destination (Join-Path $licenses 'FFTW-AUTHORS')
    Copy-Item -LiteralPath (Join-Path $source '3rdparty/stb_vorbis/LICENSE') -Destination (Join-Path $licenses 'stb_vorbis-LICENSE')
    Copy-Item -LiteralPath (Join-Path $source '3rdparty/nlohmann-json/LICENSE.MIT') -Destination (Join-Path $licenses 'nlohmann-json-LICENSE.MIT')
    $ffmpegLicenses = Join-Path $build 'apps/muse/ffmpeg-licenses'
    if (Test-Path -LiteralPath $ffmpegLicenses -PathType Container) {
        Copy-Item -LiteralPath $ffmpegLicenses -Destination (Join-Path $licenses 'FFmpeg') -Recurse
    } elseif (-not $Ffmpeg) {
        throw 'Bundled FFmpeg license files are missing from build output.'
    }
    Copy-Item -LiteralPath (Join-Path $source '3rdparty/qt-release') -Destination (Join-Path $licenses 'Qt') -Recurse
    $sbomSource = Join-Path $QtRoot 'sbom'
    if (Test-Path -LiteralPath $sbomSource -PathType Container) {
        $sbomTarget = (New-Item -ItemType Directory -Path (Join-Path $licenses 'Qt/sbom') -Force).FullName
        $sbomPatterns = @(
            'qtbase-6.12.1*', 'qtdeclarative-6.12.1*', 'qtpositioning-6.12.1*',
            'qtsvg-6.12.1*', 'qtwebchannel-6.12.1*',
            'qtwebengine-6.140.0*', 'qtwebengine-chromium-webengine-6.140.0*'
        )
        foreach ($pattern in $sbomPatterns) {
            Get-ChildItem -LiteralPath $sbomSource -Filter $pattern -File | Copy-Item -Destination $sbomTarget
        }
    }
    Copy-Item -LiteralPath (Join-Path $source 'docs/THIRD_PARTY_NOTICES.md') -Destination $licenses
    $projectLicense = Join-Path $source 'LICENSE'
    if (Test-Path -LiteralPath $projectLicense -PathType Leaf) {
        Copy-Item -LiteralPath $projectLicense -Destination $package
    }

    Copy-Item -LiteralPath (Join-Path $build 'dependencies/json.hpp') -Destination (Join-Path $source '3rdparty/nlohmann-json/json.hpp')
    $sourceArchive = Join-Path $package 'muse-source.zip'
    [IO.Compression.ZipFile]::CreateFromDirectory($source, $sourceArchive)
    $packagedFfmpeg = Join-Path $package 'ffmpeg.exe'
    $ffmpegVersionLine = ((& $packagedFfmpeg -version 2>&1) | Select-Object -First 1).ToString().Trim()
    if ($LASTEXITCODE -or -not $ffmpegVersionLine) { throw 'Bundled ffmpeg.exe failed version check.' }
    [ordered]@{
        revision = $revision
        workingTreeDirty = [bool]$changes
        builtAt = [DateTimeOffset]::UtcNow.ToString('o')
        architecture = 'x64'
        profile = $profile
        qtVersion = (& (Join-Path $QtRoot 'bin/qmake.exe') -query QT_VERSION).Trim()
        qtWebEngineVersion = (Get-Item -LiteralPath (Join-Path $package 'Qt6WebEngineCore.dll')).VersionInfo.FileVersion
        qtWebEngineSha256 = (Get-FileHash -LiteralPath (Join-Path $package 'Qt6WebEngineCore.dll')).Hash
        qtWebEngineExtension = (Get-Content -LiteralPath (Join-Path $licenses 'Qt/WebEngine-Attributions/provenance.json') -Raw | ConvertFrom-Json).version
        ffmpegVersion = $ffmpegVersionLine
        ffmpegSha256 = (Get-FileHash -LiteralPath $packagedFfmpeg -Algorithm SHA256).Hash
        sourceSha256 = (Get-FileHash -LiteralPath $sourceArchive -Algorithm SHA256).Hash
    } | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $package 'build-info.json') -Encoding UTF8

    @(Get-ChildItem -LiteralPath $package -Recurse -File | ForEach-Object {
        [ordered]@{
            path = $_.FullName.Substring($package.Length + 1).Replace('\', '/')
            sha256 = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
        }
    }) | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $package 'manifest-sha256.json') -Encoding UTF8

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
