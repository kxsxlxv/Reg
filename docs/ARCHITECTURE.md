# Reg — current architecture

Reviewed against integration commit `17765e01c20be` on 2026-12-10. This is the current architectural map, not a feature roadmap or a certification of live hardware behaviour. For detailed contracts use [the index](README.md); for code and test entry points use [AGENT_GUIDE.md](AGENT_GUIDE.md).

## 1. System boundary

| Host | Owns | Sends / receives |
| --- | --- | --- |
| Ubuntu / UNIGINE SIM + MediaMTX | Simulation, source frame identity, ground truth, H.264 encoding/distribution | H.264 over RTSP to consumers; SEI travels in the compressed video |
| Jetson Orin Nano / kernel-vision | Inference, tracking, algorithm profiles, CV scene/raster generation | Native VTR UDP to Reg; separate KPF1 performance datagrams |
| Windows Reg workstation (Linux also builds) | Reception, exact join, GPU presentation, recording, local diagnostics | RTSP and VTR input; optional local HTTP and NetImgui UI |

Reg does not own Jetson models, UNIGINE simulation or MediaMTX configuration. The adjacent projects are separately versioned; files mirrored in Reg tests are contract fixtures, not the live Jetson source tree.

```mermaid
flowchart TD
    S["UNIGINE source + SEI"] --> M[MediaMTX RTSP]
    M --> J["Jetson CV"]
    M --> D["Reg FFmpeg/Vulkan decode"]
    J --> V["VTR UDP receiver"]
    D --> R["Raw mailbox"]
    D --> B["Delayed video buffer"]
    V --> E["Exact FrameKey join"]
    B --> E
    E --> O["CV Overlay"]
    D -. "demuxed compressed packets" .-> C["Blackbox recorder"]
```

The recorder receives packets from Reg's demux path, not a second connection from MediaMTX. Telemetry observes these paths; it is not an intermediary for frame delivery.

## 2. Live process

[main.cpp](../src/main.cpp) is the composition root. The command-line parser ([CommandLine.hpp](../src/app/CommandLine.hpp), [CommandLine.cpp](../src/app/CommandLine.cpp)) defines flags and defaults. SDL/Vulkan owns the windows and event loop. Decode runs separately, as does optional UDP metadata reception. Recorder, map worker, timing logger and diagnostic sampler have their own bounded background work.

| Path | Implementation and contract |
| --- | --- |
| RTSP + decode | [RtspDecoder](../src/media/RtspDecoder.cpp) opens FFmpeg, demuxes and decodes H.264 into Vulkan frames. Shared device/queues must obey Vulkan ownership/synchronization. No software fallback. |
| Raw | [RawFrameMailbox](../src/video/RawFrameMailbox.hpp) publishes newest video; renderer consumes the latest available reference rather than a growing FIFO. |
| Source identity / GT | [FrameIdentitySei](../src/media/FrameIdentitySei.cpp), [GtSei](../src/media/GtSei.cpp), [GtAccessUnit](../src/media/GtAccessUnit.hpp) parse AU SEI. Ground-truth bounding boxes and camera/IMU (KGT1), sky (KSM1) and depth (KDM1) belong to source frames; maps decode asynchronously in [GtMapWorker](../src/media/GtMapWorker.cpp). |
| CV | [VtrUdpInput](../src/vtr/VtrUdpInput.hpp), [VtrReceiver](../src/vtr/VtrReceiver.cpp), [VtrWire](../src/vtr/VtrWire.cpp), [VtrStore](../src/vtr/VtrStore.hpp) validate, reassemble and retain native scenes keyed by exact frame identity. |
| Exact Overlay | [OverlayFrameBuffer](../src/video/OverlayFrameBuffer.cpp), [FrameSynchronizer](../src/video/FrameSynchronizer.cpp) and application playout logic enforce the configured deadline and exact-key join. Missing metadata at deadline is a drop, not permission to reuse a different frame's scene. |
| Presentation | [VideoRenderer](../src/vulkan/VideoRenderer.cpp), [Swapchain](../src/vulkan/Swapchain.cpp), [VulkanVideoFrameAccess](../src/vulkan/VulkanVideoFrameAccess.cpp) consume hardware frames; [render](../src/render) supplies ImGui, GT and overlay primitives. Optional GT/raster visualization is not a CPU roundtrip of live RGB video. |
| Recording | [BlackboxRecorder](../src/recorder/BlackboxRecorder.cpp) queues compressed packets to [SegmentedMkvWriter](../src/recorder/SegmentedMkvWriter.cpp); [VtrJournal](../src/recorder/VtrJournal.cpp) retains native metadata. Segments rotate at suitable keyframes and completed recordings follow retention. |
| Observation | [TelemetryModel](../src/telemetry/TelemetryModel.cpp), [ExactSyncDiagnostics](../src/diagnostics/ExactSyncDiagnostics.hpp), [FrameTimingLogger](../src/diagnostics/FrameTimingLogger.cpp), [DiagnosticRuntime](../src/diagnostics/api/runtime/DiagnosticRuntime.cpp). KPF1 receiver uses metadata port + 1 when possible. |

