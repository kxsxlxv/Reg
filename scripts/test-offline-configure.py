#!/usr/bin/env python3
"""Exercise offline CMake guards with tiny local fixtures, without SDKs."""
import argparse
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cmake", default="cmake")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="reg-offline-configure-") as directory:
        root = Path(directory)
        source = root / "source"
        source.mkdir()
        (source / "CMakeLists.txt").write_text(
            'cmake_minimum_required(VERSION 3.28)\nproject(offline_guard NONE)\n'
            'set(REG_OFFLINE ON)\n'
            f'list(APPEND CMAKE_MODULE_PATH "{(ROOT / "cmake").as_posix()}")\n'
            'include(RegOffline)\n'
            'FetchContent_Declare(ProbeDependency GIT_REPOSITORY "invalid-local-only-url" GIT_TAG never)\n'
            'reg_require_cached_dependency(ProbeDependency)\n'
            'FetchContent_MakeAvailable(ProbeDependency)\n'
            'include(RegFonts)\n', encoding="utf-8")
        dependency = root / "dependency"
        dependency.mkdir()
        (dependency / "CMakeLists.txt").write_text(
            'cmake_minimum_required(VERSION 3.28)\nadd_library(offline-probe INTERFACE)\n',
            encoding="utf-8")
        fonts = root / "fonts"
        fonts.mkdir()
        for filename, size in (("Roboto.ttf", 400000), ("MaterialSymbolsOutlined.ttf", 8000000)):
            with (fonts / filename).open("wb") as stream:
                stream.truncate(size)  # size-check fixtures; never deployed as actual fonts

        def configure(name, *options, expected_error=None):
            command = [args.cmake, "-S", str(source), "-B", str(root / name), *options]
            result = subprocess.run(command, capture_output=True, text=True, timeout=60)
            print("+", subprocess.list2cmdline(command))
            if expected_error is None:
                if result.returncode:
                    raise RuntimeError(result.stdout + result.stderr)
            elif result.returncode == 0 or expected_error not in result.stdout + result.stderr:
                raise RuntimeError("Unexpected configure result\n" + result.stdout + result.stderr)

        configure("missing-dependency", expected_error="REG_OFFLINE: missing local ProbeDependency source")
        override = f"-DFETCHCONTENT_SOURCE_DIR_PROBEDEPENDENCY={dependency}"
        configure("missing-font", override, expected_error="REG_OFFLINE: missing or incomplete local font")
        configure("provided", override, f"-DREG_FONT_CACHE_DIR={fonts}")
        cached = root / "cached"
        cached_source = cached / "_deps" / "probedependency-src"
        cached_source.mkdir(parents=True)
        (cached_source / "CMakeLists.txt").write_bytes((dependency / "CMakeLists.txt").read_bytes())
        configure("cached", f"-DREG_FONT_CACHE_DIR={fonts}")
        print("Offline configure guards: PASS")


if __name__ == "__main__":
    main()
