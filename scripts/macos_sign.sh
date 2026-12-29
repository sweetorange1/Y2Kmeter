#!/bin/bash
# Called after the last resource copy, by CMake (build) and the PKG staging step.
# The signing key stays in the build Mac's keychain. Never generate a new one on upgrade.
set -euo pipefail
mode="$1"
identity="$2"
app="$3"
shift 3
here="$(cd "$(dirname "$0")" && pwd)"
local_name='Y2Kmeter Local Code Signing'
bundle_id='cn.iisaacbeats.Y2Kmeter'
die() { echo "[Y2Kmeter] $*" >&2; exit 1; }

if [[ -z "$identity" ]]; then
  # find-identity can list the same certificate twice. Use the exact name
  # and select by fingerprint so a partial match cannot sign an update.
  identity="$(security find-identity -p codesigning | awk -F '"' -v name="$local_name" '
    $2 == name { split($1, part, /[)] +/); sub(/ +$/, "", part[2]); print part[2] }' | sort -u)"
  if [[ -z "$identity" ]]; then
    if [[ "$mode" == build || "$mode" == steam ]]; then
      identity="-"
    else
      die "Create '$local_name' once in Keychain Access (Self Signed Root, Code Signing, login), or specify --identity. For a disposable test only, use --identity -."
    fi
  elif [[ ! "$identity" =~ ^[[:xdigit:]]{40}$ ]]; then
    die "Ambiguous local signing identity. Select the original certificate with --identity."
  fi
fi

timestamp=--timestamp=none
if [[ "$identity" == "Developer ID Application:"* ]]; then
  timestamp=--timestamp
fi
if [[ "$identity" == "-" ]]; then
  echo "[WARN] Temporary ad-hoc signature. macOS may require fresh consent after each build." >&2
fi

plist="$app/Contents/Info.plist"
[[ "$(plutil -extract CFBundleIdentifier raw -o - "$plist")" == "$bundle_id" ]] ||
  die "Unexpected Standalone bundle identifier."
for key in NSMicrophoneUsageDescription NSScreenCaptureUsageDescription; do
  usage="$(plutil -extract "$key" raw -o - "$plist")" || die "Missing $key. Rebuild Standalone."
  [[ -n "$usage" ]] || die "Empty $key. Rebuild Standalone."
done

sign_bundle() {
  local bundle="$1"
  local lib="$bundle/Contents/Frameworks/libprojectM-4.dylib"
  # Sign inside out. Microphone entitlements belong to the app, not its dylib.
  if [[ "$mode" == steam ]]; then
    local steam="$bundle/Contents/MacOS/libsteam_api.dylib"
    [[ -f "$steam" && "$bundle" == "$app" ]] || die "Steam signing requires a Standalone with the embedded SDK."
    for item in "$lib" "$steam"; do
      codesign --force --sign "$identity" "$timestamp" --options runtime "$item"
    done
    codesign --force --sign "$identity" "$timestamp" --options runtime \
      --entitlements "$here/macos_steam_entitlements.plist" "$bundle"
    codesign --verify --deep --strict --all-architectures "$bundle"
    return
  fi
  [[ ! -e "$bundle/Contents/MacOS/libsteam_api.dylib" ]] || die "Steam library in a non-Steam product."
  codesign --force --sign "$identity" "$timestamp" "$lib"
  if [[ "$bundle" == "$app" ]]; then
    codesign --force --sign "$identity" "$timestamp" --entitlements "$here/macos_entitlements.plist" "$bundle"
  else
    codesign --force --sign "$identity" "$timestamp" "$bundle"
  fi
  codesign --verify --deep --strict --all-architectures "$bundle"
}

sign_bundle "$app"
if [[ "$mode" == package && "$identity" != "-" ]]; then
  requirement() { codesign --display -r- "$1" 2>&1 | sed -n 's/^[#[:space:]]*designated => //p'; }
  current="$(requirement "$app")"
  [[ "$current" == *"identifier \"$bundle_id\""* && "$current" != *cdhash* ]] ||
    die "Standalone has no stable designated requirement."
  [[ "$current" == *anchor* || "$current" == *certificate* ]] ||
    die "Standalone identity is not tied to a signer."

  previous="${Y2KM_PREVIOUS_APP:-/Applications/Y2Kmeter.app}"
  if [[ -d "$previous" ]]; then
    # codesign keeps writing after Signature. With pipefail, grep -q can
    # close the pipe early and make a valid ad-hoc match look like a failure.
    previous_info="$(LC_ALL=C codesign --display --verbose=2 "$previous" 2>&1)" ||
      die "Could not inspect the installed app's signature at $previous."
    grep -Fx "Identifier=$bundle_id" <<< "$previous_info" >/dev/null ||
      die "Unexpected signing identifier for the installed app at $previous."

    # Ad-hoc requirements contain the old binary's CDHashes. They cannot
    # identify a rebuild, even if the bundle identifier stays the same.
    if grep -E '^(Signature=adhoc[[:space:]]*$|CodeDirectory[[:space:]].*flags=0x[[:xdigit:]]+\(([^,)]+,)*adhoc[,)])' \
         <<< "$previous_info" >/dev/null; then
      echo "[WARN] First migration from ad-hoc signing may require one new consent." >&2
    else
      before="$(requirement "$previous")"
      [[ -n "$before" ]] || die "Could not read the installed app's signing requirement."
      # Identity continuity is mutual. Check both directions, not just the display name.
      codesign --verify --all-architectures -R="$before" "$app" &&
        codesign --verify --all-architectures -R="$current" "$previous" ||
        die "Signing identity changed. Check the original signing certificate and the previous app."
      echo "[Y2Kmeter] Standalone matches the previous signing identity."
    fi
  elif [[ -n "${Y2KM_PREVIOUS_APP:-}" ]]; then
    die "Y2KM_PREVIOUS_APP does not point to an app."
  else
    echo "[Y2Kmeter] No previous /Applications/Y2Kmeter.app to compare."
  fi
fi

for plugin in "$@"; do
  sign_bundle "$plugin"
done