## 3. Identity and clocks

- Source RGF1 unregistered H.264 SEI provides stream epoch, frame ID and source timestamp. The key is **(stream_epoch, frame_id)**, never frame ID alone, local presentation count, UDP sequence or closest timestamp.
- Ground truth belongs to the original compressed AU; decoded frame association must preserve exact PTS/key ownership even if frames reorder. Map results belong to the immutable matching frame, not whichever frame is being displayed.
- VTR uses logical VTR1 frames carried by VTF1 fragments; its sender session and shared catalogue hash are separate checks, not video identity. Empty valid results differ from loss. Scene/raster rendering and benchmark selection use catalogue definitions.
- The canonical `config/vtr.toml` is shared byte-for-byte with kernel-vision. A catalogue change requires coordinated deployment and restart. Jetson algorithm profiles are not Reg profiles.
- Do not subtract independent hosts' steady-clock values. Local playout and waits use local monotonic time. UTC correlation requires measured uncertainty.
- [FrameIdentity specification](FRAME_IDENTITY_SEI.md), [VTR wire](vtr-wire-v1.md), [VTR workflow](VTR_CONFIG_WORKFLOW.md), [camera/IMU diagnostics](CAMERA_IMU_KGT1_AND_FPS_DIAGNOSTICS.md).

CVM1 code/tests still exist for compatibility and historical tooling; it is not the live Reg CV transport. Do not reintroduce a dual live protocol accidentally.

## 4. Failure and latency boundaries

Raw is the mandatory output. CV reception remains configured when Overlay, Telemetry or recorder is enabled; disabling only Overlay does not disable all CV input. Catalogue validation is a configuration prerequisite for CV-enabled startup, not the same as a later optional UDP receive failure. Overlay, Telemetry, recorder (in live capture), metadata/performance reception, NetImgui and HTTP diagnostics are optional subsystems. An optional local failure should be observable and isolated; a global Vulkan device loss must reach device/session recovery instead of being mistaken for a local optional-window failure.

Decode session ends/reconnects are handled with backoff; stale queues/resources must be cleared and cleanup synchronized before a new session consumes their resources. On POSIX, the installed SIGTERM/SIGINT handlers set the stop flag; retry waiting observes that flag rather than starting another device runtime. An already blocked driver call is a separate limitation. Windows UDP receive exceptions (including REG-004) must not terminate independent RGB/recording. Do not interpret an H.264 SEI parse warning alone as evidence for a UDP socket failure.

Queues are bounded; optional background work cannot backpressure live decode indefinitely. Check counters, drops and recovery scope instead of hiding failures with retries or unlimited buffering.

Ordinary live recording can be incomplete and report errors without stopping Raw. Benchmark archive capture is deliberately stricter: [GtAuJournal](../src/recorder/GtAuJournal.cpp) retains original compressed AUs/SEI before leaky display queues; failed/empty/incomplete local capture must fail closed (exit 3 for the benchmark completeness failure). A successful local archive does not prove that the producer emitted or the network delivered all source frames.

## 5. Other executables

- [Launcher entry point](../src/launcher/main.cpp) owns UI/profile selection and child process supervision via [ProcessManager](../src/launcher/ProcessManager.cpp). It launches Reg rather than decoding frames itself. On Windows the [local build catalogue](LOCAL_BUILDS.md) selects isolated, tested runtime snapshots by exact branch/commit; the trusted runner publishes them independently of the compiler cache. Portable updates remain separate.
- [UpdateManager](../src/launcher/UpdateManager.cpp) selects, verifies and stages releases; [updater_main](../src/launcher/updater_main.cpp) is a separate Windows installer helper. User data is not managed release content.
- [replay_main.cpp](../src/replay_main.cpp) is offline playback; [ReplayClock](../src/replay/ReplayClock.cpp), [ReplayMetadataIndex](../src/replay/ReplayMetadataIndex.cpp) handle playback time and recorded metadata. Replay timing/presentation are separate from live Raw acceptance.

## 6. Observability

TelemetryModel owns Reg-local observations. The opt-in Diagnostic API samples bounded history off hot threads and serves immutable snapshots over loopback HTTP. It is read-only, not a process controller, and remains useful without a visible Telemetry window. HTTP liveness is not a video health verdict. NetImgui is a separate optional remote UI, not the diagnostic API.

Counters distinguish decode, presentation and exact join; a submitted/accepted present is not measured physical scanout. Matched-only percentiles do not include all missing/late samples. Unknown data is not zero. No cross-host metric/exporter/MCP integration should be assumed beyond what a live capability response and target run prove.

See [runtime API](DIAGNOSTICS_API_V1_RUNTIME.md), [agent diagnostics](DIAGNOSTICS_AGENT_README.md), [measurement rules](TELEMETRY_ANALYTICS_RESPONSIBILITIES.md) and [hardening evidence](pre-release-hardening/README.md).
