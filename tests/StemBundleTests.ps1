$ErrorActionPreference = 'Stop'
$repository = Split-Path -Parent $PSScriptRoot
. (Join-Path $repository 'tools/StemBundle.ps1')
$temporaryParent = [IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd('\', '/')
$testName = 'muse-stem-bundle-' + [Guid]::NewGuid().ToString('N')
$testRoot = Join-Path $temporaryParent $testName
$bundle = Join-Path $testRoot 'stems'

function Require-Rejection([scriptblock]$Action, [string]$Expected) {
    $rejected = $false
    try { & $Action | Out-Null }
    catch {
        if ($_.Exception.Message -notlike "*$Expected*") { throw }
        $rejected = $true
    }
    if (-not $rejected) { throw "Expected rejection: $Expected" }
}

try {
    [void][IO.Directory]::CreateDirectory((Join-Path $bundle 'runtime/licenses'))
    foreach ($asset in @('scnet-0.4875-fp16.onnx', 'scnet-fp16.weights.bin', 'runtime/onnxruntime.dll',
                         'runtime/DirectML.dll', 'SCNet-LICENSE.txt', 'SCNet-WEIGHTS-LICENSE-EVIDENCE.md',
                         'SCNet-WEIGHTS-LICENSE-SNAPSHOT.jsonl', 'demixr-export-LICENSE')) {
        [IO.File]::WriteAllText((Join-Path $bundle $asset), 'asset-presence-fixture')
    }
    [IO.File]::WriteAllText((Join-Path $bundle 'manifest.json'), '{"model":"scnet"}')
    Require-Rejection { Assert-MuseStemBundle -Path $bundle } 'Missing stem asset: scnet-0.975-fp16.onnx'
    foreach ($script in @('build-muse.ps1', 'package-muse.ps1')) {
        $trapDirectory = Join-Path $testRoot 'unexpected-build'
        $arguments = @{StemBundle=$bundle}
        if ($script -eq 'build-muse.ps1') { $arguments.BuildDirectory = $trapDirectory }
        else { $arguments.OutputDirectory = $trapDirectory }
        Require-Rejection { & (Join-Path $repository ('tools/' + $script)) @arguments } 'Missing stem asset: scnet-0.975-fp16.onnx'
        if (Test-Path -LiteralPath $trapDirectory) { throw 'Invalid bundle started a build or package operation' }
    }
    [IO.File]::WriteAllText((Join-Path $bundle 'scnet-0.975-fp16.onnx'), 'asset-presence-fixture')
    Require-Rejection { Assert-MuseStemBundle -Path $bundle } 'Missing stem asset: scnet-1.95-fp16.onnx'
    [IO.File]::WriteAllText((Join-Path $bundle 'scnet-1.95-fp16.onnx'), 'asset-presence-fixture')
    $accepted = Assert-MuseStemBundle -Path $bundle -RequireLicenses
    if ($accepted -ne $bundle) { throw 'Complete bundle did not resolve to its original path' }
    Remove-Item -LiteralPath (Join-Path $bundle 'scnet-fp16.weights.bin')
    Require-Rejection { Assert-MuseStemBundle -Path $bundle } 'Missing stem asset: scnet-fp16.weights.bin'
    Write-Output 'Partial presets rejected before build/package; complete assets accepted; missing shared weights rejected'
} finally {
    $owned = Get-Item -LiteralPath $testRoot -Force -ErrorAction SilentlyContinue
    if ($owned -and $owned.PSIsContainer -and $owned.Parent.FullName -eq $temporaryParent -and
        $owned.Name -eq $testName -and -not ($owned.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        Remove-Item -LiteralPath $owned.FullName -Recurse -Force
    }
}
