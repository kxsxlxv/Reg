# Stage 8 — generic local archive integrity and privacy checkpoint

Baseline: `41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f`. Status: **PARTIAL — local file preservation and privacy checkpoint complete.** No production edits, builds, tests or CI. Cached source blobs verified against inventory (162 files).

## Findings
- REG-038 P2: advertised retention across restarts is not implemented by the inspected per-instance file accounting.
- REG-039 P2: existing local archive at a colliding generated path may be overwritten or removed.
- REG-040 P2: previously completed archives may be deleted despite failure of a new export.

See findings.md for conditional static evidence. No actual user data deleted.

## File and evidence boundaries
| Area | Observed source evidence | Interpretation |
|---|---|---|
| Launcher storage | [docs/LAUNCHER.md:38–39](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/docs/LAUNCHER.md#L38-L39), [src/launcher/main.cpp:312–314](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/src/launcher/main.cpp#L312-L314) | Shared directory and claimed cross-restart retention; REG-038 |
| MKV and legacy journal | REG-039/040; [src/recorder/MetadataJournal.cpp:344–356](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/src/recorder/MetadataJournal.cpp#L344-L356) | Existing-file ownership and final-output status must not be inferred from filenames alone |
| VTR journal | [src/recorder/VtrJournal.cpp:64–74](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/src/recorder/VtrJournal.cpp#L64-L74), [src/recorder/VtrJournal.cpp:83–96](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/src/recorder/VtrJournal.cpp#L83-L96) | Explicit final stream check and finalized extension; read-only input and exclusion of unfinished extension in inspected code |
| Archive reader | [src/recorder/GtAuJournal.cpp:226–241](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/src/recorder/GtAuJournal.cpp#L226-L241), [src/recorder/GtAuJournal.cpp:248–257](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/src/recorder/GtAuJournal.cpp#L248-L257) | Binary read-only open, basic header and payload-integrity checks; EOF alone is not an independent proof of full archive completeness |
| Legacy journal reader | [src/recorder/MetadataJournal.cpp:457–495](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/src/recorder/MetadataJournal.cpp#L457-L495), [src/recorder/MetadataJournal.cpp:510–545](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/src/recorder/MetadataJournal.cpp#L510-L545) | Read-only open and checks for malformed/truncated records; not proof of global completeness |

This is not an operational Replay, data association, timing, transport or performance review. No real recordings were accessed or modified.

## Existing test source (NOT RUN)
- [tests/blackbox_recorder_tests.cpp:312–330](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/tests/blackbox_recorder_tests.cpp#L312-L330) checks nonempty and readable MKV files in a temporary directory.
- [tests/vtr_journal_tests.cpp:25–37](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/tests/vtr_journal_tests.cpp#L25-L37) checks exclusion of unfinished files and rejection of a truncated completed fixture.
- [tests/gt_au_journal_tests.cpp:80–90](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/tests/gt_au_journal_tests.cpp#L80-L90) checks rejection of corrupt fixture bytes.

These assertions establish test intent only, not execution or real hardware acceptance. Owner explicitly reports that real Blackbox and Replay have not been practically tested. REG-012/015/018 and earlier file-integrity findings remain open; no new operational acceptance verdict.

## Coverage and handoff
76 REVIEWED, 86 PARTIAL, 160 UNREAD, 4 EXCLUDED gitlinks, 0 BLOCKED. 40 findings: P0 0, P1 3, P2 26, P3 11.
Stages 4–8 remain PARTIAL. Next stage 9: general build provenance, dependency trust, secrets/privacy, release/update packaging and CI evidence integrity only. Stage 10 final evidence reconciliation and coverage accounting.
