# Reg documentation map

The current architecture and source orientation describe the integrated hardening branch (source baseline 17765e01c20be, 2026-12-10). Older design documents are retained for context, not as evidence of live features. For conflicts, use the actual checked-out source and executable contract tests, then the current guides. Verify the deployed revision separately.

## Start here (current)

| Document | Use |
| --- | --- |
| [AGENTS.md](../AGENTS.md) | Mandatory contribution rules |
| [Agent guide](AGENT_GUIDE.md) | Task → source files → tests |
| [Architecture](ARCHITECTURE.md) | Host/data flow, identity, ownership, failure boundaries |
| [Offline development](OFFLINE_DEVELOPMENT.md) | Mandatory local edits/tests and dependency provisioning boundary |
| [Runbook](RUNBOOK.md) | Build, launch, troubleshooting, offline tests |
| [Hardening register](pre-release-hardening/triage.csv) / [evidence](pre-release-hardening/README.md) | REG issues, fixes and acceptance status |

## Component contracts and operational references

| Area | Read |
| --- | --- |
| Shared VTR catalogue/deployment | [VTR config workflow](VTR_CONFIG_WORKFLOW.md), [wire format](vtr-wire-v1.md) (format reference with historical sections) |
| Source identity / simulator | [Frame SEI](FRAME_IDENTITY_SEI.md), [source validation](SOURCE_IDENTITY_VALIDATION.md), [UNIGINE integration](UNIGINE_RTSPSTREAMER_INTEGRATION.md), [KGT1 and camera IMU](CAMERA_IMU_KGT1_AND_FPS_DIAGNOSTICS.md) |
| Diagnostics | [API v1 runtime](DIAGNOSTICS_API_V1_RUNTIME.md), [agent playbooks](DIAGNOSTICS_AGENT_README.md), [metric catalog and roadmap](DIAGNOSTICS_API_SPEC.md), [KPF1 telemetry](JETSON_PERFORMANCE_TELEMETRY.md) |
| Build / GUI / remote UI | [Build](BUILD.md), [Launcher](LAUNCHER.md), [local build selection](LOCAL_BUILDS.md) (chronological notes; newest cutover supersedes older CVM1 setup), [NetImgui](NETIMGUI_INTEGRATION.md), [trusted Windows CI](SELF_HOSTED_CI.md) |
| Acceptance | [RTSP restart matrix](RESTART_RECOVERY_VALIDATION.md), [offline diagnostics acceptance](DIAGNOSTICS_OFFLINE_ACCEPTANCE.md), [Phase A smoke test](PHASE_A_SMOKE_TEST.md) (video baseline only) |

## Historical or forward-looking (not current runtime instructions)

- [Original MVP architecture](MVP_ARCHITECTURE.md) — early scope; live metadata, recorder/replay and diagnostics are no longer merely proposed.
- [VTR design proposal](vtr-protocol-v1.md) — historical Phase 1 plan; use the current VTR workflow for deployment.
- [CVM1 wire](METADATA_PROTOCOL.md), [old sender](JETSON_METADATA_SENDER.md), [CVM1 flags](cvm1-semantic-flags.md) — legacy protocol, not current live CV.
- [GT dashboard](GT_RANGE_DASHBOARD.md), [simulator stages](SIMULATOR_GT_INTEGRATION_STAGES.md) — earlier integration stages; consult current architecture/source for VTR/GT behaviour.
- [Testbed intelligence vision](TESTBED_INTELLIGENCE_VISION.md), [analytics responsibilities](TELEMETRY_ANALYTICS_RESPONSIBILITIES.md), [offline diagnostics plan](DIAGNOSTICS_OFFLINE_IMPLEMENTATION_PLAN.md) — design goals and measurement rules, not a list of deployed components.
- [Parallel-agent handoffs](handoffs/README.md), [Phase 2 handoffs](handoffs/PHASE2_README.md) — historical coordination and implementation provenance.

## Keep it useful

Update the nearest contract and its tests when changing behaviour. Update ARCHITECTURE or AGENT_GUIDE when ownership, entry points or boundaries change. Put new current references in this index; mark superseded material instead of silently deleting provenance. Distinguish implemented, planned, tested offline and accepted on hardware.
