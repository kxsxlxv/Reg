#!/usr/bin/env python3
"""Offline tests of the trusted runner's local snapshot publication."""
import importlib.util
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

SPEC = importlib.util.spec_from_file_location(
    "local_publication", Path(__file__).with_name("publish-local-build.py"))
M = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(M)


class PublicationTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        root = Path(temp.name)
        self.build = root / "build"
        self.catalogue = root / "catalogue"
        self.evidence = root / "evidence"
        self.build.mkdir()
        self.evidence.mkdir()
        self.commit = "a" * 40
        for exe in ("reg_launcher.exe", "reg_probe.exe", "reg_replay.exe", "reg_updater.exe"):
            (self.build / exe).write_bytes(exe.encode())
        (self.build / "SDL3.dll").write_bytes(b"runtime")
        for folder, name in (("fonts", "Roboto.ttf"), ("shaders", "video.vert.spv"),
                             ("config", "vtr.default.toml")):
            (self.build / folder).mkdir()
            (self.build / folder / name).write_bytes(b"resource")
        (self.build / "config" / "vtr.toml").write_bytes(b"user config")
        (self.evidence / "revision.txt").write_text(self.commit + "\n", encoding="utf-8")
        (self.evidence / "ctest.xml").write_text(
            '<testsuite tests="2" failures="0" errors="0"><testcase name="pass"/>'
            '<testcase name="skip"><skipped/></testcase></testsuite>', encoding="utf-8")

    def publish(self, run_id="1", branches=None):
        return M.publish(self.build, self.catalogue, self.evidence, self.commit,
                         branches or ["master", "test/self-hosted-reg-ci"], run_id, "1")

    def test_complete_snapshot_and_independent_previous_version(self):
        old = self.publish()
        self.assertEqual((old / "reg_probe.exe").read_bytes(), b"reg_probe.exe")
        self.assertFalse((old / "manifest.json").exists())
        self.assertFalse((old / "config/vtr.toml").exists())
        self.assertTrue((old / "config/vtr.default.toml").is_file())
        self.assertTrue((old / "reg_launcher.exe").is_file())
        info = (old / "build-info.txt").read_text(encoding="utf-8")
        self.assertTrue(info.startswith("REG_LOCAL_BUILD_V2\n"))
        self.assertIn("file_count=9\n", info)
        self.assertIn(f"file={M.PACKAGER.sha256(old / 'reg_probe.exe')} 13 reg_probe.exe\n", info)
        self.assertIn("branch=master\n", info)
        self.assertIn("passed=1\n", info)
        self.assertIn("skipped=1\n", info)
        (self.build / "reg_probe.exe").write_bytes(b"new")
        new = self.publish("2", ["fix/example"])
        self.assertEqual((old / "reg_probe.exe").read_bytes(), b"reg_probe.exe")
        self.assertEqual((new / "reg_probe.exe").read_bytes(), b"new")
        self.assertNotIn("branch=master", (new / "build-info.txt").read_text(encoding="utf-8"))

    def test_duplicate_identity_refuses_replacement(self):
        previous = self.publish()
        with self.assertRaises(FileExistsError):
            self.publish()
        self.assertEqual(list(self.catalogue.iterdir()), [previous])

    def test_missing_dll_or_empty_runtime_not_visible(self):
        (self.build / "SDL3.dll").unlink()
        (self.build / "other.dll").write_bytes(b"dll")
        with self.assertRaises(ValueError):
            self.publish()
        (self.build / "SDL3.dll").write_bytes(b"dll")
        (self.build / "reg_probe.exe").write_bytes(b"")
        with self.assertRaises(ValueError):
            self.publish()
        self.assertFalse(self.catalogue.exists())

    def test_copy_corruption_never_published(self):
        previous = self.publish()
        original_copy = M.shutil.copy2
        def damaged_copy(source, destination):
            original_copy(source, destination)
            if destination.name == "reg_probe.exe":
                destination.write_bytes(b"X" * destination.stat().st_size)
        with patch.object(M.shutil, "copy2", side_effect=damaged_copy):
            with self.assertRaisesRegex(OSError, "copy verification failed"):
                self.publish("2")
        self.assertEqual(list(self.catalogue.iterdir()), [previous])

    def test_failed_ctest_not_visible(self):
        (self.evidence / "ctest.xml").write_text(
            '<testsuite><testcase><failure/></testcase></testsuite>', encoding="utf-8")
        with self.assertRaises(ValueError):
            self.publish()
        self.assertFalse(self.catalogue.exists())

    def test_incomplete_ctest_not_visible(self):
        (self.evidence / "ctest.xml").write_text(
            '<testsuite tests="2" failures="0"><testcase/></testsuite>', encoding="utf-8")
        with self.assertRaises(ValueError):
            self.publish()
        self.assertFalse(self.catalogue.exists())

    def test_all_skipped_not_visible(self):
        (self.evidence / "ctest.xml").write_text(
            '<testsuite tests="1"><testcase><skipped/></testcase></testsuite>', encoding="utf-8")
        with self.assertRaises(ValueError):
            self.publish()
        self.assertFalse(self.catalogue.exists())

    def test_wrong_revision_rejected(self):
        (self.evidence / "revision.txt").write_text("b" * 40, encoding="utf-8")
        with self.assertRaises(ValueError):
            self.publish()
        self.assertFalse(self.catalogue.exists())

    def test_failed_copy_preserves_existing_build(self):
        previous = self.publish()
        with patch.object(M.shutil, "copy2", side_effect=OSError("disk failure")):
            with self.assertRaises(OSError):
                self.publish("2")
        self.assertEqual(list(self.catalogue.iterdir()), [previous])

    def test_branch_aliases_come_from_same_commit_only(self):
        refs = "refs/remotes/origin/HEAD\nrefs/remotes/origin/fix/example\n"
        with patch.object(M.subprocess, "check_output",
                          side_effect=[self.commit + "\n", refs]) as git:
            self.assertEqual(M.matching_branches(self.build, self.commit),
                             ["fix/example", "test/self-hosted-reg-ci"])
            self.assertIn("--points-at=" + self.commit, git.call_args.args[0])
        with patch.object(M.subprocess, "check_output", return_value="b" * 40):
            with self.assertRaises(ValueError):
                M.matching_branches(self.build, self.commit)

    def test_rejects_malformed_branch_label(self):
        with self.assertRaises(ValueError):
            self.publish(branches=["master\nbranch=another"])
        self.assertFalse(self.catalogue.exists())


if __name__ == "__main__":
    unittest.main()
