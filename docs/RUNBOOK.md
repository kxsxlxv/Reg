# Reg — build, run and diagnose

Use the intended source revision and the matching deployed executable, not an arbitrary older release. Commands below are examples; substitute the actual endpoint, installation and catalogue paths.

## Build and launch

See [BUILD.md](BUILD.md) for toolchain/dependencies and [LAUNCHER.md](LAUNCHER.md) for UI and packaging. Current target is Windows/NVIDIA; Linux builds are supported but target desktop acceptance is separate. The full build needs C++23, CMake >= 3.28, SDL3, Vulkan headers/loader and glslc, FFmpeg with Vulkan H.264 decode. Initialize submodules before building.

Windows local development, from checkout in PowerShell with MSYS2 UCRT64 installed:
```powershell
git submodule update --init --recursive
powershell -ExecutionPolicy Bypass -File .\scripts\windows\bootstrap-ucrt64.ps1
```

The bootstrap builds/tests into `build-win`. If starting the probe from UCRT64, include runtime DLL directories as in BUILD.md. Alternatively open an existing deployed Launcher (`reg_launcher.exe` in build trees; Launcher.exe in portable releases), choose an RTSP profile and start. Do not mix executable/DLL files from distinct builds.

### 1. Isolate video only

From a directory containing the built executable and its runtime dependencies (PowerShell):

```powershell
.\reg_probe.exe --url rtsp://HOST:8555/reg --disable-overlay --disable-recorder --disable-telemetry --disable-netimgui
```

This disables the CV-dependent consumers and does not require Jetson. It still requires a real RTSP H.264 source and the compatible Vulkan Video device. For the source identity probe, add `--identity-probe-frames 300` (requires valid non-duplicate, non-regressing identities and exits after the probe). Use normal live mode for reconnect testing.

### 2. Full live path

```powershell
.\reg_probe.exe --url rtsp://HOST:8555/reg --vtr-session 42 --vtr-catalog C:/path/to/vtr.toml --enable-diagnostic-api
```

Use a real matching catalogue and sender session, not necessarily 42. A bad catalogue can fail startup before optional receiver failure isolation. The process opens Raw and optional Overlay/Telemetry; Windows automatic routing historically uses monitors 3/2/1 respectively. Direct CLI relative paths use its working directory; launcher profiles resolve catalogue paths against the executable directory and use a session working directory. See [VTR deployment](VTR_CONFIG_WORKFLOW.md).

| Option | Default / purpose |
| --- | --- |
| `--max-delay-us`, `--reorder-queue-size` | 0 / 0 aggressive RTSP latency tuning, not universally optimal |
| `--extra-hw-frames` | 32 extra Vulkan decode surfaces |
| `--raw-display`, `--overlay-display`, `--telemetry-display` | 0 automatic; positive display ordinal |
| `--reserved-display` | 0 none; avoid display temporarily switched to Jetson |
| `--metadata-bind`, `--metadata-port` | 0.0.0.0 / 50010 UDP; KPF1 on next port when possible |
| `--vtr-session`, `--vtr-catalog` | 42 / config/vtr.toml; both peers must match |
| `--overlay-delay-ms` | 150 ms; exact-frame playout deadline |
| `--record-dir`, `--record-segment-ms`, `--record-retention-sec`, `--record-queue-capacity` | blackbox / 5000 / 300 / 2048 |
| `--gt-capture-policy` | live; benchmark enables original-AU archive and strict capture completeness |
| `--reconnect-initial-ms`, `--reconnect-max-ms` | 250 / 2000 |
| `--enable-diagnostic-api`, `--diagnostic-api-port` | off / 8765, IPv4 loopback only |
| `--netimgui-port`, `--disable-netimgui` | 8888, optional remote UI in enabled builds |

For the exact revision use `reg_probe --help` and [CommandLineOptions](../src/app/CommandLine.hpp). NetImgui requires the appropriate CMake build option. It is not HTTP diagnostics.

### 3. Query the running probe (local machine)

