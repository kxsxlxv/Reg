# Reg — fast orientation for coding agents

Read this after [AGENTS.md](../AGENTS.md). Goal: understand the system and select relevant source/tests without scanning all of src. This guide describes the integrated hardening branch, not necessarily the default branch or installed executable.

## First five minutes

1. Confirm the local branch, HEAD, working tree and the requested target. Do not fetch or contact GitHub as a prerequisite; follow [offline development](OFFLINE_DEVELOPMENT.md). Do not assume master, test branch or a deployed binary matches the code.
2. Read [architecture](ARCHITECTURE.md) (data flow and invariants).
3. Pick one row below. Read that subsystem's header/implementation and its targeted tests; follow calls from the composition root only as needed.
4. For a known REG issue, check [triage.csv](pre-release-hardening/triage.csv) and [fix evidence](pre-release-hardening/README.md) first. Do not redo a fixed bug because an old report exists.
5. Explain what you can establish offline, what requires a real runner, and what requires the complete testbed.

## Task-to-code map

Paths are relative to the repository root. Start with the named source files, then use the corresponding tests as executable contracts.

| Task / symptom | Where to start | Relevant tests / contract |
| --- | --- | --- |
| CLI defaults or launch flags | [app/CommandLine](../src/app/CommandLine.cpp), [LauncherConfig](../src/launcher/LauncherConfig.cpp) | [command_line_options](../tests/command_line_options_tests.cpp), [launcher_config](../tests/launcher_config_tests.cpp), [runbook](RUNBOOK.md) |
| RTSP stalls, reconnect, shutdown | [RtspDecoder](../src/media/RtspDecoder.cpp), [IoDeadline](../src/media/IoDeadline.hpp), [main](../src/main.cpp), [app helpers](../src/app) | [decoder_cleanup_gate](../tests/decoder_cleanup_gate_tests.cpp), [reconnect_render_contract](../tests/reconnect_render_contract_tests.cpp), [recovery_wait](../tests/recovery_wait_tests.cpp), [restart matrix](RESTART_RECOVERY_VALIDATION.md) |
| Source frame identity/SEI | [FrameIdentitySei](../src/media/FrameIdentitySei.cpp), [FrameIdentityAvFrame](../src/media/FrameIdentityAvFrame.cpp), [source injector](../src/source) | [frame_identity](../tests/frame_identity_tests.cpp), [h264_au_sei](../tests/h264_au_sei_tests.cpp), [source injector tests](../tests/source_frame_identity_injector_tests.cpp), [SEI contract](FRAME_IDENTITY_SEI.md) |
| Raw / GPU / displays | [RawFrameMailbox](../src/video/RawFrameMailbox.hpp), [vulkan](../src/vulkan), [platform](../src/platform), [OptionalDisplayStartup](../src/app/OptionalDisplayStartup.hpp) | [vulkan_error](../tests/vulkan_error_tests.cpp), [optional_display_startup](../tests/optional_display_startup_tests.cpp), [window_identity](../tests/window_identity_tests.cpp) |
| CV missing or wrong scene | [VtrUdpInput](../src/vtr/VtrUdpInput.hpp), [VtrReceiver](../src/vtr/VtrReceiver.cpp), [VtrStore](../src/vtr/VtrStore.hpp), [UdpSocket](../src/platform/UdpSocket.cpp) | [vtr_wire](../tests/vtr_wire_tests.cpp), [vtr_scene](../tests/vtr_scene_tests.cpp), [optional_receiver_health](../tests/optional_receiver_health_tests.cpp), [catalogue workflow](VTR_CONFIG_WORKFLOW.md) |
| Overlay wrong frame / latency | [FrameSynchronizer](../src/video/FrameSynchronizer.cpp), [OverlayFrameBuffer](../src/video/OverlayFrameBuffer.cpp), [main](../src/main.cpp), [ExactSyncDiagnostics](../src/diagnostics/ExactSyncDiagnostics.hpp) | [frame_sync](../tests/frame_sync_tests.cpp), [exact_sync_diagnostics](../tests/exact_sync_diagnostics_tests.cpp) |
| GT boxes/sky/depth/IMU and evaluation | [GtSei](../src/media/GtSei.cpp), [GtAccessUnit](../src/media/GtAccessUnit.hpp), [GtMapWorker](../src/media/GtMapWorker.cpp), [GtRangeHistory](../src/telemetry/GtRangeHistory.hpp), [GtRangeDashboard](../src/render/GtRangeDashboard.cpp) | [gt_sei_osd](../tests/gt_sei_osd_tests.cpp), [gt_map_worker](../tests/gt_map_worker_tests.cpp), [gt_range_history](../tests/gt_range_history_tests.cpp), [camera IMU](CAMERA_IMU_KGT1_AND_FPS_DIAGNOSTICS.md) |
| VTR styles, new outputs, raster | [config/vtr.toml](../config/vtr.toml), [VtrCatalog](../src/vtr/VtrCatalog.cpp), [VtrSceneDraw](../src/vtr/VtrSceneDraw.hpp), [VtrRasterTextures](../src/render/VtrRasterTextures.hpp) | [vtr_catalog](../tests/vtr_catalog_tests.cpp), [Jetson contract fixtures](../tests/jetson-vtr-contract), [wire](vtr-wire-v1.md); both hosts must share exact catalogue bytes |
| Recording, archive, disk errors | [recorder](../src/recorder), [FrameTimingLogger](../src/diagnostics/FrameTimingLogger.cpp) | [blackbox_recorder](../tests/blackbox_recorder_tests.cpp), [recorder_health](../tests/recorder_health_tests.cpp), [gt_au_journal](../tests/gt_au_journal_tests.cpp), [frame_timing_csv_writer](../tests/frame_timing_csv_writer_tests.cpp) |
| Replay | [replay_main](../src/replay_main.cpp), [replay](../src/replay) | [replay_foundation](../tests/replay_foundation_tests.cpp), [vtr_journal](../tests/vtr_journal_tests.cpp) |
| Telemetry, API, metrics | [TelemetryModel](../src/telemetry/TelemetryModel.cpp), [diagnostics](../src/diagnostics), [API contract](../src/diagnostics/api/DiagnosticContract.hpp), [adapter](../src/diagnostics/adapter/TelemetryAdapter.hpp), [OpenAPI](../src/diagnostics/api/codec/OpenApiDocument.hpp) | [diagnostic runtime](../tests/diagnostic_runtime_v1_tests.cpp), [codec](../tests/diagnostic_api_codec_tests.cpp), [HTTP transport](../tests/diagnostic_http_transport_tests.cpp), [adapter](../tests/diagnostic_telemetry_adapter_tests.cpp), [runtime API](DIAGNOSTICS_API_V1_RUNTIME.md) |
| Local build registry / branch selection | [LocalBuildCatalog](../src/launcher/LocalBuildCatalog.hpp), [launcher main](../src/launcher/main.cpp), [publisher](../scripts/windows/publish-local-build.py) | [catalog tests](../tests/local_build_catalog_tests.cpp), [publisher tests](../scripts/windows/test_publish_local_build.py), [local builds](LOCAL_BUILDS.md) |
| Launcher/updater/UI | [launcher](../src/launcher), [remote](../src/remote) for NetImgui | [launcher_process](../tests/launcher_process_tests.cpp), [launcher_layout](../tests/launcher_layout_tests.cpp), [update_protocol](../tests/update_protocol_tests.cpp), [update_release_selection](../tests/update_release_selection_tests.cpp), [launcher notes](LAUNCHER.md) |

