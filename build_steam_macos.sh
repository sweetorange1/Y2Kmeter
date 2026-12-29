#!/bin/bash
# Local development only. No uploads, publishing or changes to installed products.
set -euo pipefail
umask 077
root="$(cd "$(dirname "$0")" && pwd -P)"
die() { printf 'ERROR: %s\n' "$*" >&2; exit 1; }
[[ "$(uname -s)" == Darwin && "$EUID" != 0 ]] || die "Run as the Mac developer account."
export PATH="$PATH:/opt/homebrew/bin:/usr/local/bin:/Applications/CMake.app/Contents/bin"
for arch in x64 aarch64; do
    export PATH="$PATH:/Applications/CLion.app/Contents/bin/cmake/mac/$arch/bin:/Applications/CLion.app/Contents/bin/ninja/mac/$arch"
done
for tool in cmake ninja ctest python3 xcrun; do
    command -v "$tool" >/dev/null || die "Missing $tool"
done
sdk="${Y2KM_STEAM_SDK:-$root/../sdk}"
[[ -f "$sdk/public/steam/steam_api.h" && -f "$sdk/redistributable_bin/osx/libsteam_api.dylib" ]] ||
    die "Set Y2KM_STEAM_SDK to a Steamworks SDK directory."
sdk="$(cd "$sdk" && pwd -P)"
build="$root/build_steam_macos"
out="$root/dist-steam/mac"
[[ ! -L "$build" && ! -L "$root/dist-steam" && ! -L "$out" ]] || die "Unexpected output symlink."
if [[ -f "$build/CMakeCache.txt" ]]; then
    grep -Fx 'Y2K_STEAM_BUILD:BOOL=ON' "$build/CMakeCache.txt" >/dev/null ||
        die "Refusing to reuse a non-Steam cache."
fi

cmake -S "$root" -B "$build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET=12.3 \
    '-DCMAKE_OSX_ARCHITECTURES=x86_64;arm64' -DY2K_INSTALL_PLUGINS=OFF \
    -DY2K_STEAM_BUILD=ON -DY2KM_STEAM_SDK="$sdk" -DY2K_ENABLE_LTO=ON \
    -DY2KM_MAC_SIGN_IDENTITY="${Y2KM_MAC_SIGN_IDENTITY:-}"
cmake --build "$build" --config Release --parallel 6 --target \
    Y2Kmeter_steam_macos_launch_test Y2Kmeter_workshop_test Y2Kmeter_Standalone
python3 -B - "$build" <<'PY'
from pathlib import Path
import os, subprocess, sys, tempfile
with tempfile.TemporaryDirectory(prefix="y2km-ctest-") as folder:
    home, tmp = Path(folder) / "home", Path(folder) / "tmp"
    home.mkdir()
    tmp.mkdir()
    env = dict(os.environ, HOME=str(home), CFFIXED_USER_HOME=str(home), TMPDIR=str(tmp) + "/",
               Y2KM_TEST_MODE="1", Y2KM_DISABLE_OS_AUTOSTART="1")
    for test in ("Y2Kmeter_steam_macos_launch_test", "Y2Kmeter_workshop_test"):
        subprocess.run(["ctest", "--test-dir", sys.argv[1], "-C", "Release", "--timeout", "900",
                        "--output-on-failure", "--no-tests=error", "-R", "^" + test + "$"],
                       env=env, check=True)
PY

mkdir -p "$out"
stage="$(mktemp -d "$out/test.XXXXXXXX")"
mkdir "$stage/content"
app="$stage/content/Y2Kmeter.app"
ditto "$build/Y2Kmeter_artefacts/Release/Standalone/Y2Kmeter.app" "$app"
python3 -B "$root/scripts/verify_steam_macos.py" "$app" | tee "$stage/verification.log"
cp "$root/packaging/steam/mac_preview.vdf" "$stage/"
for mode in Steam Offline; do
    cp "$root/scripts/test_steam_macos.sh" "$stage/Test $mode.command"
    chmod 755 "$stage/Test $mode.command"
done
ditto -c -k --keepParent "$app" "$stage/Y2Kmeter-Steam-macOS-test.zip"
(cd "$stage" && shasum -a 256 Y2Kmeter-Steam-macOS-test.zip > SHA256SUMS)
printf '\nLocal test only. No Steam upload.\n%s\n' "$stage"
if [[ "${Y2KM_STEAM_HEADLESS:-0}" != 1 ]]; then
    open "$stage"
fi
