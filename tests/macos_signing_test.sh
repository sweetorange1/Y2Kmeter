#!/bin/bash
# Run with bash. No keychain, app bundle, signing key or installer is used.
set -eu
root="$(cd "$(dirname "$0")/.." && pwd)"
signer="$root/scripts/macos_sign.sh"
fingerprint=1111111111111111111111111111111111111111
export Y2KM_PREVIOUS_APP="$root/tests"

security() {
  echo '  1) 0000000000000000000000000000000000000000 "Unrelated"'
  if [[ "$scenario" != missing ]]; then
    echo "  2) $fingerprint \"Y2Kmeter Local Code Signing\""
    echo "  1) $fingerprint \"Y2Kmeter Local Code Signing\""
  fi
  if [[ "$scenario" == ambiguous ]]; then
    echo '  3) 2222222222222222222222222222222222222222 "Y2Kmeter Local Code Signing"'
  fi
}

plutil() {
  case "$2" in
    CFBundleIdentifier) echo cn.iisaacbeats.Y2Kmeter ;;
    NSScreenCaptureUsageDescription) [[ "$scenario" != missing_usage ]] && echo screen ;;
    NSMicrophoneUsageDescription) echo input ;;
    *) return 1 ;;
  esac
}

codesign() {
  case "$1 $2" in
    "--display --verbose=2")
      if [[ "$scenario" == migration ]]; then echo Signature=adhoc; else echo Signature=CMS; fi ;;
    "--display -r-")
      if [[ "$scenario" == unstable ]]; then
        echo 'designated => cdhash H"0000000000000000000000000000000000000000"'
      elif [[ "$scenario" == implicit ]]; then
        echo '# designated => identifier "cn.iisaacbeats.Y2Kmeter" and certificate leaf = H"1111111111111111111111111111111111111111"'
      else
        echo 'designated => identifier "cn.iisaacbeats.Y2Kmeter" and anchor = H"1111111111111111111111111111111111111111"'
      fi ;;
    "--force --sign")
      [[ "$3" == "$fingerprint" || "$3" == "-" ]] || return 1
      echo "sign ${!#}" ;;
    "--verify --deep") [[ "$scenario" != invalid ]] ;;
    "--verify --all-architectures")
      [[ "$scenario" != changed && "$3" == -R=* ]] || return 1
      echo "check $4" ;;
    *) return 1 ;;
  esac
}

run_case() {
  local scenario="$1" expected="$2" result text
  set +e
  text="$(source "$signer" package "${3:-}" 'Test App.app' Test.vst3 2>&1)"
  result=$?
  set -e
  if [[ "$expected" == success ]]; then
    [[ "$result" == 0 ]] || { echo "$text"; exit 1; }
    if [[ "$scenario" == stable ]]; then
      [[ "$text" == *"sign Test App.app/Contents/Frameworks/libprojectM-4.dylib"*"sign Test App.app"*"check Test App.app"*"check $Y2KM_PREVIOUS_APP"*"sign Test.vst3"* ]]
    fi
  else
    [[ "$result" != 0 ]] || { echo "Unexpected success for $scenario"; exit 1; }
  fi
  echo "PASS $scenario"
}

run_case stable success
run_case implicit success
run_case migration success
run_case missing failure
run_case ambiguous failure
run_case missing_usage failure
run_case invalid failure
run_case unstable failure
run_case changed failure
run_case temporary success -
