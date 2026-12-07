# Stage 7 — generic diagnostic artifact integrity checkpoint

Baseline: `41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f`. Status: **PARTIAL — offline artifact integrity and evidence interpretation checkpoint complete.** No production edits, build, runtime tests or CI. Cached source blobs verified against inventory (157 files).

## New findings
- REG-036 P2: incomplete offline multi-file export can damage previous artifacts.
- REG-037 P3: local verifier limits checked after reading input.

Detailed evidence and conditional consequences in findings.md; generic validation in VALIDATION_BACKLOG.md.

## Evidence boundaries

| Area | Source evidence | Interpretation |
|---|---|---|
| Offline fixture writer | [tools/diagnostic_scenarios/lab.py:301–308](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/tools/diagnostic_scenarios/lab.py#L301-L308) | Direct multi-file writes; REG-036 |
| Offline verification | [tools/diagnostic_scenarios/lab.py:358–362](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/tools/diagnostic_scenarios/lab.py#L358-L362), [tools/diagnostic_scenarios/lab.py:391–400](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/tools/diagnostic_scenarios/lab.py#L391-L400), [tools/diagnostic_scenarios/lab.py:432–435](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/tools/diagnostic_scenarios/lab.py#L432-L435) | Canonical encoding, count and digest checks exist; REG-037 |
| CLI | [tools/diagnostic_scenarios/__main__.py:25–38](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/tools/diagnostic_scenarios/__main__.py#L25-L38) | Caught fixture errors return nonzero; not proof of preservation |
| JSON codec | [src/diagnostics/api/codec/README.md:18–26](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/src/diagnostics/api/codec/README.md#L18-L26) | Documented request and response limits; validity of supplied data is outside codec contract |
| API evidence | [src/diagnostics/api/codec/DiagnosticJsonApi.cpp:295–306](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/src/diagnostics/api/codec/DiagnosticJsonApi.cpp#L295-L306), [src/diagnostics/api/codec/DiagnosticJsonApi.cpp:345–346](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/src/diagnostics/api/codec/DiagnosticJsonApi.cpp#L345-L346) | Observation timestamp and sequence are distinct from HTTP response; healthz explicitly means listener only |

A successful HTTP response is not itself evidence of a current observation or end-to-end system health. A generated synthetic fixture, even if verified, is not a real recording and cannot establish acceptance of Blackbox/Replay. No conclusions about operational metrics, perception, tracking, transport, timing accuracy, or real system performance are made here.

## Existing test source, not executed
[tools/diagnostic_scenarios/test_lab.py:197–218](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/tools/diagnostic_scenarios/test_lab.py#L197-L218) describes generation budget and CLI positive/negative cases. [tools/diagnostic_scenarios/test_lab.py:225–234](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/tools/diagnostic_scenarios/test_lab.py#L225-L234) describes byte identity for checked-in fixtures in temporary directories. These are source references, not run results; no failure-injection evidence for previous-file preservation or pre-read size limits established. Earlier REG-013/015/017/019/020 remain open and are not superseded by this checkpoint.

## Coverage and handoff
76 REVIEWED, 81 PARTIAL, 165 UNREAD, 4 EXCLUDED gitlinks, 0 BLOCKED. 37 findings: P0 0, P1 3, P2 23, P3 11.
Original stages 4–7 remain PARTIAL. Next stage 8: generic local recording artifact integrity, retention/privacy, read-only preservation and malformed file handling. No final pre-release verdict yet.
