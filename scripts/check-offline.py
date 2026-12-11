#!/usr/bin/env python3
"""Compile and run Reg's dependency-free tests from a local source tree.

No Git, CMake, package manager, external network call or hardware is required.
GCC/Clang with C++23 and Python 3.10+ must be provisioned first.
"""
from __future__ import annotations

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
# Keep these source tuples aligned with the corresponding CTest targets.
CORE = {
    "local_build_catalog": ("tests/local_build_catalog_tests.cpp",),
    "launcher_layout": ("tests/launcher_layout_tests.cpp",),
    "window_identity": ("tests/window_identity_tests.cpp",),
    "command_line_options": ("tests/command_line_options_tests.cpp", "src/app/CommandLine.cpp"),
    "decoder_cleanup_gate": ("tests/decoder_cleanup_gate_tests.cpp",),
    "optional_display_startup": ("tests/optional_display_startup_tests.cpp",),
    "recovery_wait": ("tests/recovery_wait_tests.cpp",),
    "recorder_health": ("tests/recorder_health_tests.cpp",),
    "frame_timing_csv_writer": ("tests/frame_timing_csv_writer_tests.cpp",),
    "bmp_writer": ("tests/bmp_writer_tests.cpp", "src/capture/BmpWriter.cpp"),
}
DIAGNOSTICS = {
    "diagnostic_statistics": ("tests/diagnostic_statistics_tests.cpp",),
    "exact_sync_diagnostics": ("tests/exact_sync_diagnostics_tests.cpp",),
    "diagnostic_fixture_bridge": ("tests/diagnostic_fixture_bridge.cpp",),
    "diagnostic_api_contract": ("tests/diagnostic_api_contract_tests.cpp",),
    "gt_range_history": ("tests/gt_range_history_tests.cpp",),
    "cvm1_semantic_style": ("tests/cvm1_semantic_style_tests.cpp",),
    "gt_ingest_stats": ("tests/gt_ingest_stats_tests.cpp",),
    "gt_pts_association": ("tests/gt_pts_association_tests.cpp",),
    "telemetry_model": ("tests/telemetry_model_tests.cpp", "src/telemetry/TelemetryModel.cpp"),
    "diagnostic_telemetry_adapter": ("tests/diagnostic_telemetry_adapter_tests.cpp",),
    "diagnostic_api_codec": ("src/diagnostics/api/codec/DiagnosticJsonApi.cpp",
                             "tests/diagnostic_api_codec_tests.cpp"),
    "diagnostic_http_transport": ("src/diagnostics/api/transport/LoopbackHttpServer.cpp",
                                   "tests/diagnostic_http_transport_tests.cpp"),
    "diagnostic_runtime": ("src/telemetry/TelemetryModel.cpp",
                           "src/diagnostics/api/codec/DiagnosticJsonApi.cpp",
                           "src/diagnostics/api/transport/LoopbackHttpServer.cpp",
                           "src/diagnostics/api/runtime/DiagnosticRuntime.cpp",
                           "tests/diagnostic_runtime_v1_tests.cpp"),
}


def run(args: list[str], cwd: Path, environment: dict[str, str], timeout: int) -> None:
    print("+", subprocess.list2cmdline(args), flush=True)
    subprocess.run(args, cwd=cwd, env=environment, timeout=timeout, check=True)


def check(suite: str, compiler: str) -> None:
    native = {}
    if suite in ("core", "all"):
        native.update(CORE)
    if suite in ("diagnostics", "all"):
        native.update(DIAGNOSTICS)
    if not shutil.which(compiler):
        raise RuntimeError(f"Local C++ compiler not found: {compiler}. Provision it separately.")
    with tempfile.TemporaryDirectory(prefix="reg-offline-") as directory:
        build = Path(directory).resolve()
        env = dict(os.environ, PYTHONDONTWRITEBYTECODE="1",
                   TMPDIR=str(build), TEMP=str(build), TMP=str(build))
        flags = ["-std=c++23", "-O2", "-Wall", "-Wextra", "-Wpedantic",
                 "-Wconversion", "-Wshadow", "-UNDEBUG", "-pthread", "-Isrc"]
        windows = os.name == "nt"
        for name, sources in native.items():
            output = build / (name + (".exe" if windows else ""))
            links = ["-lws2_32"] if windows and name in {
                "diagnostic_http_transport", "diagnostic_runtime"} else []
            run([compiler, *flags, *sources, "-o", str(output), *links], ROOT, env, 240)
            if name == "diagnostic_fixture_bridge":
                run([sys.executable, "-B", "-m",
                     "tools.diagnostic_scenarios.test_cpp_integration", str(output)], ROOT, env, 90)
            else:
                run([str(output)], build, env, 90)
        if suite in ("core", "all"):
            for program in ("test_package_update.py", "test_publish_local_build.py"):
                run([sys.executable, "-B", "scripts/windows/" + program], ROOT, env, 90)
        if suite in ("diagnostics", "all"):
            run([sys.executable, "-B", "-m", "unittest", "discover",
                 "-s", "tools/diagnostic_scenarios", "-p", "test_lab.py", "-v"], ROOT, env, 90)
    print(f"OFFLINE CHECK PASS ({suite}; {len(native)} native programs + Python suites). "
          "Full application and hardware acceptance are separate.", flush=True)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--suite", choices=["all", "core", "diagnostics"], default="all")
    parser.add_argument("--cxx", default=os.environ.get("CXX", "g++"),
                        help="Path/name of a local GCC-compatible C++ compiler")
    parser.add_argument("--list", action="store_true", help="List source-only test targets")
    args = parser.parse_args()
    if args.list:
        for name, entries in (("core", CORE), ("diagnostics", DIAGNOSTICS)):
            print(name + ": " + ", ".join(entries))
        print("Python: packager, publisher, synthetic fixture validation")
        return 0
    try:
        check(args.suite, args.cxx)
        return 0
    except (OSError, RuntimeError, subprocess.SubprocessError) as exc:
        print(f"OFFLINE CHECK FAILED: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
