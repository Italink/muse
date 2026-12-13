function Assert-MuseStemBundle {
    param(
        [Parameter(Mandatory = $true)][string]$Path,
        [switch]$RequireLicenses
    )
    $bundle = (Resolve-Path -LiteralPath $Path -ErrorAction Stop).ProviderPath
    $assets = @(
        'manifest.json', 'scnet-0.4875-fp16.onnx', 'scnet-0.975-fp16.onnx', 'scnet-1.95-fp16.onnx',
        'scnet-fp16.weights.bin', 'runtime/onnxruntime.dll', 'runtime/DirectML.dll'
    )
    if ($RequireLicenses) {
        $assets += @(
            'SCNet-LICENSE.txt',
            'SCNet-WEIGHTS-LICENSE-EVIDENCE.md',
            'SCNet-WEIGHTS-LICENSE-SNAPSHOT.jsonl',
            'demixr-export-LICENSE'
        )
    }
    foreach ($asset in $assets) {
        if (-not (Test-Path -LiteralPath (Join-Path $bundle $asset) -PathType Leaf)) {
            throw "Missing stem asset: $asset. All three performance presets require a complete SCNet bundle."
        }
    }
    $manifest = Get-Content -LiteralPath (Join-Path $bundle 'manifest.json') -Raw -Encoding UTF8 | ConvertFrom-Json
    if ($manifest.model -ne 'scnet') { throw 'Use a distributable SCNet stem bundle.' }
    if ($RequireLicenses -and -not (Test-Path -LiteralPath (Join-Path $bundle 'runtime/licenses') -PathType Container)) {
        throw 'The SCNet bundle must include its runtime licenses.'
    }
    return $bundle
}
