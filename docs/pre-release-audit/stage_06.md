# Stage 6 — generic UI/configuration integrity checkpoint

Baseline: `41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f`. Status: **PARTIAL — general local settings, resource and test evidence checkpoint complete.** No production edits, build, runtime tests or CI. Cached source files verified against manifest (150 files).

## Findings
REG-030 P2: old preferences file can be lost on failed replacement.
REG-031 P2: failed save recorded as completed.
REG-032 P2: failed load leaves partially applied preferences.
REG-033 P3: partial UI context initialization ownership.
REG-034 P2: CI-mode assertion checks potentially compiled out.
REG-035 P3: existing workspace configuration mutation by test.
References, limitations and generic validation requirements in findings.md.

## Local file and UI boundary evidence

| Component | Observed general behavior | Status |
|---|---|---|
| User preference JSON | User preference path, direct field application, debounce and temporary-file rename | REG-030/031/032 |
| Optional local chart configuration | Builds a temporary settings object, assigns after parsing, logs errors | Static code evidence, not a visual sign-off |
| Local TOML editor save | Checks stream close, reads temporary back, checks expected hash, backs up prior file | Static file-integrity evidence; no complete compatibility/concurrency sign-off |
| ImGui theme and telemetry contexts | Explicit missing-font errors; partial context ownership before rollback | REG-033 |
| Remote UI settings | Embedded configuration intentionally does not use upstream disk persistence; inspected renderer disables ImGui ini/log files | Limited static privacy evidence, no network/security certification |
| Configuration tests | Existing positive save/backup and malformed-file cases in test source; one assert-based test and mutable fixture | REG-034/035 |

No claims about authentication, third-party network implementation, visual accuracy, application-specific UI workflows, tracking, runtime behavior or display performance. Submodule implementation and operational visualization contracts not reviewed in this checkpoint. Configuration file read/write tests have not been executed.

## Test evidence
CMake registers cvm1_style_hot_reload (755–774) and vtr_catalog (738–752). The latter has explicit require checks and tests successful backup + stale draft refusal (test source 106–131). Scope is source evidence only. The former uses assert; standard RelWithDebInfo NDEBUG would disable checks; exact historical compile flags and CTest XML not retrieved. The self-hosted script's pinned build type is RelWithDebInfo (41); verification deferred to stage 9/10.

## Coverage and handoff
74 REVIEWED, 77 PARTIAL, 171 UNREAD, 4 EXCLUDED gitlinks, 0 BLOCKED. 35 findings: P0 0, P1 3, P2 22, P3 10.
Original stages 4–6 remain PARTIAL. Next checkpoint stage 7: general diagnostic output data integrity and truthful error reporting; no application-specific perception, tracking or performance optimization. No final pre-release verdict yet.
