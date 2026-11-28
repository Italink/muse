param(
    [Parameter(Mandatory=$true)][string]$DiscoveryPath,
    [string]$PackagePath = (Join-Path $PSScriptRoot '../wallpapers/rain-glass'),
    [string]$OutputPath = (Join-Path $PSScriptRoot '../build/rain-glass-verification')
)
$ErrorActionPreference = 'Stop'
$PackagePath = (Resolve-Path -LiteralPath $PackagePath).Path
$packageId=(Get-Content -Encoding utf8 -LiteralPath (Join-Path $PackagePath 'wallpaper.json') -Raw | ConvertFrom-Json).id
if((Resolve-Path -LiteralPath $DiscoveryPath).Path -eq (Join-Path $env:LOCALAPPDATA 'muse/mcp.json')){throw 'Use an isolated preview host, not the daily desktop'}
$null = New-Item -ItemType Directory -Path $OutputPath -Force
$OutputPath = (Resolve-Path -LiteralPath $OutputPath).Path
$connection = Get-Content -LiteralPath $DiscoveryPath -Raw | ConvertFrom-Json
$headers = @{Authorization="Bearer $($connection.token)";Accept='application/json, text/event-stream';'MCP-Protocol-Version'='2025-11-25'}
$calls = [Collections.Generic.List[object]]::new()
function Rpc($method,$parameters) {
    $body = @{jsonrpc='2.0';id=1;method=$method;params=$parameters} | ConvertTo-Json -Depth 100 -Compress
    $response = Invoke-RestMethod -Uri $connection.url -Method Post -Headers $headers -ContentType 'application/json; charset=utf-8' -Body ([Text.Encoding]::UTF8.GetBytes($body))
    if ($response.error) {throw ($response.error|ConvertTo-Json -Compress)}
    if ($response.result.isError) {throw ($response.result.content|ConvertTo-Json -Compress)}
    return $response.result
}
function Value($result) {
    if ($result.structuredContent) {return $result.structuredContent}
    return ($result.content|Where-Object type -eq 'text'|Select-Object -First 1).text|ConvertFrom-Json
}
function Call($name,$arguments) {
    $result=Rpc 'tools/call' @{name=$name;arguments=$arguments}
    $summary=if($name -eq 'muse_install_package'){@{kind=$arguments.kind;replace=$arguments.replace;validateOnly=$arguments.validateOnly;fileCount=$arguments.files.Count}}else{$arguments}
    $calls.Add(@{name=$name;arguments=$summary;result=(Value $result)})
    return $result
}
function WaitReady {
    for($i=0;$i -lt 60;$i++) {
        $state=Value (Call 'muse_get_state' @{})
        if($state.wallpaper.id -eq $packageId -and $state.wallpaper.ready -and $state.wallpaper.page.loaded) {
            if($state.wallpaper.page.errors.Count) {throw 'Host page reported errors'}
            return $state
        }
        Start-Sleep -Milliseconds 250
    }
    throw 'Wallpaper did not become ready within 15 seconds'
}
function Capture($name) {
    $capture=Call 'muse_capture' @{target='wallpaper'}
    $image=$capture.content|Where-Object type -eq 'image'|Select-Object -First 1
    if(-not $image){throw 'Host capture did not return an image'}
    [IO.File]::WriteAllBytes((Join-Path $OutputPath $name),[Convert]::FromBase64String($image.data))
}
$null=Rpc 'initialize' @{protocolVersion='2025-11-25';capabilities=@{};clientInfo=@{name='rain-glass-host-check';version='1'}}
$null=Invoke-RestMethod -Uri $connection.url -Method Post -Headers $headers -ContentType 'application/json' -Body '{"jsonrpc":"2.0","method":"notifications/initialized"}'
$schema=Rpc 'tools/list' @{}
$schema|ConvertTo-Json -Depth 100|Set-Content -LiteralPath (Join-Path $OutputPath 'host-tool-schemas.json') -Encoding utf8
$before=Value (Call 'muse_get_state' @{})
$report=@{runtime='muse 0.3.1 / Qt WebEngine / isolated file-audio preview';before=$before;ok=$false}
try {
    $files=@(Get-ChildItem -LiteralPath $PackagePath -File|ForEach-Object {
        if($_.Extension -in @('.png','.jpg','.webp')) {@{path=$_.Name;base64=[Convert]::ToBase64String([IO.File]::ReadAllBytes($_.FullName))}}
        else {@{path=$_.Name;text=[IO.File]::ReadAllText($_.FullName)}}
    })
    $report.files=@(Get-ChildItem -LiteralPath $PackagePath -File|Get-FileHash -Algorithm SHA256|Select-Object Path,Hash)
    $report.validation=Value (Call 'muse_install_package' @{kind='wallpaper';validateOnly=$true;replace=$true;files=$files})
    $report.installation=Value (Call 'muse_install_package' @{kind='wallpaper';replace=$true;files=$files})
    $null=Call 'muse_apply_wallpaper' @{id=$packageId}
    $report.applied=WaitReady
    Start-Sleep -Seconds 1
    Capture 'host-preview.png'
    foreach($position in @('front','back')){
        $null=Call 'muse_set_settings' @{kind='wallpaper';id=$packageId;values=@{spectrumPosition=$position}}
        Start-Sleep -Milliseconds 350
        Capture "host-pane-$position.png"
        $w=(Value (Call 'muse_get_state' @{})).wallpaper
        if($w.settings.spectrumPosition -ne $position -or $w.page.errors.Count){throw 'Display pane setting failed'}
    }
    $report.positionsVerified=@('front','back')
    $patch=@{sceneMotion=$true;motionAmount=.75;depthStrength=1.2;musicReactive=$false;reactivity=1.1;showSpectrum=$false;gain=1.25;advanced=$false;audioSource='mix';analysisGainDb=3;spectrumPosition='back';curtainCount=156}
    $null=Call 'muse_set_settings' @{kind='wallpaper';id=$packageId;values=$patch}
    $null=Call 'muse_reload_packages' @{}
    $persisted=WaitReady
    foreach($key in $patch.Keys){if($persisted.wallpaper.settings.$key -ne $patch[$key]){throw "Setting lost after reload: $key"}}
    $report.hiddenValuesPersisted=$true
    $null=Call 'muse_set_settings' @{kind='wallpaper';id=$packageId;values=@{musicReactive=$true;showSpectrum=$true;advanced=$true}}
    $enabled=Value (Call 'muse_get_state' @{})
    if($enabled.wallpaper.settings.reactivity -ne 1.1 -or $enabled.wallpaper.settings.gain -ne 1.25){throw 'Hidden values changed when controls were re-enabled'}
    if($enabled.wallpaper.settings.spectrumPosition -ne 'back' -or $enabled.wallpaper.settings.curtainCount -ne 156){throw 'Hidden display-pane fields changed'}
    $null=Call 'muse_set_settings' @{kind='wallpaper';id=$packageId;values=@{};reset=$true}
    $samples=@()
    for($i=0;$i -lt 8;$i++) {
        $sample=Value (Call 'muse_get_state' @{})
        $samples+=@{time=$sample.audioFrame.timeSeconds;bands=$sample.audioFrame.bands;ready=$sample.wallpaper.ready;generation=$sample.wallpaper.generation;errors=$sample.wallpaper.page.errors}
        if($i -in @(0,3,7)){Capture "host-sample-$i.png"}
        Start-Sleep -Milliseconds 1800
    }
    $report.audioSamples=$samples
    $peaks=@($samples|ForEach-Object{($_.bands|Measure-Object -Maximum).Maximum})
    if(($peaks|Measure-Object -Maximum).Maximum -le 0){throw 'No nonzero Host audio observed'}
    if(($samples|Where-Object{-not $_.ready -or $_.errors.Count}).Count){throw 'Readiness or page errors during audio test'}
    $report.peakRange=@(($peaks|Measure-Object -Minimum).Minimum,($peaks|Measure-Object -Maximum).Maximum)
    $report.after=Value (Call 'muse_get_state' @{})
    $report.ok=$true
    'PASS Host complete-package validation/install, Bridge readiness, settings persistence/reset, file audio changes and actual captures'
} finally {
    $report.calls=$calls
    $report|ConvertTo-Json -Depth 100|Set-Content -LiteralPath (Join-Path $OutputPath 'host-report.json') -Encoding utf8
}
