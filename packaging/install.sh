#!/usr/bin/env bash
# Zero-sudo User-Space Installer for Y2Kmeter CLI (macOS)
# Usage: curl -fsSL https://raw.githubusercontent.com/sweetorange1/Y2Kmeter/main/packaging/install.sh | bash
set -euo pipefail

REPO="sweetorange1/Y2Kmeter"
VERSION="${Y2KMETER_VERSION:-latest}"
APP_DIR="${Y2KMETER_APP_DIR:-$HOME/Applications}"
BIN_DIR="${Y2KMETER_BIN_DIR:-$HOME/.local/bin}"

if [[ "$(uname -s)" != "Darwin" ]]; then
  echo "This installer is for macOS. On Windows PowerShell run:"
  echo "  irm https://raw.githubusercontent.com/$REPO/main/packaging/install.ps1 | iex"
  exit 1
fi

API_URL="https://api.github.com/repos/$REPO/releases/latest"
if [[ "$VERSION" != "latest" ]]; then
  TAG="${VERSION#v}"
  API_URL="https://api.github.com/repos/$REPO/releases/tags/v$TAG"
fi

echo "Fetching release metadata from $API_URL..."
DMG_URL="$(curl -fsSL -H "User-Agent: y2kmeter-installer" "$API_URL" \
  | python3 -c '
import json, sys
rel = json.load(sys.stdin)
for a in rel.get("assets", []):
    name = a.get("name", "")
    if name.lower().endswith(".dmg"):
        print(a["browser_download_url"])
        sys.exit(0)
sys.exit(1)
' || true)"

if [[ -z "$DMG_URL" ]]; then
  echo "No macOS .dmg asset found in release ($VERSION)."
  echo "Try Homebrew instead: brew install --cask y2kmeter"
  exit 1
fi

TMP_DIR="$(mktemp -d)"
MOUNT_DIR="$TMP_DIR/mnt"
DMG_FILE="$TMP_DIR/Y2Kmeter.dmg"
cleanup() {
  if [[ -d "$MOUNT_DIR" ]]; then
    hdiutil detach "$MOUNT_DIR" -quiet 2>/dev/null || true
  fi
  rm -rf "$TMP_DIR"
}
trap cleanup EXIT

echo "Downloading $DMG_URL..."
curl -fsSL -L -o "$DMG_FILE" "$DMG_URL"

mkdir -p "$MOUNT_DIR" "$APP_DIR" "$BIN_DIR"
hdiutil attach "$DMG_FILE" -mountpoint "$MOUNT_DIR" -nobrowse -quiet

APP_SRC="$(find "$MOUNT_DIR" -maxdepth 2 -name "Y2Kmeter.app" -print -quit)"
if [[ -z "$APP_SRC" ]]; then
  echo "Could not locate Y2Kmeter.app inside DMG."
  exit 1
fi

rm -rf "$APP_DIR/Y2Kmeter.app"
cp -R "$APP_SRC" "$APP_DIR/Y2Kmeter.app"

BIN_TARGET="$APP_DIR/Y2Kmeter.app/Contents/MacOS/Y2Kmeter"
ln -sf "$BIN_TARGET" "$BIN_DIR/y2kmeter"

if [[ -w "/usr/local/bin" ]]; then
  ln -sf "$BIN_TARGET" "/usr/local/bin/y2kmeter"
elif [[ -w "/opt/homebrew/bin" ]]; then
  ln -sf "$BIN_TARGET" "/opt/homebrew/bin/y2kmeter"
fi

echo "Installed Y2Kmeter.app to $APP_DIR/Y2Kmeter.app"
echo "Linked CLI binary at $BIN_DIR/y2kmeter"
if [[ ":$PATH:" != *":$BIN_DIR:"* ]]; then
  echo "Note: add $BIN_DIR to your PATH (e.g., export PATH=\"$BIN_DIR:\$PATH\" in ~/.zshrc)"
fi

"$BIN_DIR/y2kmeter" --version
