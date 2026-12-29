#!/usr/bin/env python3
"""Read-only checks for the Steam Standalone bundle against this checkout."""
import argparse
import hashlib
import os
from pathlib import Path
import plistlib
import re
import subprocess
import sys
import unicodedata
import zipfile


ROOT = Path(__file__).resolve().parents[1]
ARCHS = ("arm64", "x86_64")
DEMO = "Millennium CRT Showroom.mp3"
STEAM_LIB = "libsteam_api.dylib"
REQUIRED = ("com.apple.security.device.audio-input",
            "com.apple.security.cs.disable-library-validation",
            "com.apple.security.cs.allow-dyld-environment-variables")


def require(ok, message):
    if not ok:
        raise ValueError(message)


def run(*args, diagnostic=False):
    result = subprocess.run(args, stdin=subprocess.DEVNULL, capture_output=True, timeout=120,
                            env=dict(os.environ, LC_ALL="C"))
    if result.returncode:
        detail = (result.stderr or result.stdout).decode("utf-8", "replace").strip()
        raise ValueError(f"{Path(args[0]).name} failed for {args[-1]} ({result.returncode}) {detail}")
    return result.stderr + result.stdout if diagnostic else result.stdout


def plist(data, label):
    try:
        values = plistlib.loads(data)
    except Exception as error:
        raise ValueError(f"Invalid {label}") from error
    require(isinstance(values, dict), f"Invalid {label}")
    return values


def metadata(contents):
    project = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    match = re.search(r"(?m)^project\(\s*Y2Kmeter\s+VERSION\s+(\d+\.\d+\.\d+)\b", project)
    require(match, "Missing Y2Kmeter version in CMakeLists.txt")
    info = plist((contents / "Info.plist").read_bytes(), "Info.plist")
    for key, expected in {"CFBundleIdentifier": "cn.iisaacbeats.Y2Kmeter",
                          "CFBundleExecutable": "Y2Kmeter", "CFBundlePackageType": "APPL",
                          "CFBundleShortVersionString": match[1]}.items():
        require(info.get(key) == expected, f"Info.plist {key} must be {expected}")
    for key in ("CFBundleVersion", "NSMicrophoneUsageDescription", "NSScreenCaptureUsageDescription"):
        require(isinstance(info.get(key), str) and info[key].strip(), f"Missing Info.plist {key}")
    return match[1]


def inventory(folder):
    return {unicodedata.normalize("NFC", p.relative_to(folder).as_posix()): hashlib.sha256(p.read_bytes()).digest()
            for p in folder.rglob("*") if p.is_file() and not p.name.startswith(".")}


def resources(app):
    res = app / "Contents/Resources"
    assets = res / "assets"
    demo = assets / "winamp_demo" / DEMO
    forbidden = {".pdb", ".ilk", ".exp", ".lib", ".log", ".tmp", ".dsym", ".dll", ".exe"}
    audio = {".mp3", ".m4a", ".aac", ".aif", ".aiff", ".ogg", ".opus", ".flac", ".wav"}
    for path in app.rglob("*"):
        ext = path.suffix.lower()
        require(not path.is_symlink() and path.name.lower() != "steam_appid.txt"
                and ext not in forbidden and (ext not in audio or path == demo),
                f"Unexpected bundle entry {path.relative_to(app)}")
    original = ROOT / "assets/winamp_demo_steam" / DEMO
    require(list(demo.parent.iterdir()) == [demo] and original.stat().st_size > 0
            and hashlib.sha256(demo.read_bytes()).digest() == hashlib.sha256(original.read_bytes()).digest(),
            "Missing, mixed or stale Steam demo audio")
    icon = res / "Icon.icns"
    require(icon.is_file() and icon.stat().st_size > 0, "Missing or empty application icon")
    licenses = list((ROOT / "ttf/skin/licenses").glob("*-OFL.txt"))
    require(licenses and all((res / "licenses" / f.name).read_bytes() == f.read_bytes() for f in licenses),
            "Font licenses missing or changed")
    counts = []
    for directory in ("VirtuPet", "milkdrop_textures", "milkdrop_presets"):
        expected = inventory(ROOT / "assets" / directory)
        folder = assets / directory
        archive = folder.with_suffix(".zip")
        if directory == "milkdrop_presets" and archive.exists():
            require(not folder.exists(), "Duplicate preset directory and archive")
            with zipfile.ZipFile(archive) as z:
                files = [item for item in z.infolist() if not item.is_dir()]
                actual = {unicodedata.normalize("NFC", item.filename.removeprefix(directory + "/")):
                          hashlib.sha256(z.read(item)).digest() for item in files}
                require(len(files) == len(actual) and actual == expected, "Unexpected preset archive entries")
        else:
            actual = inventory(folder)
        require(expected and actual == expected, f"Incomplete or stale resources in {directory}. Rebuild from a clean build folder.")
        counts.append(f"{directory}={len(actual)}")
    return ", ".join(counts + [f"OFL={len(licenses)}", DEMO])


