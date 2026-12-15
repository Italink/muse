param(
    [string]$Repo = "Italink/muse",
    [string]$Tag = "latest"
)

$ErrorActionPreference = "Stop"
$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$baseUrl = if ($Tag -eq "latest") {
    "https://github.com/$Repo/releases/latest/download"
} else {
    "https://github.com/$Repo/releases/download/$Tag"
}

$assets = @(
    @{ Name = "aurora-loop.webm"; Dest = "wallpapers\aurora-night\assets\aurora-loop.webm" },
    @{ Name = "aurora-loop-1080p.mp4"; Dest = "wallpapers\aurora-night\assets\aurora-loop-1080p.mp4" },
    @{ Name = "summer-breeze-loop.webm"; Dest = "wallpapers\summer-breeze\assets\summer-breeze-loop.webm" },
    @{ Name = "summer-breeze-loop-1080p.mp4"; Dest = "wallpapers\summer-breeze\assets\summer-breeze-loop-1080p.mp4" },
    @{ Name = "itachi-state-a-loop.webm"; Dest = "wallpapers\itachi-night\assets\state-a-loop.webm" },
    @{ Name = "itachi-state-a-loop-1080p.mp4"; Dest = "wallpapers\itachi-night\assets\state-a-loop-1080p.mp4" },
    @{ Name = "itachi-state-b-awakening.webm"; Dest = "wallpapers\itachi-night\assets\state-b-awakening.webm" },
    @{ Name = "itachi-state-b-awakening-1080p.mp4"; Dest = "wallpapers\itachi-night\assets\state-b-awakening-1080p.mp4" },
    @{ Name = "maou-shining-star.mp3"; Dest = "apps\muse-web\assets\default-track.mp3" }
)

foreach ($asset in $assets) {
    $destPath = Join-Path $RepoRoot $asset.Dest
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $destPath) | Out-Null
    $url = "$baseUrl/$($asset.Name)"
    Write-Host "Downloading $($asset.Name) -> $($asset.Dest)..."
    Invoke-WebRequest -Uri $url -OutFile $destPath -UseBasicParsing
    $sizeMb = [math]::Round((Get-Item $destPath).Length / 1MB, 2)
    Write-Host "  OK ($sizeMb MB)"
}
