# Checkpoint
```yaml
audit:
  repository: kxsxlxv/Reg
  commit_sha: "41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f"
  branch_or_tag: "test/self-hosted-reg-ci"
  audit_artifact_branch: audit/pre-release-review
  artifact_directory: docs/pre-release-audit/
  completed_stages: [1, 2]
  current_stage: 3
  current_batch: 1
  stage_status: PENDING
  reviewed_files: 44
  partial_files: 70
  unread_files: 208
  excluded_files: 4 # submodule gitlinks, not blobs
  blocked_files: 0
  finding_ids:
    P0: []
    P1: [REG-003, REG-004, REG-011]
    P2: [REG-001, REG-005, REG-006, REG-007, REG-009, REG-010, REG-012, REG-013, REG-014, REG-015, REG-016, REG-017]
    P3: [REG-002, REG-008]
  high_impact_unverified:
    - R2 catalog degradation policy vs mandatory RGB/recording
    - R3 diagnostic-only CV input
    - R4 GPU retirement and recovery
    - R5 separate RTSP incident
    - R6 Windows update trust and rollback
    - R7 real producer payload/PTS and complete source evidence
  artifacts: [00_SCOPE_AND_ARCHITECTURE.md, coverage.csv, findings.md, stage_01.md, stage_02.md, handoff.md, VALIDATION_BACKLOG.md]
  exact_next_files_and_symbols:
    - src/media/RtspDecoder.cpp/.hpp run, openInput, openDecoder, close, sendPacket, drainFrames, interruptCallback
    - src/media/IoDeadline.hpp, FfmpegError.hpp, CompressedVideoPacket.cpp/.hpp, VideoStreamDescriptor.cpp/.hpp, VulkanHwDevice.cpp/.hpp
    - src/video/VideoFrame.cpp/.hpp, RawFrameMailbox.hpp; main.cpp callbacks, reconnect handshake and no-signal boundaries
    - docs/RESTART_RECOVERY_VALIDATION.md, tests/reconnect_render_contract_tests.cpp and applicable media tests from coverage.csv
  outstanding_questions:
    - Owner reports real Blackbox and Replay never practically tested; stage 8 end-to-end acceptance NOT RUN
    - RTSP/MediaMTX incident separate static evidence lane; no established root cause
    - GPU retirement stage 4; NetImgui upstream lifecycle stage 6, metrics stage 7, benchmark integrity stage 8
    - Exact CTest XML and release package/tag linkage deferred stage 9/10
  tests_executed_in_this_audit: none
```
Stage 2 application-orchestration pass complete, with deeper stage-specific checks expressly carried forward, not assumed passed. Resume stage 3 batch 1. No production code edits, builds, tests or CI triggered. Source evidence remains pinned.
