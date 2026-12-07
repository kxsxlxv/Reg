# Stage 9 — build and release provenance checkpoint

Baseline: `41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f`. Status: **PARTIAL — generic build provenance, user-data safety and release trust checkpoint complete.** No production edits, new builds, tests or CI. Cached source blobs verified against inventory (177 files).

## New findings
- REG-041 P2: destructive output directory handling in packager.
- REG-042 P2: release immutability claim contradicted by asset replacement.
- REG-043 P2: hosted cache metadata does not establish exact dependency provenance.
- REG-044 P3: broad workflow write permission.
- REG-045 P3: font content identity unverified despite pinned URL.
- REG-046 P2: portable package success does not establish dependency closure.

## Independently retrieved historical CI evidence
Observed on 08 Dec 2026 (user local date). GitHub API exact head SHA filter returned one historical run: [47846493563](https://github.com/kxsxlxv/Reg/actions/runs/47846493563), completed/success. Job [146723533035](https://github.com/kxsxlxv/Reg/actions/runs/47846493563/job/146723533035), success. Build/test, packager-test and artifact-upload steps marked successful. Job logs retrieved: CTest reports 58/58, packager reports six tests. No new workflow dispatched.

Downloaded evidence artifact [16071024082](https://github.com/kxsxlxv/Reg/actions/runs/47846493563/artifacts/16071024082) using GitHub artifact access and inspected only revision/JUnit summary. Artifact listed as reg-local-ci-evidence, 958994 bytes, expiry 2026-12-10T14:46:51Z. ZIP SHA-256: `7704e987e17ad2807eef1e8e821e5c04d963c0957a0b54445e36373add3bf05c`. revision.txt exactly matches baseline. ctest.xml SHA-256: `5408848923199065c0b4ab19b554ca2da9fcd7bfa943ad6a37aec73804c4f163`. XML root testsuite reports tests=58, failures=0, disabled=0, skipped=0; 58 testcase elements, zero failure/skipped elements. cvm1_style_hot_reload is listed as run, no failure/skipped. No compile commands in ZIP; REG-034 assertion activation remains unverified. No raw logs, ZIP, screenshot or metric contents copied into this branch.

This is historical test evidence, not independently executed tests. No real stand acceptance or operational correctness inferred. The artifact does not contain a release ZIP. Exact dev tag release lookup returned HTTP 404 at review time; no proof of a published release for audited SHA. Self-hosted workflow intentionally omits release publication ([docs/SELF_HOSTED_CI.md:3–6](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/docs/SELF_HOSTED_CI.md#L3-L6)). Linux is opt-in ([.github/workflows/linux-build.yml:16–22](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/.github/workflows/linux-build.yml#L16-L22)); no Linux build is established for this SHA. No current hardware/performance claims.

## Update and privacy boundaries
- HTTPS with downgrade disallowance, official repository asset URL prefix, bounded API response and individual file size/hash checks: [src/launcher/UpdateManager.cpp:88–130](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/src/launcher/UpdateManager.cpp#L88-L130), [src/launcher/UpdateManager.cpp:174–197](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/src/launcher/UpdateManager.cpp#L174-L197), [src/launcher/UpdateManager.cpp:316–349](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/src/launcher/UpdateManager.cpp#L316-L349), [src/launcher/UpdateManager.cpp:418–424](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/src/launcher/UpdateManager.cpp#L418-L424). This is repository-trust verification, not independent signing. Documentation explicitly acknowledges unsigned builds.
- Packager excludes user settings and ordinary logs from its intended asset list; synthetic test checks config exclusion ([scripts/windows/test_package_update.py:35–55](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/scripts/windows/test_package_update.py#L35-L55)). REG-041 is a distinct local output ownership problem.
- Updater implementation checks staged files, backs up originals, attempts best-effort rollback; [src/launcher/updater_main.cpp:115–172](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/src/launcher/updater_main.cpp#L115-L172). Rollback exceptions are swallowed and restart comment assumes old version is available; no verified rollback or power-loss atomicity claim. Existing self-test checks only successful replacement and backup ([src/launcher/updater_main.cpp:174–202](https://github.com/kxsxlxv/Reg/blob/41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f/src/launcher/updater_main.cpp#L174-L202)). No fault tests run in this audit.
- GitHub token values, local secrets, branch protection and runner host configuration were not inspected. Source scope does not certify effective access. No download/run of release executables.

## Coverage and handoff
82 REVIEWED, 93 PARTIAL, 147 UNREAD, 4 EXCLUDED gitlinks, 0 BLOCKED. 46 findings: P0 0, P1 3, P2 30, P3 13.
Stages 4–9 remain PARTIAL. Stage 10: final evidence reconciliation, severity/coverage accounting and limited pre-release verdict; no operational remediation or sign-off for unreviewed areas.
