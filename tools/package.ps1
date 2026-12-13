param(
    [string]$BuildDirectory,
    [string]$OutputDirectory,
    [string]$QtSource,
    [switch]$SkipBuild
)

$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8
$OutputEncoding = [Console]::OutputEncoding

function Invoke-PackageNative([string]$Executable, [string[]]$Arguments) {
    $nativeErrorPreference = $ErrorActionPreference
    try {
        $ErrorActionPreference = 'Continue'
        & $Executable @Arguments
        $nativeExitCode = $LASTEXITCODE
    } finally { $ErrorActionPreference = $nativeErrorPreference }
    if ($nativeExitCode -ne 0) { throw "$Executable failed with exit code $nativeExitCode" }
}

$packageRoot = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
if (-not $BuildDirectory) { $BuildDirectory = Join-Path $packageRoot 'build/windows-msvc-release' }
if (-not $OutputDirectory) { $OutputDirectory = Join-Path $packageRoot 'build/dist' }
if (-not $env:QTDIR) { throw 'Set QTDIR and load the MSVC developer environment first.' }
if (-not $QtSource) { $QtSource = Join-Path (Split-Path -Parent $env:QTDIR) 'src' }
$packageQtLicenses = Join-Path $QtSource 'LICENSES'
if (-not (Test-Path -LiteralPath $packageQtLicenses)) { throw 'Pass -QtSource pointing to the corresponding Qt source tree with LICENSES.' }

Push-Location -LiteralPath $packageRoot
try {
    if (-not $SkipBuild) {
        Invoke-PackageNative -Executable cmake -Arguments @('--preset', 'windows-msvc-release', '-B', $BuildDirectory)
        Invoke-PackageNative -Executable cmake -Arguments @('--build', $BuildDirectory, '--parallel', '8')
        Invoke-PackageNative -Executable ctest -Arguments @('--test-dir', $BuildDirectory, '--output-on-failure')
    }
    $packageRevision = (git rev-parse --short HEAD).Trim()
    $packageName = 'muse-windows-x64-' + $packageRevision + '-' + (Get-Date -Format 'yyyyMMdd-HHmmss')
    $packagePath = Join-Path ([System.IO.Path]::GetFullPath($OutputDirectory)) $packageName
    [void](New-Item -ItemType Directory -Path $packagePath)
    Invoke-PackageNative -Executable cmake -Arguments @('--install', $BuildDirectory, '--prefix', $packagePath)
    $packageBin = Join-Path $packagePath 'bin'
    $packageExe = Join-Path $packageBin 'AlgorithmConsole.exe'
    if (Test-Path -LiteralPath (Join-Path $packageBin 'stems/scnet-0.975-fp16.onnx')) {
        foreach ($packagePresetModel in @('scnet-0.4875-fp16.onnx', 'scnet-0.975-fp16.onnx', 'scnet-1.95-fp16.onnx')) {
            if (-not (Test-Path -LiteralPath (Join-Path $packageBin ('stems/' + $packagePresetModel)))) {
                throw "Missing performance preset model: $packagePresetModel"
            }
        }
        foreach ($packagePreset in @(@{Name='LowLatency'; Value='latency'}, @{Name='Balanced'; Value='balanced'}, @{Name='Quality'; Value='quality'})) {
            $packagePresetCommand = '@echo off' + "`r`n" +
                'start "" "%~dp0bin\AlgorithmConsole.exe" --stems --stem-models "%~dp0bin\stems" --stem-performance ' + $packagePreset.Value
            $packagePresetCommand | Set-Content -Encoding ASCII -LiteralPath (Join-Path $packagePath ('Start-' + $packagePreset.Name + '.cmd'))
        }
    }
    $packageNativeDependencies = @(& (Join-Path $PSScriptRoot 'deploy-qt.ps1') -Executable $packageExe)
    $packageLicenseRoot = Join-Path $packagePath 'share/licenses/muse'
    Copy-Item -LiteralPath 'LICENSE' -Destination (Join-Path $packagePath 'LICENSE')
    Copy-Item -LiteralPath $packageQtLicenses -Destination (Join-Path $packageLicenseRoot 'qt') -Recurse
    Copy-Item -LiteralPath 'docs/THIRD_PARTY_NOTICES.md' -Destination $packageLicenseRoot
    if ($packageNativeDependencies -contains 'zstd.dll') {
        Copy-Item -LiteralPath '3rdparty/zstd-runtime/LICENSE' -Destination (Join-Path $packageLicenseRoot 'zstd-LICENSE')
    }
    if (Test-Path -LiteralPath (Join-Path $env:QTDIR 'sbom')) {
        Copy-Item -LiteralPath (Join-Path $env:QTDIR 'sbom') -Destination (Join-Path $packageLicenseRoot 'qt-sbom') -Recurse
    }
    $packageSource = Join-Path $packagePath 'source'
    [void](New-Item -ItemType Directory -Path $packageSource)
    Add-Type -AssemblyName System.IO.Compression
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $packageSourceZip = [System.IO.Compression.ZipFile]::Open((Join-Path $packageSource 'muse-source.zip'), [System.IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($packageFile in (git -c core.quotepath=false ls-files --cached)) {
            $packageSourceFile = Join-Path $packageRoot $packageFile
            if (Test-Path -LiteralPath $packageSourceFile -PathType Leaf) {
                [void][System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($packageSourceZip, $packageSourceFile, $packageFile, [System.IO.Compression.CompressionLevel]::Fastest)
            }
        }
    } finally { $packageSourceZip.Dispose() }
    Get-Content -Encoding UTF8 -LiteralPath 'docs/package-readme.txt' | Set-Content -Encoding UTF8 -LiteralPath (Join-Path $packagePath 'README.txt')
    $packageManifest = [ordered]@{
        revision = (git rev-parse HEAD).Trim()
        workingTreeDirty = [bool](git status --porcelain)
        builtAt = [DateTimeOffset]::Now.ToString('o')
        qtSourceRevision = (git -C $QtSource rev-parse HEAD).Trim()
        files = @(Get-ChildItem -LiteralPath $packagePath -Recurse -File | ForEach-Object {
            [ordered]@{ path = $_.FullName.Substring($packagePath.Length + 1).Replace('\', '/'); sha256 = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash }
        })
    }
    $packageManifest | ConvertTo-Json -Depth 5 | Set-Content -Encoding UTF8 -LiteralPath (Join-Path $packagePath 'manifest.json')
    $packageArchive = $packagePath + '.zip'
    [System.IO.Compression.ZipFile]::CreateFromDirectory($packagePath, $packageArchive, [System.IO.Compression.CompressionLevel]::Fastest, $false)
    [ordered]@{ directory = $packagePath; archive = $packageArchive; sha256 = (Get-FileHash -LiteralPath $packageArchive -Algorithm SHA256).Hash } | ConvertTo-Json
} finally { Pop-Location }
