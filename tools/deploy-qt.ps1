param(
    [string]$Executable,
    [string]$QtRoot = $env:QTDIR,
    [string]$SkipPluginTypes = 'generic,networkinformation'
)

$ErrorActionPreference = 'Stop'

function Copy-NativeDependencies([string]$Executable, [string]$BinDirectory, [string]$QtBinDirectory) {
    $nativeQueue = New-Object 'System.Collections.Generic.Queue[string]'
    $nativeCopied = New-Object 'System.Collections.Generic.List[string]'
    Get-ChildItem -LiteralPath $BinDirectory -Recurse -Filter '*.dll' -File | ForEach-Object { $nativeQueue.Enqueue($_.FullName) }
    $nativeQueue.Enqueue($Executable)
    while ($nativeQueue.Count) {
        $nativeModule = $nativeQueue.Dequeue()
        $nativeImports = @(dumpbin /DEPENDENTS $nativeModule)
        if ($LASTEXITCODE -ne 0) { throw "Cannot inspect native imports: $nativeModule" }
        foreach ($nativeLine in $nativeImports) {
            if ($nativeLine -notmatch '^\s+([A-Za-z0-9_.-]+\.dll)\s*$') { continue }
            $nativeName = $Matches[1]
            if ($nativeName -match '^(api-ms-|ext-ms-)' -or
                (Test-Path -LiteralPath (Join-Path $BinDirectory $nativeName)) -or
                (Test-Path -LiteralPath (Join-Path (Split-Path -Parent $nativeModule) $nativeName)) -or
                (Test-Path -LiteralPath (Join-Path $env:WINDIR ('System32/' + $nativeName)))) { continue }
            $nativeSource = $null
            foreach ($nativeDirectory in @($QtBinDirectory) + $env:Path.Split(';')) {
                if (-not $nativeDirectory) { continue }
                $nativeCandidate = Join-Path $nativeDirectory.Trim('"') $nativeName
                if (Test-Path -LiteralPath $nativeCandidate -PathType Leaf) { $nativeSource = $nativeCandidate; break }
            }
            if (-not $nativeSource) { throw "Missing native dependency: $nativeName" }
            $nativeDestination = Join-Path $BinDirectory $nativeName
            Copy-Item -LiteralPath $nativeSource -Destination $nativeDestination
            $nativeQueue.Enqueue($nativeDestination)
            $nativeCopied.Add($nativeName)
        }
    }
    return $nativeCopied.ToArray()
}

$deploymentRoot = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
if (-not $Executable) { $Executable = Join-Path $deploymentRoot 'build/windows-msvc-release/examples/algorithmconsole/AlgorithmConsole.exe' }
$Executable = (Resolve-Path -LiteralPath $Executable).Path
$deploymentBin = Split-Path -Parent $Executable
if (-not $QtRoot) { throw 'Set QTDIR or pass -QtRoot, and load the MSVC developer environment first.' }
$deploymentQtBin = Join-Path $QtRoot 'bin'
$deploymentTool = Join-Path $deploymentQtBin 'windeployqt.exe'
$nativeErrorPreference = $ErrorActionPreference
try {
    $ErrorActionPreference = 'Continue'
    & $deploymentTool --release --no-compiler-runtime --no-translations --include-plugins qoffscreen `
        --skip-plugin-types $SkipPluginTypes --dir $deploymentBin $Executable | Out-Host
    $nativeExitCode = $LASTEXITCODE
} finally { $ErrorActionPreference = $nativeErrorPreference }
if ($nativeExitCode -ne 0) { throw "windeployqt failed with exit code $nativeExitCode" }

if (-not $env:VCToolsRedistDir) { throw 'VCToolsRedistDir is missing; load the MSVC developer environment first.' }
$deploymentCrt = Join-Path $env:VCToolsRedistDir 'x64/Microsoft.VC143.CRT'
if (-not (Test-Path -LiteralPath $deploymentCrt)) { throw 'The MSVC app-local CRT directory was not found.' }
Get-ChildItem -LiteralPath $deploymentCrt -Filter '*.dll' -File | Copy-Item -Destination $deploymentBin
$deploymentDependencies = @(Copy-NativeDependencies $Executable $deploymentBin $deploymentQtBin)
if (Test-Path -LiteralPath (Join-Path $deploymentBin 'zstd.dll')) {
    Copy-Item -LiteralPath (Join-Path $deploymentRoot '3rdparty/zstd-runtime/LICENSE') -Destination (Join-Path $deploymentBin 'zstd-LICENSE')
}
$deploymentDependencies
