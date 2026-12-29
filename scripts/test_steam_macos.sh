#!/bin/bash
# Copied next to content/ by build_steam_macos.sh, never into the depot.
set -euo pipefail
base="$(cd "$(dirname "$0")" && pwd -P)"
exe="$base/content/Y2Kmeter.app/Contents/MacOS/Y2Kmeter"
[[ -x "$exe" ]] || { echo "Run Test Steam.command in the generated test folder."; exit 1; }
if /usr/bin/pgrep -x -u "$UID" Y2Kmeter >/dev/null; then
    echo "Quit the running Y2Kmeter before this test."
    exit 1
fi
export Y2KM_DISABLE_OS_AUTOSTART=1
if [[ "$(basename "$0")" == "Test Offline.command" ]]; then
    unset SteamAppId SteamGameId
    exec "$exe" --no-steam
fi
tmp="$(mktemp -d "${TMPDIR:-/tmp}/y2kmeter-steam.XXXXXXXX")"
trap 'rm -f "$tmp/steam_appid.txt"; rmdir "$tmp"' EXIT
cd "$tmp"
printf '4972120\n' > steam_appid.txt
printf 'Start Steam and sign in first. Check Workshop in Y2Kmeter, then quit Y2Kmeter to read the result.\n'
Y2K_DIAG_LOG=1 SteamAppId=4972120 SteamGameId=4972120 "$exe"
python3 -B - "$tmp/steam_appid.txt" <<'PY'
from pathlib import Path
import sys
start = Path(sys.argv[1]).stat().st_mtime
logs = Path.home() / "Library/Y2Kmeter/Diag"
latest = max((p for p in logs.glob("Y2Kmeter_diag_*.log") if p.stat().st_mtime >= start),
             key=lambda p: p.stat().st_mtime, default=None)
if latest is None:
    sys.exit("No fresh diagnostic log. Steam connection unverified.")
if "steam backend=1 ready=1" not in latest.read_text(encoding="utf-8", errors="replace"):
    sys.exit("Steam initialization unverified. Check Steam is running and the account has app 4972120.")
print("PASS Local Steam API initialized. A Steam client depot install still needs testing.")
PY
