# Y2Kmeter Package Manager Distribution Manifests (P11-B)

This directory contains ready-to-submit manifests for Windows (`winget`, `scoop`) and macOS (`homebrew-cask`), allowing developers and producers to install Y2Kmeter with a single command:

- **Winget**: `winget install iisaac.Y2Kmeter`
- **Scoop**: `scoop bucket add extras && scoop install y2kmeter`
- **Homebrew**: `brew install --cask y2kmeter`

## Release Update Workflow

After publishing the final packaged installers to GitHub Releases (`v<version>`), run one command to fill exact SHA-256 hashes across all three manifests (starting from `v3.9.0`, macOS is split into Apple Silicon and Intel `.dmg` packages to reduce download size by ~40%–42%):

```powershell
py packaging/update_hashes.py --version 3.9.0 `
    --win-exe dist/Y2Kmeter_Setup_3.9.0_x64.exe `
    --mac-arm64-dmg dist/Y2Kmeter-3.9.0-Apple-Silicon.dmg `
    --mac-intel-dmg dist/Y2Kmeter-3.9.0-Intel.dmg
```

## Upstream Submission Checklist

1. **Winget (`microsoft/winget-pkgs`)**
   - Validate locally: `winget validate --manifest packaging/winget`
   - Submit PR placing the 4 YAML files under `manifests/i/iisaac/Y2Kmeter/<version>/` (or run `wingetcreate update iisaac.Y2Kmeter`).
2. **Scoop (`ScoopInstaller/Extras`)**
   - Validate locally: `scoop install packaging/scoop/y2kmeter.json`
   - Submit PR adding `bucket/y2kmeter.json`. `checkver` + `autoupdate` will track future GitHub Releases automatically.
3. **Homebrew Cask (`Homebrew/homebrew-cask`)**
   - Validate on macOS: `brew audit --cask --new packaging/homebrew/y2kmeter.rb && brew style packaging/homebrew/y2kmeter.rb`
   - Submit PR adding `Casks/y/y2kmeter.rb`.
