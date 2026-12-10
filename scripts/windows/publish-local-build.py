#!/usr/bin/env python3
"""Publish a tested, independent local runtime snapshot; never replace an old one."""
from __future__ import annotations

import argparse
from datetime import datetime, timezone
import importlib.util
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import xml.etree.ElementTree as ET

SPEC = importlib.util.spec_from_file_location(
    "reg_packager", Path(__file__).with_name("package-update.py"))
PACKAGER = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(PACKAGER)

SHA = re.compile(r"[0-9a-f]{40}")
BRANCH = re.compile(r"[A-Za-z0-9._/-]{1,200}")
NUMBER = re.compile(r"[1-9][0-9]{0,19}")


def test_counts(xml_path: Path) -> tuple[int, int]:
    document = ET.parse(xml_path).getroot()
    cases = list(document.iter("testcase"))
    if not cases or any(
        case.find("failure") is not None or case.find("error") is not None
        for case in cases
    ):
        raise ValueError("CTest has no cases or reports failures")
    if document.tag not in {"testsuite", "testsuites"}:
        raise ValueError("Invalid CTest JUnit document")
    for suite in (document, *document.iter("testsuite")):
        if int(suite.get("failures", "0")) or int(suite.get("errors", "0")):
            raise ValueError("CTest reports failures")
        if "tests" in suite.attrib and int(suite.attrib["tests"]) != len(list(suite.iter("testcase"))):
            raise ValueError("Incomplete CTest JUnit document")
    skipped = sum(case.find("skipped") is not None for case in cases)
    passed = len(cases) - skipped
    if not passed:
        raise ValueError("CTest has no passing cases")
    return passed, skipped


def matching_branches(checkout: Path, commit: str) -> list[str]:
    def git(*args: str) -> str:
        return subprocess.check_output(
            ["git", "-C", str(checkout), *args], text=True, encoding="utf-8").strip()
    if not SHA.fullmatch(commit) or git("rev-parse", "HEAD") != commit:
        raise ValueError("Build revision differs from checkout HEAD")
    refs = git("for-each-ref", "--points-at=" + commit,
               "--format=%(refname)", "refs/remotes/origin/")
    branches = {ref.removeprefix("refs/remotes/origin/") for ref in refs.splitlines()}
    # origin/HEAD is a symbolic alias, not a source branch.
    branches.discard("HEAD")
    # The only authorized workflow ref is the trusted integration branch.
    branches.add("test/self-hosted-reg-ci")
    return sorted(branch for branch in branches if BRANCH.fullmatch(branch))


def publish(build: Path, catalogue: Path, evidence: Path, commit: str,
            branches: list[str], run_id: str, attempt: str) -> Path:
    if not SHA.fullmatch(commit) or not NUMBER.fullmatch(run_id) or not NUMBER.fullmatch(attempt):
        raise ValueError("Invalid build identity")
    branches = sorted(set(branches))
    if not branches or len(branches) > 64 or any(not BRANCH.fullmatch(b) for b in branches):
        raise ValueError("Invalid branch labels")
    if (evidence / "revision.txt").read_text(encoding="utf-8").strip() != commit:
        raise ValueError("CTest evidence belongs to another commit")
    passed, skipped = test_counts(evidence / "ctest.xml")
    files = PACKAGER.collect(build)
    factory = build / "config" / "vtr.default.toml"
    if not factory.is_file():
        raise ValueError("Missing factory configuration")
    if sum(p.stat().st_size for p in files.values()) > PACKAGER.MAX_BYTES:
        raise ValueError("Local runtime exceeds the size limit")
    name = f"{commit}-{run_id}-{attempt}"
    catalogue.mkdir(parents=True, exist_ok=True)
    target = catalogue / name
    if target.exists() or target.is_symlink():
        raise FileExistsError(f"Local build already published: {target}")
    stage = Path(tempfile.mkdtemp(prefix=".staging-", dir=catalogue))
    try:
        for relative, source in files.items():
            # The local launcher is a build-tree executable, NOT a portable
            # installation with a GitHub updater manifest.
            relative = "reg_launcher.exe" if relative == "Launcher.exe" else relative
            destination = stage / relative
            destination.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(source, destination)
        (stage / "config").mkdir()
        shutil.copy2(factory, stage / "config" / "vtr.default.toml")
        shutil.copy2(evidence / "ctest.xml", stage / "ctest.xml")
        stamp = int(datetime.now(timezone.utc).timestamp())
        info = ["REG_LOCAL_BUILD_V1", f"commit={commit}", f"run={run_id}",
                f"attempt={attempt}", f"published={stamp}", f"passed={passed}",
                f"skipped={skipped}", *(f"branch={b}" for b in branches)]
        (stage / "build-info.txt").write_text("\n".join(info) + "\n", encoding="utf-8")
        # Staging and final directory share the volume. Only completed builds
        # are visible to readers. Windows rename refuses an existing target.
        if target.exists() or target.is_symlink():
            raise FileExistsError(f"Local build already published: {target}")
        stage.rename(target)
    finally:
        if stage.exists():
            shutil.rmtree(stage)
    return target


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--checkout", type=Path, required=True)
    parser.add_argument("--cache", type=Path, required=True)
    parser.add_argument("--catalogue", type=Path, required=True)
    args = parser.parse_args()
    evidence = args.checkout / "local-ci-evidence"
    commit = os.environ["GITHUB_SHA"]
    if os.environ.get("GITHUB_REF") != "refs/heads/test/self-hosted-reg-ci":
        raise ValueError("Publication is restricted to the trusted runner ref")
    keys = (evidence / "cache-keys.txt").read_text(encoding="utf-8").splitlines()
    if len(keys) != 2 or not re.fullmatch(r"[0-9a-f]{20}", keys[1]):
        raise ValueError("Invalid build cache identity")
    result = publish(args.cache / ("reg-" + keys[1]), args.catalogue, evidence,
                     commit, matching_branches(args.checkout, commit),
                     os.environ["GITHUB_RUN_ID"], os.environ["GITHUB_RUN_ATTEMPT"])
    print(f"Published local build: {result}")


if __name__ == "__main__":
    main()
