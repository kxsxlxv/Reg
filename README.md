# Reg

Reg is a C++23 research/pet project for frame-accurate observation of a heterogeneous UAV simulation testbed. It receives H.264 RTSP video from UNIGINE/MediaMTX, combines it with exact-frame CV results from Jetson, and presents, records and diagnoses the streams on an NVIDIA/Vulkan desktop.

It is **not** a flight controller or a certified HIL system.

## Start here

- [Agent orientation (AGENT_GUIDE)](docs/AGENT_GUIDE.md) — task-to-code map; read this before searching the whole repository.
- [Current architecture](docs/ARCHITECTURE.md) — host responsibilities, data flow, frame identity, threading and failure boundaries.
- [Offline development](docs/OFFLINE_DEVELOPMENT.md) — local edits and regression tests without GitHub, internet or runner.
- [Runbook](docs/RUNBOOK.md) — build, launch, diagnose and test, including without the physical testbed.
- [Documentation index](docs/README.md) — current contracts versus historical proposals.
- [AGENTS.md](AGENTS.md) — mandatory engineering and observability rules.

## What is implemented

| Component | Role |
| --- | --- |
| `reg_probe` | Live hardware RTSP decode; Raw, exact CV Overlay, Telemetry; compressed Blackbox; optional NetImgui and read-only HTTP diagnostics. |
| `reg_launcher` | Separate desktop control panel: profiles, child process, display routing, logs and Windows updates. |
| `reg_replay` | Offline recorded MKV playback with metadata journal. Not a substitute for live hardware acceptance. |
| `reg_updater` (Windows) | Separate staged runtime update/install helper. |

Live CV uses native **VTR v1**, not CVM1. The source-owned H.264 RGF1 SEI supplies the FrameKey `(stream_epoch, frame_id)`; CV, ground truth and video must correspond to this exact key. See [VTR configuration](docs/VTR_CONFIG_WORKFLOW.md) and [frame identity](docs/FRAME_IDENTITY_SEI.md).

Raw is newest-frame-wins. Delayed Overlay never uses a nearby or latest CV result instead of an exact match. Live decoded video stays on GPU, using FFmpeg/Vulkan hardware decode and Vulkan rendering; recording must not block decode. Diagnostic failure must not stop independent video.

## Quick start

On a configured Windows build, run the launcher or start the probe from a working directory containing the matching `config/vtr.toml`:

```powershell
.\reg_probe.exe --url rtsp://HOST:8555/reg --enable-diagnostic-api
```

Replace HOST with the actual RTSP server. See the [runbook](docs/RUNBOOK.md) for prerequisites, paths, video-only smoke test, diagnostics and the shared VTR catalogue/session requirements.

## Development status

This documentation describes the integration source on `fix/pre-release-hardening`, reviewed against commit `17765e01c20be` (2026-12-10). Do not assume the default branch or an installed release contains the same implementation. The trusted Windows CI branch is `test/self-hosted-reg-ci`; only move it for an authorized build/test.

The [hardening register](docs/pre-release-hardening/triage.csv) and [change evidence](docs/pre-release-hardening/README.md) distinguish code fixes, deferred work and unverified integration. Green automated tests do not establish three-host hardware acceptance. Cross-host diagnostics, MCP integration and reproducible AI-assisted experiments remain design goals beyond the existing Reg-local API; see [Testbed Intelligence](docs/TESTBED_INTELLIGENCE_VISION.md).
