"""Exercise the real bundle checks with a tiny fixture and simulated macOS tools."""
import contextlib
import io
from pathlib import Path
import plistlib
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import verify_steam_macos as verifier


def write(path, data=b"fixture"):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return path


class BundleTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        root = Path(temp.name)
        self.app = root / "Steam test 空格/Y2Kmeter.app"
        self.contents = self.app / "Contents"
        resources = self.contents / "Resources"
        self.assets = resources / "assets"
        write(root / "CMakeLists.txt", b"project(Y2Kmeter VERSION 3.9.0 LANGUAGES C CXX)")
        self.info = {"CFBundleIdentifier": "cn.iisaacbeats.Y2Kmeter",
                     "CFBundleExecutable": "Y2Kmeter", "CFBundlePackageType": "APPL",
                     "CFBundleShortVersionString": "3.9.0", "CFBundleVersion": "3.9.0",
                     "NSMicrophoneUsageDescription": "Input", "NSScreenCaptureUsageDescription": "Audio"}
        write(self.contents / "Info.plist", plistlib.dumps(self.info))
        write(self.contents / "MacOS/Y2Kmeter").chmod(0o755)
        write(self.contents / "MacOS/libsteam_api.dylib")
        write(self.contents / "Frameworks/libprojectM-4.dylib")
        write(resources / "Icon.icns")
        write(root / "ttf/skin/licenses/font-OFL.txt")
        write(resources / "licenses/font-OFL.txt")
        write(root / "assets/winamp_demo_steam" / verifier.DEMO)
        self.demo = write(self.assets / "winamp_demo" / verifier.DEMO)
        for name in ("VirtuPet/role/1.png", "milkdrop_textures/1.jpg", "milkdrop_presets/1.milk"):
            write(root / "assets" / name)
            write(self.assets / name)
        self.rights = {key: True for key in verifier.REQUIRED}
        self.signature = b"Authority=Developer ID Application: Test\nCodeDirectory flags=0x10000(runtime)"
        self.dependencies = {"x86_64": "@loader_path", "arm64": "@loader_path"}
        self.framework = "/System/Library/Frameworks/AppKit.framework/Versions/C/AppKit"
        self.thin = self.fail = None
        self.calls = []
        for hook in (patch.object(verifier, "ROOT", root), patch.object(subprocess, "run", self.tool)):
            hook.start()
            self.addCleanup(hook.stop)

    def tool(self, args, **kwargs):
        self.calls.append(args)
        name = Path(args[0]).name
        arch = args[args.index("--architecture") + 1] if "--architecture" in args else None
        out = err = b""
        if name == "lipo":
            out = b"x86_64" if args[-1].name == self.thin else b"x86_64 arm64"
        elif name == "otool":
            dep = self.dependencies[args[2]]
            out = f"app:\n\t{dep}/libsteam_api.dylib (compatibility version 1.0.0)\n\t{self.framework}\n".encode()
        elif "--entitlements" in args:
            self.assertIn("--xml", args)
            rights = self.rights if arch == "x86_64" else dict.fromkeys(verifier.REQUIRED, True)
            out = b"Executable=Y2Kmeter\n" + plistlib.dumps(rights)
        elif "--display" in args:
            err = self.signature
        return subprocess.CompletedProcess(args, int(self.fail == name), out, err)

    def test_local_does_not_call_distribution_tools(self):
        self.signature = b"Signature=adhoc"
        self.assertIn("local test only", verifier.verify(self.app))
        self.assertFalse(any(Path(c[0]).name in ("xcrun", "spctl") for c in self.calls))
        self.assertEqual({c[2] for c in self.calls if "-arch" in c}, set(verifier.ARCHS))
        self.assertTrue(any("--deep" in c and "--all-architectures" in c and "--strict" in c
                            for c in self.calls))

    def test_release_cli(self):
        with patch.object(sys, "platform", "darwin"), contextlib.redirect_stdout(io.StringIO()) as out:
            self.assertEqual(verifier.main(["--release", str(self.app)]), 0)
        self.assertIn("Gatekeeper accepted", out.getvalue())
        self.assertIn(("/usr/bin/xcrun", "stapler", "validate", self.app), self.calls)
        self.assertTrue(any("--assess" in c and "execute" in c for c in self.calls))

    def test_tool_failure_fails_closed(self):
        for tool in ("codesign", "lipo", "otool", "xcrun", "spctl"):
            self.fail = tool
            with self.subTest(tool=tool), self.assertRaisesRegex(ValueError, tool):
                verifier.verify(self.app, True)

    def test_release_signing_policy(self):
        for details in (b"Signature=adhoc", b"Authority=Developer ID Application: Test"):
            self.signature = details
            with self.subTest(signature=details), self.assertRaises(ValueError):
                verifier.verify(self.app, True)

    def test_both_slices_require_all_entitlements(self):
        for key in verifier.REQUIRED:
            self.rights[key] = False
            with self.subTest(key=key), self.assertRaisesRegex(ValueError, "x86_64 missing entitlement"):
                verifier.verify(self.app)
            self.rights[key] = True
        self.rights["com.apple.security.app-sandbox"] = True
        with self.assertRaisesRegex(ValueError, "Sandbox"):
            verifier.verify(self.app)

    def test_no_thin_binary(self):
        for self.thin in ("Y2Kmeter", "libsteam_api.dylib", "libprojectM-4.dylib"):
            with self.subTest(thin=self.thin), self.assertRaisesRegex(ValueError, "requires both"):
                verifier.verify(self.app)

    def test_one_slice_links_local_sdk(self):
        self.dependencies["arm64"] = "/Users/test/sdk"
        with self.assertRaisesRegex(ValueError, "arm64.*dependency"):
            verifier.verify(self.app)

    def test_developer_machine_dependency(self):
        self.framework = "/opt/homebrew/lib/unexpected.dylib"
        with self.assertRaisesRegex(ValueError, "non-portable dependency"):
            verifier.verify(self.app)

    def test_missing_runtime_and_font_notice(self):
        for path in ("MacOS/libsteam_api.dylib", "Frameworks/libprojectM-4.dylib",
                     "Resources/licenses/font-OFL.txt"):
            target = self.contents / path
            target.unlink()
            with self.subTest(path=path), self.assertRaises((ValueError, FileNotFoundError)):
                verifier.verify(self.app)
            write(target)

    def test_stale_version_and_missing_capture_usage(self):
        for key in ("CFBundleShortVersionString", "NSScreenCaptureUsageDescription"):
            write(self.contents / "Info.plist", plistlib.dumps(dict(self.info, **{key: ""})))
            with self.subTest(key=key), self.assertRaisesRegex(ValueError, key):
                verifier.verify(self.app)

    def test_wrong_audio_and_development_files(self):
        for name in ("Steam_AppID.TXT", "old.mp3", "extra.pdb"):
            unwanted = write(self.assets / name)
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, "Unexpected bundle entry"):
                verifier.verify(self.app)
            unwanted.unlink()
        write(self.demo, b"changed")
        with self.assertRaisesRegex(ValueError, "demo audio"):
            verifier.verify(self.app)

    def test_same_length_stale_asset(self):
        write(self.assets / "VirtuPet/role/1.png", b"changed")
        with self.assertRaisesRegex(ValueError, "stale resources in VirtuPet"):
            verifier.verify(self.app)

    def test_archive_and_incomplete_presets(self):
        presets = self.assets / "milkdrop_presets"
        (presets / "1.milk").unlink()
        presets.rmdir()
        with self.assertRaisesRegex(ValueError, "milkdrop_presets"):
            verifier.verify(self.app)
        with zipfile.ZipFile(self.assets / "milkdrop_presets.zip", "w") as archive:
            archive.writestr("milkdrop_presets/1.milk", b"fixture")
        self.assertIn("milkdrop_presets=1", verifier.verify(self.app))


if __name__ == "__main__":
    unittest.main()