```powershell
curl.exe http://127.0.0.1:8765/healthz
curl.exe http://127.0.0.1:8765/v1/capabilities
curl.exe http://127.0.0.1:8765/v1/status
curl.exe "http://127.0.0.1:8765/v1/snapshot?sections=rtsp,video,cv,exact_sync,recorder,ui"
```

No token is needed on the current loopback API. Do not expose it to LAN. 503 before the first timed sample is expected; /healthz only establishes listener liveness. Check freshness and reset scopes before computing rates. See [runtime API](DIAGNOSTICS_API_V1_RUNTIME.md).

### 4. Replay

```powershell
.\reg_replay.exe --video C:/recordings/segment.mkv --metadata-dir C:/recordings --speed 1
```

Use the recorded video's corresponding metadata directory. `--legacy-cvm1` is explicit compatibility for old recordings, not a live input mode. Replay still uses graphics/media runtime dependencies.

## Troubleshooting

| Observation | First discriminating check |
| --- | --- |
| No Raw video | Confirm publisher/MediaMTX path, RTSP reachability, FFmpeg packet/decode progress; do not infer CV failure. |
| Decoder advances, Raw stalls | Renderer, swapchain, display routing / device loss; counts are not physical scanout. |
| Raw advances, Overlay absent | Jetson sender, firewall/UDP port, session and exact catalogue hash, valid key on both inputs, delay/drop statistics. |
| UDP receive exception (e.g. WSA 997) | Check receiver-failure latch vs ordinary silence, whether independent RGB/recorder continue. See REG-004 hardening and agent diagnostics. |
| H.264 SEI truncated | Preserve exact source/decoder log and identity/GT stats; distinguish malformed/truncated SEI from receiver/socket error. Do not assume one caused the other. |
| Recording/CSV write failure | Check directory/permissions/disk and recorder counters; live output should stay independent; benchmark completeness requires final output evidence. |
| API down but video works | Check opt-in flag, bind failure, port collision and loopback Host. API is optional. |

Launcher profiles are under %LOCALAPPDATA%/Reg/profiles on Windows. The launcher writes session manifest and stdout/stderr, timing CSV and screenshots under its session directory; rolling recordings persist outside that session. Redact logs, URLs and credentials before sharing.

## What to test while the host is off

Start with `python3 scripts/check-offline.py` (or `--suite core` / `--suite diagnostics`); the script runs local C++ and Python checks without GitHub, an internet connection or graphics/media dependencies. For full cached builds configure with `REG_OFFLINE=ON`. See [OFFLINE_DEVELOPMENT.md](OFFLINE_DEVELOPMENT.md).

- Inspect code and issue evidence from [hardening](pre-release-hardening/README.md).
- Pure C++ tests in tests/ cover identity, frame sync, VTR, catalogue, state machines, statistics and many failure conditions.
- [Diagnostics headless workflow](../.github/workflows/diagnostics-headless.yml) contains executable commands for building/testing statistics, exact sync, fixtures, JSON, loopback transport and runtime sampling without FFmpeg/Vulkan/Jetson. Run the corresponding commands locally when compiler and Python are available.
- For a full configured build: `ctest --test-dir build-win --output-on-failure` (UCRT64) or `ctest --test-dir build --output-on-failure` (Linux single-config; add -C RelWithDebInfo for multi-config).
- The trusted Windows CI runs only on pushes to `test/self-hosted-reg-ci`; only the owner-authorized integration flow should advance it. [SELF_HOSTED_CI.md](SELF_HOSTED_CI.md) describes the persistent cache and runner boundary.
- Hosted Windows workflows target designated development/release branches and PRs; Linux build is currently manual workflow dispatch. Do not publish a release just to run tests.

When the testbed returns, validate sustained RTSP playback, exact VTR/GT association, optional output failures, actual restart recovery, recorder integrity and target display/latency behaviour. [Restart validation](RESTART_RECOVERY_VALIDATION.md) is a test matrix, not evidence that every scenario passed. No source review or synthetic test can replace those acceptance runs.
