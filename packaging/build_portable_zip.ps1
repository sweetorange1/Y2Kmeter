# Build a zero-UAC Windows Portable CLI + Standalone ZIP for AI agents & GitHub Releases.
param(
    [string]$StandaloneDir = "",
    [string]$Version = "3.9.1",
    [string]$OutZip = ""
)

$ErrorActionPreference = "Stop"
$RepoRoot = Split-Path -Parent $PSScriptRoot

if (-not $StandaloneDir) {
    $candidates = @(
        (Join-Path $RepoRoot "cmake-build-release-visual-studio\Y2Kmeter_artefacts\Release\Standalone"),
        (Join-Path $RepoRoot "build\msvc\Y2Kmeter_artefacts\Release\Standalone")
    )
    $StandaloneDir = $candidates | Where-Object { Test-Path (Join-Path $_ "Y2Kmeter.exe") } | Select-Object -First 1
}
if (-not $StandaloneDir -or -not (Test-Path (Join-Path $StandaloneDir "Y2Kmeter.exe"))) {
    throw "Y2Kmeter.exe not found. Pass -StandaloneDir <path>."
}
if (-not $OutZip) {
    $distDir = Join-Path $RepoRoot "dist"
    New-Item -ItemType Directory -Force -Path $distDir | Out-Null
    $OutZip = Join-Path $distDir "Y2Kmeter_Portable_${Version}_win64.zip"
}

$stage = Join-Path $env:TEMP ("y2kmeter_portable_stage_" + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Force -Path $stage | Out-Null
try {
    $files = @("Y2Kmeter.exe", "y2kmeter.com", "projectM-4.dll", "glew32.dll", "msvcp140.dll", "vcruntime140.dll", "vcruntime140_1.dll")
    foreach ($f in $files) {
        $src = Join-Path $StandaloneDir $f
        if (Test-Path $src) { Copy-Item -LiteralPath $src -Destination $stage -Force }
    }
    foreach ($doc in @("SKILL.md", "llms.txt", "LICENSE")) {
        $src = Join-Path $RepoRoot $doc
        if (Test-Path $src) { Copy-Item -LiteralPath $src -Destination $stage -Force }
    }
    if (Test-Path $OutZip) { Remove-Item -LiteralPath $OutZip -Force }
    Compress-Archive -Path (Join-Path $stage "*") -DestinationPath $OutZip -CompressionLevel Optimal
    $hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $OutZip).Hash.ToLowerInvariant()
    Write-Output "Built: $OutZip"
    Write-Output "SHA256: $hash"
}
finally {
    Remove-Item -LiteralPath $stage -Recurse -Force -ErrorAction SilentlyContinue
}