## What not to confuse

- **Reg vs kernel-vision:** Reg is the receiver/observer; algorithm thresholds/models live on Jetson. The shared CV configuration contract is the VTR catalogue plus agreed wire/session semantics; source FrameKey is also a cross-host contract.
- **Video identity vs CV transport:** RGF1 FrameKey is source-owned; VTR session, sequence and catalogue hash do not replace it.
- **Playback vs arrival:** newest Raw and delayed exact Overlay intentionally have different policies.
- **Live vs benchmark recording:** optional compressed live journal versus strict original-AU capture evidence.
- **Presentation vs scanout:** application-side accepted presentation is not proof of emitted photons.
- **No signal vs failed subsystem:** an empty scene can be valid; receiver exceptions and ordinary silence are different.
- **Diagnostic API vs NetImgui vs future MCP:** distinct interfaces, responsibilities and implementation status.
- **Historical CVM1/MVP docs vs native VTR:** use [documentation index](README.md), not whichever result a text search returns first.

## Minimal evidence for a code change

- Reproduce or express the violated invariant in a focused deterministic test. Keep unrelated refactoring out.
- Check CMake test registration, not just filenames; run affected tests and full available suite. See [runbook](RUNBOOK.md).
- For runtime changes follow AGENTS.md observability policy (counter scope, failure states, schema/agent guidance where applicable).
- If host is off, source inspection, pure tests, headless diagnostic tests and documentation are useful; GPU/Vulkan display, RTSP interruption, actual Jetson and device/disk fault recovery remain unverified. Do not move the trusted self-hosted branch without authorization.
- In the handoff record commit, changed contract, tests actually run, blockers and exact next physical acceptance step. Update this map and architecture when module ownership or runtime boundaries change.
