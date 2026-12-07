# Stage 5 — general parser and defensive input boundary checkpoint

Baseline: `41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f`. Status: **PARTIAL — general software checkpoint complete; application-specific wire/identity and integration contracts not signed off**. No source edits, build, CI, runtime/fuzz tests. Cached source verification: 138 blobs matched pinned manifest.

## Results
- REG-026 P2: noexcept mismatch in JSON accessor; conditional terminate.
- REG-027 P3: enum accessor bounds contract.
- REG-028 P3: Winsock startup error status reporting.
- REG-029 P3: generic UDP input completeness/length interface.
Stable evidence, limitations and generic requirements in findings.md. No new P0/P1.

## Boundary evidence

| Component | Evidence reviewed | Status |
|---|---|---|
| Generic UDP receive/send wrappers | Native handle cleanup on explicit errors, noncopyable owners, error and length handling | REG-028/029; static |
| JSON parser helper | Depth/node/member limits, duplicate key rejection, UTF-8 checks, numeric conversion requires finite result | REG-026; partial |
| H.264 ancillary byte parser | Overall size bound, remaining-length checks before subspan, catches parsing exceptions | REG-027; partial |
| Legacy metadata envelope | Minimum length and header/declared length/CRC checks before allocation | Partial; no compatibility or deployed-use certification |
| Native VTR/VTF, frame identity, integration/producer semantics | Not certified in this checkpoint | UNVERIFIED |

These observations are not a protocol compatibility sign-off, security certification, or assertion that every malformed input is rejected. No application-specific timing, perception, tracking, display or transport improvements are proposed.

## Existing test source evidence
- tests/h264_au_sei_tests.cpp: contains truncated input, malformed length and overall size-limit checks, plus normal framing cases. No sentinel accessor check found. CMake registration at 441–450.
- tests/metadata_sender_tests.cpp: existing source includes encoder API comparison and local datagram test (symbol-level review only); registration at 493–506.
Neither test was executed. No proof of actual input capture or run results. Full original protocol compatibility and cross-component identity review remains open.

## API references
Microsoft Learn: [WSAStartup](https://learn.microsoft.com/en-us/windows/win32/api/winsock/nf-winsock-wsastartup), [recv](https://learn.microsoft.com/en-us/windows/win32/api/winsock/nf-winsock-recv). Linux [recv(2)](https://man7.org/linux/man-pages/man2/recv.2.html). These describe generic OS contracts, not measured Reg behavior.

## Coverage and handoff
70 REVIEWED, 72 PARTIAL, 180 UNREAD, 4 EXCLUDED gitlinks, 0 BLOCKED. 29 findings: P0 0, P1 3, P2 18, P3 8.
Preserve PARTIAL/UNREAD status in coverage.csv. Stage 4 remains PARTIAL. Stage 5 general defensive review checkpoint complete; full original stage 5 remains PARTIAL. Next checkpoint: stage 6 general UI/configuration file integrity and privacy only; no application-specific visualization or operational improvement.
