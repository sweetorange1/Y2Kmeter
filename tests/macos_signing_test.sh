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
      if [[ "$scenario" == wrong_app ]]; then
        echo 'Identifier=example.unrelated'
      else
        echo 'Identifier=cn.iisaacbeats.Y2Kmeter'
      fi
      case "$scenario" in
        migration|migration_stream|unreadable)
          echo 'CodeDirectory v=20400 size=441200 flags=0x2(adhoc) hashes=13777+7 location=embedded'
          echo 'Signature=adhoc'
          if [[ "$scenario" == migration_stream ]]; then
            # codesign writes more diagnostics after Signature. Exceed a pipe
            # buffer so grep -q closing the reader can break the writer.
            printf '%*s\n' 262144 'more diagnostics'
          elif [[ "$scenario" == unreadable ]]; then
            return 1
          fi ;;
        migration_flags) echo 'CodeDirectory v=20500 size=4450 flags=0x10002(adhoc,runtime) hashes=20+7 location=embedded' ;;
        migration_signature|wrong_app) echo 'Signature=adhoc' ;;
        *) echo 'CodeDirectory v=20400 size=441200 flags=0x0(none) hashes=13777+7 location=embedded'
           echo 'Signature size=1800' ;;
      esac ;;
    "--display -r-")
      if [[ "$3" == "$Y2KM_PREVIOUS_APP" && "$scenario" == migration* ]]; then
        echo '# designated => cdhash H"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa" or cdhash H"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"'
      elif [[ "$scenario" == unstable ]]; then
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
      [[ "$scenario" != changed && "$3" == -R=* && "$3" != *cdhash* ]] || return 1
      if [[ "$scenario" == reverse_changed && "$4" == "$Y2KM_PREVIOUS_APP" ]]; then return 1; fi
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
    if [[ "$scenario" == migration* ]]; then
      [[ "$text" == *"First migration from ad-hoc signing"* && "$text" != *"check "* && "$text" == *"sign Test.vst3"* ]]
    elif [[ "$scenario" == stable ]]; then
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
run_case migration_stream success
run_case migration_flags success
run_case migration_signature success
run_case unreadable failure
run_case wrong_app failure
run_case reverse_changed failure
run_case missing failure
run_case ambiguous failure
run_case missing_usage failure
run_case invalid failure
run_case unstable failure
run_case changed failure
run_case temporary success -
