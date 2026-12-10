# Pre-release hardening — scope and first change

Research/portfolio project, not certification. Baseline: `41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f`.
Historical audit: [audit/pre-release-review](https://github.com/kxsxlxv/Reg/tree/0287493674987ae141b3874e30606223adf32d53/docs/pre-release-audit).

## Current change status (H17)

| Historical ID | Implemented scope | Remaining verification or limitation |
|---|---|---|
| REG-001 | Widened retention check; saturating reconnect backoff | CLI/boundary tests pass; Windows integration open |
| REG-003 | Cleanup/shutdown wait predicates synchronized | Standalone threaded stress passed; RTSP/Vulkan integration open |
| REG-004 | Optional receiver faults isolated from RGB/recording; explicit degradation | Integrated Windows/RTSP/MKV fault injection open |
| REG-005 | Metadata worker construction failure contained | Actual thread-resource failure integration open |
| REG-007 | Idle profile selection state consistency | Startup recovery and GUI not verified |
| REG-010 | RAII guards for FFmpeg packet, codec parameters, frame and device refs during construction | Allocation/network/device fault injection open |
| REG-011 | Immutable AU publication; frame-local bbox/IMU validation | Worker/PTS/frame regression added; live target verification open |
| REG-012 | Optional live recorder startup failure isolated; mandatory benchmark preserved | Windows runtime fault injection open |
| REG-013 | Checked async CSV header/batches/close; failure latch and discarded-row report | Portable stream fault tests pass; live disk injection open |
| REG-014 | Terminal stop checked before Vulkan retries and during recovery backoff | Isolated SIGTERM cancellation test passes; real repeated device loss open |
| REG-016 | Independent optional output startup transactions and constructor cleanup | Portable rollback/status tests pass; GPU failure injection open |
| REG-017 | POSIX listener poll supports high-numbered descriptors | Real Linux high-descriptor listener regression passes |
| REG-015 | Observer-independent benchmark checks and final exit status | Pure health tests pass; integrated benchmark acceptance open |
| REG-040 | Failed MKV trailer/close excluded from completion and retention | Actual disk failure injection open |
| REG-023 | Checked BMP finalization and staged local replacement | Isolated Linux writer tests passed; Windows/application integration open |
| REG-047 | Exclusive test fixture directories | Project integration not verified |
| REG-050 | Checked local selection-file replacement | Application and Windows not verified |
| REG-051 | Optional manifest redaction | Not an acceptance criterion |
| REG-052 | No-replace publication on profile creation | Application and Windows not verified |
| REG-053 | Branch README links to review records | Public default branch unchanged |
| REG-034, REG-035 | Legacy-only acceptance excluded | Legacy implementation remains in source |
| REG-018, REG-048 | Deferred | Owner does not require confidentiality hardening |
| REG-041 | Packaging requires a newly created destination; no recursive removal | Offline packager tests pass; hosted Windows publication unverified |
| REG-042 | Corrected release-provenance documentation | Existing tag asset replacement remains; release policy open |
| REG-036 | Fresh-directory staged fixture export; earlier artifacts preserved | Offline Python failure injection passes |
| REG-037 | Bounded manifest and JSONL reads before parsing | Offline Python byte-budget tests pass |

The numbered entries below preserve the change history. The [triage table](triage.csv) is
a scope overlay of the 53 historical findings, not a claim of full application review.
Run the [independent Linux checks](run_local_checks.sh) for the narrow verified scope.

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

## H02 — REG-050: preserve the previous local selection file

H02 supersedes the partial source fix in H01, but its original evidence stays historical.
The local selection text is staged in an exclusively created temporary directory on the
same filesystem, explicitly closed and checked, then renamed over the old file. On failure,
there is no remove-and-retry of the destination. Cleanup only removes the owned staging
file and directory, never recursively. POSIX staging and file permissions are restricted.
Only the last-selected name is affected; no changes to the profile contents or interpretation.

Independent Linux probe includes the actual standard-library-only helper with C++17,
NDEBUG, warnings as errors and pthread support. Results:

| Case | Result |
|---|---|
| New file and normal replacement | PASS |
| Failed rename onto nonempty directory; sentinel intact | PASS |
| Controlled write failure (RLIMIT_FSIZE); previous contents intact | PASS |
| 50 concurrent replacements on two threads; final contents intact | PASS |
| Staging cleanup after each case | PASS |

[Probe source](local_text_file_probe.cpp). The probe is not part of the application build.
Linux-only evidence. No guarantee of power-loss durability, Windows replacement behavior,
or security against concurrent hostile mutation of the parent directory. Application build,
GUI, caller behavior, Windows, CI and runner: NOT RUN. REG-050 implementation addressed for
local text replacement; integration verification remains open. No protocol, recorder,
replay, or legacy implementation changed.

## H03 — REG-051: URL confidentiality in the local manifest

The display-only redaction helper now masks the entire userinfo, query and fragment, including unknown parameter names. Empty inputs remain empty; some clearly malformed strings are suppressed. Host and path remain visible; secrets embedded there are not covered. This helper does not parse connection settings or alter the original URL. The local manifest still calls the same public redaction wrapper. The launcher documentation now describes the actual scope rather than broadly promising authentication redaction.

Independent C++17 probe of the actual helper: 26 exact string cases and 1,000 generated query/fragment cases passed under NDEBUG. AddressSanitizer and UndefinedBehaviorSanitizer also passed with leak detection disabled (LeakSanitizer could not start under the execution environment). No actual credentials, network requests, or application execution. [Probe](url_redaction_probe.cpp).

REG-051: implementation addressed as scoped; actual manifest generation and Windows not tested. REG-018 (raw child logs) is separate and remains open. No legacy implementation, protocol, recorder, replay, or connection behavior changed. Build, CI and runner NOT RUN.

## H04 — REG-052: prevent ordinary UI profile-name collisions

Owner clarification: confidentiality hardening is not a pre-release requirement for this
local research project. REG-018 and REG-048 remain recorded but deferred; H03 is retained
without making it an acceptance condition. Do not spend this pass expanding privacy work.

The Create action now checks that the requested profile path does not already exist before
committing edited fields or calling the ordinary save routine. The check treats dangling
symlinks and directories as occupied and rejects them too; the existing UI exception handler
reports the collision. The ordinary Save action is unchanged. No profile schema or setting
interpretation changed.

Independent C++17 probe of the exact filesystem predicate, on disposable paths: absent path,
absent parent, occupied file, occupied directory and dangling symlink all behaved as expected.
The existing file contents and symlink were preserved. [Probe](profile_name_collision_probe.cpp).

REG-052: PARTIAL — ordinary single-instance UI collision guard implemented. A separate
check followed by a write is not an atomic no-replace operation under concurrent writers;
the full application, GUI and Windows have not been tested. No target CI or runner run.
No legacy implementation was removed in this change.

## H05 — REG-047: independent temporary directories for test fixtures

The three historical tests named in REG-047 previously used fixed temporary names.
Their fixture setup now uses a shared standard-library-only RAII directory owner: a
random candidate becomes owned only after successful exclusive directory creation.
Existing candidates are not removed or reused. Cleanup targets only the directory
acquired by the current fixture, on normal return and ordinary exception unwinding.
The profile fixture also checks the result of the environment redirection before
writing any settings. No application implementation or test semantics changed.

Independent Linux probe of the exact new helper, C++17 with NDEBUG and warnings as errors:
ordinary nested cleanup, exception cleanup, failed acquisition on a non-directory parent,
200 parallel acquisitions per run, existing fixed-path sentinel untouched. Four earlier
runs of the parallel/cleanup checks and one final expanded run all passed (1,000 acquisitions
in total). [Probe](temp_dir_probe.cpp). The helper is not a hardened sandbox against
hostile concurrent mutation of the temp parent; abrupt process termination can leave a
uniquely named fixture directory. No reuse or cleanup of old directories is attempted.

REG-047: fixture isolation implemented; actual project tests and Windows integration
remain unverified. No project build, CI, runner, or operational checks performed.

## H06 — grouped local profile data-integrity work

Owner requested grouped changes rather than one small fix per turn. Scope remains local
user-file integrity and truthful documentation; confidentiality work is deferred.

### REG-052 — no-overwrite publication

H04's UI path check remains for a friendly collision message. In addition, the Create action
now explicitly requests CreateNew instead of the ordinary replacing Save action. The existing
profile schema, validation and JSON formatting are unchanged. The new local file helper writes
a fully checked temporary file on the same filesystem and publishes it using a no-replace hard
link. If the destination already exists or links are unsupported, it fails without a replacing
fallback. Ordinary Save retains its original behavior. A hard-link-capable filesystem is required
for this new path; no claim of Windows validation or crash durability. The implementation uses
only ordinary filesystem operations on local user files.

### REG-007 — avoid changing the active profile name on failed load

The selection handler now loads the candidate and persists the new selection name before
changing active in-memory state. The old name, profile and input buffers remain unchanged if
loading or selection-state writing fails. A compile-time assertion guards the nonthrowing move
assignment of the profile at commit. This addresses the erroneous name/content pairing in the
idle UI; startup recovery from an invalid profile is not implemented. GUI behavior NOT RUN.

### Evidence

- Exact standalone new-file helper: create, collision with a file/directory/dangling symlink,
  controlled create/replace write failure, old content retained, cleanup, explicit replacement.
- 40 rounds of eight competing writers under optimized NDEBUG build; exactly one published
  file per name, all contents verified and no staging residue. Repeated under ASan/UBSan,
  leak detection disabled: 80 total rounds / 640 competing attempts across both runs.
- H02 previous replacement probe recompiled against the new helper and passed, including 50
  concurrent replacements, failure preservation and staging cleanup.
- Compile-only C++17 public header probe confirms no-throw state publication type and updated
  save interface. This is not a full application build or GUI test.

[File probe](profile_file_probe.cpp), [compile-only probe](api_shape_probe.cpp).
REG-052: new-file publication implementation addressed; application integration unverified.
REG-007: partial, idle UI name/content consistency only; startup and GUI verification open.
REG-053: a link to this status is added to the branch README; public default branch still open.
Application build, platform runner and end-to-end testing NOT RUN. No protocol, legacy,
recorder, replay or processing behavior changed.

## H07 — consolidate local JSON file staging and regressions

H06 added no-replace publication for Create. H07 also removes the fixed-name temporary file
from the ordinary local JSON writer: both profile Save and local manifest serialization now
use the shared staging helper with a checked explicit close. JSON formatting and validation
are unchanged; the existing Windows MoveFileExW replacement flags are retained in the JSON
writer, and POSIX uses rename. The old destination is never deliberately removed on error.
This is a user-file integrity change, not renewed confidentiality work. No new issue ID or
severity change is claimed; REG-050/052 still have integration verification outstanding.

New probe of the exact shared staging helper: binary bytes (including CRLF and embedded NUL),
callback after complete staging, injected publication failure, controlled write failure before
publication, unchanged pre-existing fixed .tmp file, concurrent replacement and reader checks.
Three runs (normal, aggregate regression and ASan/UBSan with leak detection disabled): 720
replacements and 3,257 observed complete reads, all passed. These counts are observations of
local disposable files, not project tests or performance metrics.

A single reproducible [Linux-only command](run_local_checks.sh) runs seven independent probes
and one compile-only check, without building or running Reg:

```sh
bash docs/pre-release-hardening/run_local_checks.sh
```

The complete set passed with GCC 14.2.0, C++17, NDEBUG and warnings as errors. It uses a fresh
temporary directory; set TMPDIR to an existing writable directory if system temporary storage
is unavailable. Ten unchanged input files were SHA-matched against the published parent before
running the locally assembled verification tree. All temporary outputs were removed on exit.

Actual JSON writer integration, Windows and application CI remain NOT RUN. No change to network,
legacy protocol implementation, replay, recording, or processing behavior. Existing legacy and
privacy deferrals remain unchanged.

## H08 — REG-023: checked completion of generic BMP output

The standalone BMP encoder previously checked writes but did not check final stream close.
It now explicitly closes and checks that result before returning success. Header/pixel layout,
input contracts and capture behavior are not changed. Direct truncating output remains; this
is not an atomic replacement or a guarantee of persistence through power loss.

The existing generic 2x2 BMP test uses the exclusive test fixture directory helper instead of
an unowned timestamp path. Its format and byte assertions are unchanged. The new
[completion probe](bmp_completion_probe.cpp) compiles only the actual standalone BMP writer
with synthetic single-pixel arrays; it does not use any rendered, recorded or live data.

Negative control: the SHA-matched parent writer returned success on /dev/full, causing the
new probe to fail (exit 1). After the patch, both input orders reported the device failure,
a controlled regular-file write failure and opening a directory were rejected, and both
normal files had the expected size. The existing generic BMP test passed as well.

The aggregate Linux script now runs these two isolated BMP checks with C++20 as well as
the earlier seven C++17 probes and compile-only check. All ten checks passed in the locally
assembled tree. The completion probe also passed ASan/UBSan with leak detection disabled.
No full application, live capture,
GUI, Windows, CI or runner exercise. REG-023's completion portion is implemented and
verified in isolation; incomplete output after a failed direct write remains possible.

## H09 — REG-023: preserve local BMP output on a failed write

H08 checked completion but retained direct truncating output. The generic BMP writer now
stages output in an exclusively acquired same-parent directory, explicitly closes/checks
its stream and then replaces an ordinary destination via rename. It rejects directory,
symlink and device destinations. The encoder's valid-input file layout is unchanged.
The common staging owner is shared by the existing local text helper; that helper's
publication behavior and caller interface remain unchanged. No old output is removed as
an error fallback. This is not a power-loss or metadata preservation guarantee, nor a
sandbox against hostile mutation of the parent directory.

The expanded completion probe uses only synthetic single-pixel arrays. Negative control:
the SHA-matched H08 parent failed because the injected regular-file write failure left a
partial new file. H09 passed: failed create leaves no destination, failed replacement
preserves the prior bytes, device/directory/symlink targets are rejected without mutation,
ordinary create and replace succeed (including a missing parent directory), and staging
cleanup succeeds. This supersedes H08's direct-output limitation for these local tests.

The historical H08 probe and its original result remain in commit dd654864c6eb2c4870c048c15d4e1344e1a6debe.
REG-023 implementation addressed in this isolated writer; Windows and application capture
integration remain unverified. No actual application capture, build, runner or CI performed.

### Additional generic input-size observation (H09-INPUT-BOUND)

The standalone encoder multiplied row bytes and height before enforcing the 32-bit file
size bound. With invalid dimensions the intermediate unsigned product could wrap.
The bound is now checked by division before multiplication, so oversized dimensions are
rejected before output creation or buffer access. The old extreme-input case was not run
(to avoid excessive allocation); the patched standalone probe verifies three oversized
pairs and an ordinary mismatched buffer. Existing small valid-file byte checks still pass.
This is a supplemental implementation observation, not a renumbering of the historical 53 IDs.

The final assembled-tree regression suite passed all ten isolated checks; the expanded BMP
probe also passed ASan/UBSan with leak detection disabled. No new application test is claimed.

## H10 — published checkpoint (2026-12-10, not a release)

Reviewed the published H09 snapshot `62111ac024e94ea9c7ea288d58cbbaa5d0d702fc` against baseline
`41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f` using complete, non-truncated Git trees.
The changes comprise 8 source files, 5 test files, and 14 documentation/probe files
(27 added or modified paths, zero deletions). All 18 inputs to the independent Linux
verification script were checked byte-for-byte using their published Git blob SHA.
The complete script passed: seven independent probes, one compile-only check, and two
isolated BMP tests. These results belong to the exact H09 implementation bytes, not a
full build or integrated application test.

| Historical finding status | Count |
|---|---:|
| Scoped implementation addressed; integration verification open | 5 |
| Partial implementation or documentation | 2 |
| Open, not addressed | 40 |
| Mixed legacy/nonlegacy; remaining portions open | 2 |
| Legacy-only, excluded from acceptance | 2 |
| Privacy deferred by owner | 2 |
| Total | 53 |

**Not a release candidate.** Legacy implementation has not been removed. The standalone
scope does not establish operational correctness, complete application buildability,
Windows compatibility, runner success, or recording/replay acceptance. No source changes
in H10; the historical audit branch remains unchanged. This checkpoint ends the general
software-quality pass; it is not the promised fully corrected, legacy-free version.

## Diagnostic follow-up (2026-12-10) — integrity of reported socket error codes

Owner provided an actual termination log containing `fatal: recv(UDP) failed with WSA error 997`.
The log shows a handled fatal error, but does not establish the original failing call's code
or the relation to preceding decoder warnings. The receive error branch previously captured
the operating-system error, then the formatter retrieved it again. The diagnostic change
passes the first captured value to the formatter; the generic formatter also captures its
own code before formatting. The existing timeout/fatal decisions and data handling are
unchanged. No explanation of the actual termination cause is claimed.

An isolated C++17 extraction of the formatter passed two checks using ordinary errno and a
mock Windows error provider whose value changes after the first read. This is not a Windows
socket test or an application run. REG-004 remains OPEN; no application build or runner test.

## H11 — REG-004 / REG-005: isolate an optional receiver failure (2026-12-10)

VTR socket setup, worker creation and receive/processing exceptions now latch
the optional receiver as failed for the process session. There is no automatic
retry; restart Reg after resolving the underlying failure. Neither the global
stop/join path nor final exception propagation is triggered by that fault.
At the next render iteration current VTR store, pending exact-sync/overlay
state and current targets are cleared; new overlay buffering is stopped.
The receiver object remains alive until the normal shutdown so there are no
dangling store references. A valid frame already in-flight before the fault
may complete; no invalid or incompatible metadata fallback is introduced.
RTSP, RGB, independent compressed recording and the existing GT capture
policy remain separate. Catalogue loading/parsing remains fail-closed.
The wider REG-005 exceptional-startup paths are not claimed verified.

**Observability impact:** one process-session failure latch, operator error
message (stderr and Telemetry), failed CV indicator in the UI and additive
`cvReceiverFailed` status in the existing diagnostics snapshot; no-signal
and a receiver fault are distinct. CV age is unavailable on fault; historical
counts and previously recorded metadata are retained, but CV coverage is
incomplete. No new instrumentation of independent RGB/recorder paths: their
existing counters are the authority. See DIAGNOSTICS_API_SPEC, agent guide
and OpenAPI. No changes to the protocol, algorithms or frame-key validation.

**Evidence:** compiled and ran the actual optional-receiver helper with
UdpSocket on Linux (real loopback bind conflict, normal timeout, worker
exception injection, reporting failure, latch/reset behavior). Existing
diagnostic adapter and codec tests with added fault/status cases passed in
standalone Linux builds. Actual OS hard recv error injection, Windows target,
Vulkan/RTSP and simultaneous MKV progression require integrated verification.
No claim of a lossless capture or completed pre-release acceptance.

## H12 — REG-003 and REG-001 (2026-12-10)

- REG-003: one DecoderCleanupGate owns both the request/acknowledgment
  exchange and stop predicate. The two predicate writers hold the same
  mutex as the condition-variable wait, then notify. All existing stop
  writers use this gate; rendering still retires resources before ACK
  and no Vulkan work is performed under its mutex. Actual RTSP recovery
  and shutdown with Vulkan resources require integration verification.
- REG-001: validate seconds-to-milliseconds in int64_t (Launcher already
  uses widened arithmetic); saturate reconnect delay before doubling can
  overflow. Defaults and ordinary schedules are unchanged.

**Observability impact:** RTSP/decoder lifecycle and CLI validation do not
introduce new externally visible states or configuration. Existing reconnect,
session counters and watchdog logs describe the same transitions, now without
the lost-wake or overflow paths. No new counters, API contract or exporter
changes are required; actual recovery must be established by the existing
progress counters rather than by a successful wait alone.

**Evidence:** standalone Linux build of the actual gate passed early ACK,
1,000 repeated threaded ACKs and 100 stop/wait overlaps, including early
stop; the real CLI test passed with UBSan, warnings-as-errors and boundary
values near INT_MAX. Windows and live-stream acceptance not established.

### CI fixture safety follow-up (REG-034 / REG-035)

Although CVM1 compatibility remains excluded from acceptance, the full
self-hosted CTest suite includes its historical style-config test. To avoid
touching a real config in the persistent build directory, the test now uses
an exclusively owned temporary directory with scoped working-directory
restoration. Checks no longer depend on assert/NDEBUG. This is test safety,
not a restoration of legacy compatibility as a product requirement.
Modified test translation unit compiled under NDEBUG with warnings as errors; target execution is pending CI.

Windows build of `37f320e195f4ef205e87d9afbc098419f86b83a0` succeeded:
[trusted CI run](https://github.com/kxsxlxv/Reg/actions/runs/48597726683).
59/60 CTests passed including the new optional-receiver and cleanup-gate
regressions, CLI, diagnostic adapter/codec/runtime, and existing RTSP integration.
The now-active historical style-config check failed after the first timed reload.
The fixture explicitly advances the isolated file's mtime before each reload
and reports the exact assertion on failure; no runtime behavior modified.
[Headless diagnostics](https://github.com/kxsxlxv/Reg/actions/runs/48597726511)
passed on that same commit. New CI run required for the updated fixture.

## H13 — REG-011, REG-010 and REG-040 (2026-12-10)

- REG-011: publish AU metadata as an actually const allocation, carry const
  ownership through the exact-PTS store, and never write map metadata after
  publication. Frame size-dependent bbox/IMU rejection is local to VideoFrame;
  valid metadata and both compressed maps remain shared without copying.
  The existing atomic decoded-map result slot remains the sole worker output.
- REG-010: protect cloned AVFrame, AVPacket, AVCodecParameters and the
  AVBufferRef handles acquired by RTSP and Vulkan device constructors until
  ownership is safely transferred. No software decode or pixel copies.
- REG-040: after releasing the muxer, report failed trailer or close before
  registering a completed segment or enforcing retention. Leave the incomplete
  file on disk for recovery; do not delete previously completed recordings on
  this failure path.

**Observability impact:** no schema, frame-identity, protocol or algorithm
changes. Existing frame-local GT validity and map-worker status retain their
meaning. A failed MKV finalization no longer increments segmentsCompleted or
triggers retention; the existing recorder failure path still reports the error.
The failure may leave an incomplete file; it is not counted as a valid segment.

**Evidence:** a regression exercises exact PTS ownership, concurrent immutable
reads, the real map worker, valid and size-mismatched synthetic FFmpeg frame
references, and release of cloned references. Ordinary recorder tests exercise
the normal completion path. Windows CI and target fault injection are required;
no claim of live acceptance or of actual disk/network/allocation failure testing.

## H14 — REG-012, REG-013 and REG-015 (2026-12-10)

- REG-012: catch optional live recorder construction failures without aborting
  Raw; keep benchmark startup fail-closed. Existing recorder failure counter and
  local operator event distinguish startup failure from no packets.
- REG-013: asynchronous CSV writer checks header, each row and batch flush; on
  failure disables enqueue, reports unconfirmed/discarded rows and joins safely.
  The owning logger checks final flush and close. CSV format and producer
  pipeline counters are unchanged.
- REG-015: benchmark health checks are scheduled regardless of Telemetry/API;
  after both recorder workers stop, validate failure counters and accepted/written
  counts against local demux count. Empty capture or failed finalization yields
  a nonzero exit status (3); existing other error codes retained. RGAU1 checks
  manifest close. PASS is local capture evidence only.

**Observability impact:** existing recorder failure total includes startup fault
(1, process scope). Existing benchmark status now independent of optional
observer scheduling; final summary and exit code include final writer failures.
Local CSV failure warning distinguishes incomplete diagnostic evidence from
video loss. No new remote endpoint, schema, fields or exporter mapping.

**Evidence:** portable isolated recorder health and actual async CSV writer tests
pass, including header flush failure, row write failure, batch flush failure,
normal drain, live vs mandatory startup, missing/dropped packets and final
archive failure. Previous H13 Windows and headless workflows both succeeded.
Current target integration and live hardware/disk acceptance remain pending.

## H15 — REG-016, REG-014 and REG-017 (2026-12-10)

- REG-016: treat each optional display's SDL window, swapchain and renderers as
  a startup transaction. Local failure rolls back only that output in reverse
  dependency order. Do not feed a failed Overlay queue; Raw, CV reception,
  recorder and the other output remain independent. DeviceLostError is not
  downgraded: it reaches full GPU recovery. Close stale SDL events from rolled
  back windows cannot stop Raw. Constructor failure cleanup covers SDL window
  registration, native subclass tracking, swapchain images, command resources
  and ImGui backend/context initialization.
- REG-014: process signal sets a lock-free atomic stop flag. Outer retry loop
  checks it before startup, the watchdog backoff polls it at most every 50 ms
  (subject to normal scheduling), and no further startup is attempted after
  observing stop. This does not interrupt an already blocked Vulkan driver call.
- REG-017: POSIX listener uses poll with the existing 100 ms timeout instead
  of FD_SET indexing; Winsock single-socket select remains unchanged.

**Observability impact:** additive nullable video statuses
`overlayStartupFailed` and `telemetryStartupFailed`, source-owned runtime startup
outcome with snapshot freshness and runtime-session latch. Disabled/null, local
fault/true and successful startup/false are distinct; successful startup does
not assert current output progress. Operator error log identifies the affected
output; CV and recording counters retain their existing meanings. No new
watchdog state schema or HTTP transport metric: the existing stop, connection
and listener behavior remains authoritative. See diagnostics spec, agent guide
and OpenAPI. No changes to image or metadata processing algorithms.

**Evidence:** portable startup transaction tests inject each stage and a global
failure; real SDL/Vulkan fault injection still required. Real SIGTERM cancels
the otherwise five-second backoff in the isolated helper test. Actual HTTP
server test on Linux holds descriptors through FD_SETSIZE-1, sends a loopback
request to the high-descriptor listener, then verifies bounded shutdown.
Diagnostic adapter and codec tests pass with new status semantics. Previous
H14 Windows 62/62 CTest and headless workflows passed. Current Windows
integration pending; no claim of live hardware verification.


## H16 — REG-041 and REG-042 documentation (2026-12-10)

- REG-041: atomically claim a new output directory; reject existing paths (including previous bundles), never recursively delete. Export errors remain failures; partial output is left for inspection and retry requires a new path. Hosted CI already uses a fresh checkout and its existing `dist` invocation is unchanged.
- REG-042: correct the historical claim of immutable release assets. The hosted workflow still permits replacing assets on an existing tag; publication policy remains open. No workflow or updater protocol changes.

**Observability impact:** the offline packaging CLI returns nonzero and explains failure and retry semantics. A successful export still emits the existing manifest and ZIP; no runtime metric, wire format, API schema, video or recording behaviour changes.

**Evidence:** 13 Python packager tests pass on Linux, using isolated temporary directories, including normal package/manifest hashes, preservation of arbitrary files and old bundles, empty directory, regular file, symlink, actual CLI exit status and simulated copy failure. No Windows host, release, or deployment was used. Hosted Windows package integration remains unverified.


## H17 — local build review and REG-036 / REG-037 (2026-12-11)

- Local builds: V2 bounded file inventory, source/copy SHA-256 comparison, Launcher pre-start integrity verification, fail-closed invalid selection. Existing legacy updater remains available only through explicit bundled mode or a clean install with no local registry. See [local builds](../LOCAL_BUILDS.md).
- REG-036: synthetic fixture generation accepts only a fresh directory, stages all three files and publishes the completed set. On an injected write failure, old and unrelated files remain untouched. Existing golden fixtures are not rewritten.
- REG-037: manifests are read with a 4 MiB byte limit plus sentinel; JSONL lines with 4096 bytes plus sentinel, using bounded reads rather than allocating unbounded input before validation. Invalid event budgets and parser-depth failures are rejected.

**Observability impact:** fixture CLI preserves its error exit and bounded summary; no scenario semantics, golden artifacts, production data paths or runtime API metrics change. Launcher records the successful SHA-256 check in session build.json and reports integrity failures locally. The actual Windows UI and BCrypt path remain unverified.

**Evidence:** 11 publisher tests, portable C++ catalogue regressions and a real Python-to-C++ SHA-256 verification test including same-size corruption passed. All 25 Python synthetic-fixture tests pass, including golden byte identity, prior-generation preservation, injected write failure and oversized input. Windows runner was not used.
