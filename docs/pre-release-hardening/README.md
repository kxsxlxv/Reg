# Pre-release hardening — scope and first change

Research/portfolio project, not certification. Baseline: `41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f`.
Historical audit: [audit/pre-release-review](https://github.com/kxsxlxv/Reg/tree/0287493674987ae141b3874e30606223adf32d53/docs/pre-release-audit).

## Owner's scope decision (2026-12-08)

Legacy compatibility (including CVM1) is not an acceptance requirement for this pre-release.
The owner explicitly authorizes complete removal of obsolete legacy implementations,
not merely exclusion of their compatibility tests from acceptance. This is a scope decision,
not a claim that removal has already been performed. The historical audit remains intact.
No source, fixtures or existing recordings are removed by this documentation change.
Other legacy-only findings may be excluded once their scope is established; mixed findings
must not be discarded wholesale. Existing user data is not covered by the source-removal authorization.

- REG-034, REG-035: legacy-only CVM1 configuration test; excluded from the current acceptance criteria.
  This does not make the historical observations false or the old test safe to execute.
- REG-002 and REG-039: mixed historical observations; the legacy portions are not acceptance criteria.
  Nonlegacy portions remain open, outside this first change.
- No blanket closing of replay or recording observations merely because the historical report mentions legacy.
- No claim that regulatory certification, full review or platform acceptance has taken place.

The [triage table](triage.csv) preserves the original 53 IDs and priorities. It is a scope/status
overlay, not a new severity assessment. Items outside the current general software-quality work
remain open in the historical record.

## H01 — REG-050: truthful final write status for the local selection state

The file holding the last selected profile name is not the profile itself. The prior code
checked stream opening but did not check whether the buffered output was successfully closed.
The change explicitly closes the stream and checks its resulting state, using the existing error
message. Successful writes have the same format. No profile schema, settings interpretation,
network behavior, or application control logic is changed.

**Status: PARTIAL — write error detection implemented.** The existing truncating write is not made
failure-atomic by this change, and caller behavior has not been validated on the running application.
Therefore this is not closure of the broader persistence issue.

### Evidence

Independent C++17 stream probe on disposable data, built with warnings as errors and NDEBUG.
The probe exercised only ordinary standard-library stream operations, not Reg.

| Case | Result |
|---|---|
| Write/read back of an ordinary text file | PASS |
| Opening a file in a missing directory | PASS: error surfaced |
| Control: buffered write to Linux /dev/full | PASS: open and insertion succeeded, close failed |
| Checked write to Linux /dev/full | PASS: final failure surfaced |

Actual application compilation, GUI, Windows, target runner, CI and end-to-end tests: NOT RUN.
No release published. No default or audit branch changes.

The independent [stream probe](stream_probe.cpp) is supplied as an audit fixture, not a
project build target. The Linux test requires a newly created disposable directory and
the standard /dev/full device. It does not exercise project components.
