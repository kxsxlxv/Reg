# Offline development — mandatory workflow

Reg must remain editable and testable by a human or AI coding agent using only
a **local checkout and provisioned tools**. GitHub is a synchronization and
review channel, not a build/test dependency. The trusted Windows runner is an
integration convenience, not the only way to validate a change.

## 1. Start locally

From the checkout:

```bash
git status --short --branch
git rev-parse HEAD
git diff
python3 scripts/check-offline.py --list
```

These commands do not call a remote. Read AGENTS.md, the architecture and the
specific tests. Change code in the local worktree, inspect the diff, run the
relevant tests and, if desired, create a local commit. No GitHub token,
`git fetch`, push, Actions run or release is necessary. A remote sync is a
separate action. If an agent session has only a remote connector and no source
checkout, it does not yet satisfy the offline prerequisite: provide or
materialize the intended revision once, then use local files.

## 2. Dependency-free tests (recommended first)

Requirements: Python 3.10+ and GCC/Clang supporting C++23, available locally.
No graphics SDK, media libraries, FFmpeg/ImGui submodule, CMake, package
manager, GitHub or external internet connection is needed.

```bash
python3 scripts/check-offline.py                 # all source-only suites
python3 scripts/check-offline.py --suite core    # launcher, file safety, app helpers
python3 scripts/check-offline.py --suite diagnostics
python3 scripts/check-offline.py --cxx /usr/bin/g++
```

Windows: from a locally provisioned UCRT64 shell, use
`python scripts/check-offline.py --suite all` with g++ on PATH.
`--cxx` accepts a single compiler executable name/path (not shell options).
The test runner compiles existing C++ tests into a private temporary directory,
runs Python tests with the same interpreter, uses isolated test artifacts,
propagates any compile/test/timeout failure as nonzero, and removes only its own
temporary work. Diagnostics tests may use localhost loopback; no external
service is required. The hosted headless workflow calls this same script
rather than maintaining a second set of compiler commands.

A new pure regression should be registered in CTest and added to the relevant
source-only suite if it has no external dependency. If a change requires an
external SDK, keep the test runnable once that SDK is locally provisioned;
do not mock away the actual contract just to claim offline success.

## 3. Full build offline with local dependencies

A full desktop build needs the C++23 compiler, CMake >= 3.28, Vulkan headers/
loader and glslc, FFmpeg development build, zstd, pinned submodule working
trees, SDL3, nlohmann/json, tomlplusplus and the pinned fonts. NetImgui is an
optional pinned submodule. **Provisioning these once is different from
requiring internet for every edit.** Acquire them in advance in an authorized
setup step, or transfer an existing dependency/source cache from a matching
toolchain host. Preserve exact revisions and keep user data out of the cache.

With a previously configured local build tree:

```bash
cmake -S . -B build -DREG_OFFLINE=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Use the pre-existing FFmpeg/SDK/toolchain settings; for Windows UCRT64 typical
local tree is build-win and the FFmpeg prefix is .deps/ffmpeg-ucrt64. For a
new build directory, provide explicit paths to the pre-provisioned source
trees (examples, adjust to real paths):

```bash
cmake -S . -B build-offline -DREG_OFFLINE=ON \
  -DFFMPEG_ROOT=/local/deps/ffmpeg \
  -DFETCHCONTENT_SOURCE_DIR_SDL3=/local/deps/SDL \
  -DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON=/local/deps/json \
  -DFETCHCONTENT_SOURCE_DIR_TOMLPLUSPLUS=/local/deps/tomlplusplus \
  -DREG_FONT_CACHE_DIR=/local/deps/fonts
cmake --build build-offline --parallel
ctest --test-dir build-offline --output-on-failure
```

On Windows use PowerShell continuations or a single line and actual absolute
Windows paths. If SDL3 is already installed locally, `-DREG_FETCH_SDL3=OFF`
uses its package instead. Cached FetchContent source directories in
`<build>/_deps/*-src` are discovered if no explicit source override is set.
Fonts may already exist in the build tree's fonts directory or be supplied
from the local font cache (Roboto.ttf and MaterialSymbolsOutlined.ttf).

`REG_OFFLINE=ON` disables Reg's FetchContent download/update paths and font
downloads and checks required local dependency sources before use. Missing
assets fail with a local prerequisite error, not an automatic download.
To exercise just the CMake guards without graphics SDKs, run

```bash
python3 scripts/test-offline-configure.py
```

The optional test needs a local CMake >= 3.28 and uses isolated fake dependency
and font fixtures; it does not fetch anything or build the application.

Normal provisioning/legacy CI can still use the existing online configure
mode (`REG_OFFLINE=OFF`). Offline mode is not an OS-level firewall; use a
disconnected host or network policy if you need to enforce that for all
third-party toolchain processes as well.

## 4. Handoff and acceptance

Report exact local revision/diff, test command, results and any missing
prerequisite. Distinguish source-only PASS, full application build/CTest, and
physical testbed acceptance. A source-only regression does not prove Windows
UI, Vulkan, RTSP or Jetson behaviour. Keep the runner and release workflows
separate from ordinary code editing. Absence of the runner or internet is
not itself a blocker for pure tests; lack of the relevant local dependency
may block a full build, but never invent a PASS.