def check_slice(app, executable, arch, release):
    linked = run("/usr/bin/otool", "-arch", arch, "-L", executable).decode("utf-8")
    libraries = [line.strip().split(" (", 1)[0] for line in linked.splitlines()[1:]]
    require([lib for lib in libraries if lib.endswith(STEAM_LIB)] == ["@loader_path/" + STEAM_LIB],
            f"{arch} missing or incorrect Steamworks dependency")
    for lib in libraries:
        require(not lib.startswith("/") or lib.startswith(("/System/Library/", "/usr/lib/")),
                f"{arch} non-portable dependency {lib}")
    display = ("/usr/bin/codesign", "--display", "--architecture", arch)
    data = run(*display, "--entitlements", "-", "--xml", app)
    # Some versions print extra status text around the XML payload.
    if b"<?xml" in data and b"</plist>" in data:
        data = data[data.index(b"<?xml"):data.index(b"</plist>") + len(b"</plist>")]
    rights = plist(data, f"{arch} entitlements")
    for key in REQUIRED:
        require(rights.get(key) is True, f"{arch} missing entitlement {key}")
    require(not rights.get("com.apple.security.app-sandbox"), f"{arch} App Sandbox incompatible with Steam")
    if release:
        require(not rights.get("com.apple.security.get-task-allow"), f"{arch} debugging enabled")
        details = run(*display, "--verbose=4", app, diagnostic=True)
        require(re.search(rb"(?m)^Authority=Developer ID Application:", details),
                f"{arch} Developer ID Application signature required")
        require(re.search(rb"flags=.*\bruntime\b", details), f"{arch} Hardened Runtime required")


def verify(app, release=False):
    require(app.name == "Y2Kmeter.app" and app.is_dir() and not app.is_symlink(), "Expected Y2Kmeter.app")
    contents = app / "Contents"
    version = metadata(contents)
    executable = contents / "MacOS/Y2Kmeter"
    require(os.access(executable, os.X_OK), "Missing or non-executable Y2Kmeter")
    for binary in (executable, contents / "MacOS" / STEAM_LIB, contents / "Frameworks/libprojectM-4.dylib"):
        require(binary.is_file() and not binary.is_symlink(), f"Missing binary {binary.name}")
        archs = run("/usr/bin/lipo", "-archs", binary).decode("ascii").split()
        require(set(archs) == set(ARCHS), f"{binary.name} requires both arm64 and x86_64")
    run("/usr/bin/codesign", "--verify", "--deep", "--strict", "--all-architectures", app)
    for arch in ARCHS:
        check_slice(app, executable, arch, release)
    summary = resources(app)
    if release:
        run("/usr/bin/xcrun", "stapler", "validate", app)
        run("/usr/sbin/spctl", "--assess", "--type", "execute", "--verbose=4", app)
    mode = "release, Developer ID, stapled and Gatekeeper accepted" if release else "local test only"
    return (f"PASS Y2Kmeter {version} Steam macOS ({mode})\n"
            f"{app}\narm64 + x86_64, Steamworks, projectM, signatures and entitlements OK\n{summary}")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app", type=Path, help="path to Y2Kmeter.app")
    parser.add_argument("--release", action="store_true",
                        help="require Developer ID, Hardened Runtime, stapled ticket and Gatekeeper acceptance")
    args = parser.parse_args(argv)
    try:
        require(sys.platform == "darwin", "Run this verifier on macOS with Xcode command line tools")
        print(verify(args.app.expanduser().absolute(), args.release))
        return 0
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError, zipfile.BadZipFile) as error:
        print(f"FAIL {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
