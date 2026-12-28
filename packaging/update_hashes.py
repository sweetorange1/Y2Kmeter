#!/usr/bin/env python3
"""Update version and real SHA-256 hashes across Winget, Scoop, and Homebrew manifests.

Usage (dual-arch macOS split DMG, v3.9.0+):
    py packaging/update_hashes.py --version 3.9.0 \
        --win-exe dist/Y2Kmeter_Setup_3.9.0_x64.exe \
        --mac-arm64-dmg dist/Y2Kmeter-3.9.0-Apple-Silicon.dmg \
        --mac-intel-dmg dist/Y2Kmeter-3.9.0-Intel.dmg
"""

from __future__ import annotations

import argparse
import hashlib
import json
import re
from pathlib import Path


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def replace_regex(path: Path, pattern: str, repl: str) -> None:
    text = path.read_text(encoding="utf-8")
    new_text, count = re.subn(pattern, repl, text, flags=re.MULTILINE)
    if count == 0:
        raise RuntimeError(f"Pattern not matched in {path}: {pattern}")
    path.write_text(new_text, encoding="utf-8", newline="\n")


def main() -> int:
    parser = argparse.ArgumentParser(description="Update Y2Kmeter package manager manifests")
    parser.add_argument("--version", required=True, help="Release semver, e.g. 3.9.0")
    parser.add_argument("--win-exe", type=Path, help="Path to Y2Kmeter_Setup_<ver>_x64.exe")
    parser.add_argument("--mac-arm64-dmg", type=Path, help="Path to Y2Kmeter-<ver>-Apple-Silicon.dmg")
    parser.add_argument("--mac-intel-dmg", type=Path, help="Path to Y2Kmeter-<ver>-Intel.dmg")
    parser.add_argument("--mac-arm64-pkg", help="Optional inner .pkg filename inside arm64 DMG")
    parser.add_argument("--mac-intel-pkg", help="Optional inner .pkg filename inside intel DMG")
    parser.add_argument("--mac-dmg", type=Path, help="Legacy single universal macOS DMG path")
    args = parser.parse_args()

    pkg_dir = Path(__file__).resolve().parent
    ver = args.version.lstrip("v")

    # 1. Version updates across Winget manifests
    for fname in (
        "iisaac.Y2Kmeter.yaml",
        "iisaac.Y2Kmeter.installer.yaml",
        "iisaac.Y2Kmeter.locale.en-US.yaml",
        "iisaac.Y2Kmeter.locale.zh-CN.yaml",
    ):
        p = pkg_dir / "winget" / fname
        replace_regex(p, r"^PackageVersion:\s+.*$", f"PackageVersion: {ver}")
        if "locale." in fname:
            replace_regex(
                p,
                r"^ReleaseNotesUrl:\s+.*$",
                f"ReleaseNotesUrl: https://github.com/sweetorange1/Y2Kmeter/releases/tag/v{ver}",
            )

    inst_yaml = pkg_dir / "winget" / "iisaac.Y2Kmeter.installer.yaml"
    replace_regex(
        inst_yaml,
        r"^(\s+DisplayVersion:\s+).*$",
        rf"\g<1>{ver}",
    )
    replace_regex(
        inst_yaml,
        r"^(\s+InstallerUrl:\s+).*$",
        rf"\g<1>https://github.com/sweetorange1/Y2Kmeter/releases/download/v{ver}/Y2Kmeter_Setup_{ver}_x64.exe",
    )

    if args.win_exe:
        win_hash = sha256_file(args.win_exe)
        replace_regex(
            inst_yaml,
            r"^(\s+InstallerSha256:\s+).*$",
            rf"\g<1>{win_hash.upper()}",
        )
        scoop_path = pkg_dir / "scoop" / "y2kmeter.json"
        data = json.loads(scoop_path.read_text(encoding="utf-8"))
        data["version"] = ver
        data["architecture"]["64bit"]["url"] = (
            f"https://github.com/sweetorange1/Y2Kmeter/releases/download/v{ver}/Y2Kmeter_Setup_{ver}_x64.exe"
        )
        data["architecture"]["64bit"]["hash"] = win_hash.lower()
        scoop_path.write_text(json.dumps(data, indent=4, ensure_ascii=False) + "\n", encoding="utf-8", newline="\n")
        print(f"[Windows x64]       SHA-256 = {win_hash.upper()}")

    hb_path = pkg_dir / "homebrew" / "y2kmeter.rb"
    replace_regex(hb_path, r'^(\s+version\s+")[^"]+(")$', rf"\g<1>{ver}\g<2>")

    if args.mac_arm64_dmg:
        arm_hash = sha256_file(args.mac_arm64_dmg).lower()
        replace_regex(hb_path, r'^(\s+sha256\s+arm:\s+")[^"]+(".*)$', rf"\g<1>{arm_hash}\g<2>")
        print(f"[macOS arm64 DMG]   SHA-256 = {arm_hash}")

    if args.mac_intel_dmg:
        intel_hash = sha256_file(args.mac_intel_dmg).lower()
        replace_regex(hb_path, r'^(\s+intel:\s+")[^"]+(")$', rf"\g<1>{intel_hash}\g<2>")
        print(f"[macOS intel DMG]   SHA-256 = {intel_hash}")

    if args.mac_arm64_pkg:
        replace_regex(
            hb_path,
            r'(on_arm\s+do\s*\n\s+pkg\s+")[^"]+(")',
            rf"\g<1>{args.mac_arm64_pkg}\g<2>",
        )

    if args.mac_intel_pkg:
        replace_regex(
            hb_path,
            r'(on_intel\s+do\s*\n\s+pkg\s+")[^"]+(")',
            rf"\g<1>{args.mac_intel_pkg}\g<2>",
        )

    if args.mac_dmg and not (args.mac_arm64_dmg or args.mac_intel_dmg):
        mac_hash = sha256_file(args.mac_dmg).lower()
        replace_regex(hb_path, r'^(\s+sha256\s+")[^"]+(")$', rf"\g<1>{mac_hash}\g<2>")
        print(f"[macOS DMG]         SHA-256 = {mac_hash}")

    print(f"Updated Winget / Scoop / Homebrew manifests for v{ver}.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
