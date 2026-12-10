#!/usr/bin/env python3
"""Offline contract tests for the GitHub-release delta manifest generator."""
import hashlib
import importlib.util
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

PACKAGE_SCRIPT = Path(__file__).with_name("package-update.py")
SPEC = importlib.util.spec_from_file_location("package_update", PACKAGE_SCRIPT)
MODULE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(MODULE)


class PackagingTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name) / "build"
        self.out = Path(self.directory.name) / "dist"
        self.root.mkdir()
        for exe in ("reg_launcher.exe", "reg_probe.exe",
                    "reg_replay.exe", "reg_updater.exe"):
            (self.root / exe).write_bytes(b"executable " + exe.encode())
        (self.root / "SDL3.dll").write_bytes(b"library")
        (self.root / "fonts").mkdir()
        (self.root / "fonts" / "Roboto.ttf").write_bytes(b"font")
        (self.root / "shaders").mkdir()
        (self.root / "shaders" / "video.vert.spv").write_bytes(b"spv")
        (self.root / "config").mkdir()
        (self.root / "config" / "vtr.default.toml").write_text("format = 1\n", encoding="utf-8")
        (self.root / "config" / "vtr.toml").write_text("# user edits\n", encoding="utf-8")

    def test_manifest_contains_verified_individual_assets(self):
        manifest = MODULE.package(self.root, self.out, "dev", "dev-" + "a" * 40)
        self.assertEqual(manifest["schema_version"], 1)
        names = {entry["path"] for entry in manifest["files"]}
        self.assertIn("Launcher.exe", names)
        self.assertIn("reg_updater.exe", names)
        self.assertNotIn("reg_launcher.exe", names)
        self.assertIn("fonts/Roboto.ttf", names)
        self.assertIn("shaders/video.vert.spv", names)
        for entry in manifest["files"]:
            asset = self.out / "assets" / entry["asset"]
            self.assertTrue(asset.exists())
            self.assertEqual(asset.stat().st_size, entry["size"])
            self.assertEqual(hashlib.sha256(asset.read_bytes()).hexdigest(),
                             entry["sha256"])
        with zipfile.ZipFile(self.out / "portable.zip") as archive:
            self.assertIn("VideoConsole/Launcher.exe", archive.namelist())
            self.assertIn("VideoConsole/manifest.json", archive.namelist())
            self.assertIn("VideoConsole/config/vtr.default.toml", archive.namelist())
            self.assertNotIn("VideoConsole/config/vtr.toml", archive.namelist())
        self.assertFalse(any(p.startswith("config/") for p in names))

    def test_transitional_release_keeps_cpp_dll_in_portable(self):
        (self.root / "libstdc++-6.dll").write_bytes(b"mingw dll")
        tag = "dev-" + "b" * 40
        manifest = MODULE.package(
            self.root, self.out, "dev", tag, bridge_legacy_updater=True)
        paths = {entry["path"] for entry in manifest["files"]}
        self.assertNotIn("libstdc++-6.dll", paths)
        with zipfile.ZipFile(self.out / "portable.zip") as archive:
            self.assertIn("VideoConsole/libstdc++-6.dll", archive.namelist())
        full = MODULE.package(self.root, self.out.with_name("dist-full"), "dev", tag)
        self.assertIn("libstdc++-6.dll",
                      {entry["path"] for entry in full["files"]})

    def test_existing_directory_and_user_files_are_preserved(self):
        self.out.mkdir()
        (self.out / "notes.txt").write_bytes(b"keep")
        (self.out / "nested").mkdir()
        (self.out / "nested" / "data.bin").write_bytes(b"original")
        with self.assertRaisesRegex(ValueError, "Output already exists"):
            MODULE.package(self.root, self.out, "dev", "dev-" + "a" * 40)
        self.assertEqual((self.out / "notes.txt").read_bytes(), b"keep")
        self.assertEqual((self.out / "nested" / "data.bin").read_bytes(), b"original")
        self.assertEqual({p.name for p in self.out.iterdir()}, {"notes.txt", "nested"})

    def test_cli_reports_existing_output_without_deleting_it(self):
        self.out.mkdir()
        (self.out / "notes.txt").write_bytes(b"keep")
        result = subprocess.run(
            [sys.executable, str(PACKAGE_SCRIPT), "--root", str(self.root),
             "--out", str(self.out), "--channel", "dev", "--tag", "dev-" + "a" * 40],
            capture_output=True, text=True, check=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Output already exists", result.stderr)
        self.assertNotIn("Packed ", result.stdout)
        self.assertEqual((self.out / "notes.txt").read_bytes(), b"keep")

    def test_existing_empty_directory_is_not_claimed(self):
        self.out.mkdir()
        with self.assertRaisesRegex(ValueError, "Output already exists"):
            MODULE.package(self.root, self.out, "dev", "dev-" + "a" * 40)
        self.assertEqual(list(self.out.iterdir()), [])

    def test_existing_file_is_not_replaced(self):
        self.out.write_bytes(b"old content")
        with self.assertRaisesRegex(ValueError, "Output already exists"):
            MODULE.package(self.root, self.out, "dev", "dev-" + "a" * 40)
        self.assertEqual(self.out.read_bytes(), b"old content")

    def test_previous_package_is_not_replaced(self):
        tag = "dev-" + "a" * 40
        MODULE.package(self.root, self.out, "dev", tag)
        original = {p.relative_to(self.out): p.read_bytes()
                    for p in self.out.rglob("*") if p.is_file()}
        (self.root / "reg_probe.exe").write_bytes(b"new binary")
        with self.assertRaisesRegex(ValueError, "Output already exists"):
            MODULE.package(self.root, self.out, "dev", tag)
        self.assertEqual({p.relative_to(self.out): p.read_bytes()
                          for p in self.out.rglob("*") if p.is_file()}, original)

    def test_existing_symlink_is_not_followed(self):
        target = self.out.with_name("target")
        target.mkdir()
        (target / "notes.txt").write_bytes(b"keep")
        try:
            self.out.symlink_to(target, target_is_directory=True)
        except (OSError, NotImplementedError):
            self.skipTest("directory symlinks unavailable")
        with self.assertRaisesRegex(ValueError, "Output already exists"):
            MODULE.package(self.root, self.out, "dev", "dev-" + "a" * 40)
        self.assertTrue(self.out.is_symlink())
        self.assertEqual(list(target.iterdir()), [target / "notes.txt"])
        self.assertEqual((target / "notes.txt").read_bytes(), b"keep")

    def test_failed_export_does_not_claim_success_or_retry_over_partial_output(self):
        tag = "dev-" + "a" * 40
        with patch.object(MODULE.shutil, "copy2", side_effect=OSError("disk failure")):
            with self.assertRaisesRegex(OSError, "disk failure"):
                MODULE.package(self.root, self.out, "dev", tag)
        self.assertTrue(self.out.is_dir())
        self.assertFalse((self.out / "manifest.json").exists())
        with self.assertRaisesRegex(ValueError, "Output already exists"):
            MODULE.package(self.root, self.out, "dev", tag)
        self.assertTrue(self.out.is_dir())
        MODULE.package(self.root, self.out.with_name("dist-retry"), "dev", tag)

    def test_rejects_missing_critical_binary(self):
        (self.root / "reg_updater.exe").unlink()
        with self.assertRaises(ValueError):
            MODULE.package(self.root, self.out, "dev", "dev-" + "a" * 40)

    def test_rejects_invalid_channel_or_tag(self):
        with self.assertRaises(ValueError):
            MODULE.package(self.root, self.out, "dev", "v1.2.3")
        with self.assertRaises(ValueError):
            MODULE.package(self.root, self.out, "stable", "dev-" + "a" * 40)

    def test_rejects_missing_factory_catalogue(self):
        (self.root / "config" / "vtr.default.toml").unlink()
        with self.assertRaises(ValueError):
            MODULE.package(self.root, self.out, "dev", "dev-" + "a" * 40)

    def test_rejects_missing_assets(self):
        (self.root / "shaders" / "video.vert.spv").unlink()
        with self.assertRaises(ValueError):
            MODULE.package(self.root, self.out, "dev", "dev-" + "a" * 40)


if __name__ == "__main__":
    unittest.main()
