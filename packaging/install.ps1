# Zero-UAC User-Space Installer for Y2Kmeter CLI (Windows PowerShell)
# Usage: irm https://raw.githubusercontent.com/sweetorange1/Y2Kmeter/main/packaging/install.ps1 | iex
param(
    [string]$Version = "latest",
    [string]$InstallDir = (Join-Path $env:LOCALAPPDATA "Y2Kmeter\cli")
)

$ErrorActionPreference = "Stop"
$Repo = "sweetorange1/Y2Kmeter"

if ($Version -eq "latest") {
    $rel = Invoke-RestMethod -Uri "https://api.github.com/repos/$Repo/releases/latest" -Headers @{ "User-Agent" = "y2kmeter-installer" }
    $tag = $rel.tag_name
} else {
    $tag = if ($Version.StartsWith("v")) { $Version } else { "v$Version" }
    $rel = Invoke-RestMethod -Uri "https://api.github.com/repos/$Repo/releases/tags/$tag" -Headers @{ "User-Agent" = "y2kmeter-installer" }
}

$asset = $rel.assets | Where-Object { $_.name -match "Portable.*win64\.zip$" } | Select-Object -First 1
if (-not $asset) {
    throw "No Portable win64 ZIP found in GitHub Release $tag. Available assets: $(($rel.assets | ForEach-Object name) -join ', ')"
}

$tmpZip = Join-Path $env:TEMP ("y2kmeter_" + [guid]::NewGuid().ToString("N") + ".zip")
Write-Host "Downloading $($asset.name) ($tag)..."
Invoke-WebRequest -Uri $asset.browser_download_url -OutFile $tmpZip

New-Item -ItemType Directory -Force -Path $InstallDir | Out-Null
Expand-Archive -LiteralPath $tmpZip -DestinationPath $InstallDir -Force
Remove-Item -LiteralPath $tmpZip -Force -ErrorAction SilentlyContinue

# Add to user PATH idempotently (no admin required)
$userPath = [Environment]::GetEnvironmentVariable("Path", "User")
if (-not $userPath) { $userPath = "" }
$parts = $userPath -split ";" | Where-Object { $_ -ne "" }
if ($parts -notcontains $InstallDir) {
    [Environment]::SetEnvironmentVariable("Path", (($parts + $InstallDir) -join ";"), "User")
    $env:Path = "$InstallDir;$env:Path"
}

Write-Host "Installed Y2Kmeter CLI to $InstallDir"
& (Join-Path $InstallDir "y2kmeter.com") --version
