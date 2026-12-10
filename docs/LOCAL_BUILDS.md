# Local build catalogue and Launcher version selection (Windows)

This is the daily-development alternative to downloading GitHub Releases. It is
implemented on the integration branch; physical Windows UI and runner acceptance
remain pending until the trusted runner is available again.

## Ownership and workflow

1. An authorized integrator advances the existing **test/self-hosted-reg-ci**
   trusted branch to the reviewed commit. The runner still only accepts pushes
   to that branch; no automatic building or execution of arbitrary PR branches.
2. CI checks out the exact commit, compiles in the persistent _reg-cache,
   runs CTest, deploys runtime DLLs and checks the Python packager/publisher.
3. The publisher copies only runtime executables, DLLs, shaders, fonts, factory
   config and CTest evidence into a temporary directory on the catalogue volume.
   Each file's source SHA-256 and size are checked against the copy. A completed copy is renamed into a new immutable-by-convention directory.
   Failed/incomplete publication does not replace existing entries.
4. Launcher scans the local catalogue and launches the chosen **copy**, not the
   mutable compiler cache. Another build can finish while Reg runs.
   The launcher does not request builds, checkout Git branches or move Git refs.

The default location is `%LOCALAPPDATA%/Reg/builds` for the runner account.
For a runner installed as a service under another account, configure
`REG_LOCAL_BUILDS` in its environment (absolute path readable by the operator)
and enter that same path in Launcher. Use a trusted local directory, not an
untrusted share; the registry is not a signed package or execution sandbox.

## Branch provenance and master

The full checkout fetches origin's branch refs. A snapshot is labelled with
`test/self-hosted-reg-ci` and **only source branches whose fetched heads point to
that exact commit**. It does not infer a feature branch from its commit message,
or label a merge containing master as master. Branch labels describe the heads
observed at build time, not live remote state.

To make master available, master must contain the working implementation
(including this publication workflow) and the authorized integrator must build
its exact commit on the trusted branch. Integrating a fix into master is a
separate reviewed action. The existing master may be early scaffolding;
never pretend an experimental build is stable because master is absent.
A previously published master remains available for rollback even when the
remote branch advances. A failed master test never replaces it.

## Launcher usage

1. Once the first successful workflow publishes a snapshot, open
   `reg_launcher.exe` from that snapshot or from an existing updated local
   launcher installation. Its dependencies must remain beside it. The launcher
   is independent of the child executable and need not be relaunched for every
   subsequent probe build.
2. In **Сборка Reg**, select **Self-hosted Runner**. The first run with a populated
   default catalogue chooses master if present; otherwise the first available
   branch. If using a different root, enter its path and apply.
3. Choose a branch and **Последняя успешная** to follow new successful builds of
   that branch, or pin an exact older revision/run. The card displays the SHA,
   UTC publication time and passing/skipped CTest counts. Refresh is automatic
   while stopped; a manual refresh is also available.
4. Configure the normal profile and click **Запустить**. Keep the existing
   shared VTR catalogue path from your working installation. For a launcher
   started from a newly published snapshot, use an absolute path to the
   existing canonical vtr.toml in the profile: the publisher deliberately does
   not copy a user's edited vtr.toml into a runtime snapshot. Do not silently
   switch catalogue bytes when changing versions.
5. Stop Reg before selecting another version or source. If a pinned build is
   missing, Start fails visibly; no fallback to another branch or bundled probe.

Profiles, recording locations, monitor settings and session logs retain their
existing ownership. `build-selection.json` in the Launcher data directory
persists the selected mode/root/branch/pin. Damaged selection settings or an
unavailable configured local catalogue never silently enable legacy updating
or switch to another branch; choose a valid source again. The local process session also has
`build.json` with the actual branch label, full commit SHA, snapshot ID, path,
SHA-256 verification result and test counts, alongside the existing session.json and stdout/stderr.

**Bundled / GitHub Releases (legacy)** retains the existing portable updater.
In local mode the launcher does not check, download or apply GitHub updates
automatically. Local snapshots contain reg_launcher.exe and build-info.txt,
not the managed portable Launcher.exe/manifest.json combination.

## Catalogue format and retention

Each version is in `<commit SHA>-<Actions run ID>-<run attempt>/`:

- `reg_probe.exe`, `reg_replay.exe`, `reg_launcher.exe`, `reg_updater.exe`
  and their deployed DLLs and resource directories;
- `config/vtr.default.toml` (factory template only);
- `ctest.xml` and `build-info.txt` (REG_LOCAL_BUILD_V2, exact source revision,
  run/attempt, publication epoch seconds, passing/skipped counts, branch aliases,
  file count, and each required runtime/evidence file's size and SHA-256).

The directory ID must match the metadata. Hidden staging directories and
malformed metadata are ignored. Before Start, Launcher verifies every listed
file's size and SHA-256, including DLLs/resources and CTest evidence. A failed
check refuses launch; select a previous build explicitly or republish. Hashing
is not repeated during periodic discovery. V1 snapshots without inventories
are not accepted by this version; republish through the trusted runner (old
files are not removed). Hashes detect accidental corruption, not a malicious
party that controls both the catalogue and its files. There is deliberately **no automatic
deletion** of old versions. Clean unused snapshots manually when no process is
running from them, keeping at least one known-good master. Local copies cost
disk space but isolate running files from subsequent compilation.

## Tests and acceptance

- `python scripts/windows/test_publish_local_build.py` — isolated fake runtime
  and CTest evidence; preservation on duplicate/failure, no false master alias.
- `local_build_catalog` CTest — cross-platform parser/selection regression;
  missing pin, exact branch matching, master-first ordering and partial entries.
- Real Windows acceptance: publication after successful CTest, local launcher
  UI on the target monitor, switch to another successful commit while stopped,
  run new CI while an older copy is running, verify exact build.json and shared
  profiles, restore master. No physical acceptance is claimed by offline tests.

## Observability impact

The new build-selection state belongs to Launcher, not reg_probe. The card
reports the published revision and CTest counts (per snapshot, not runtime
health), selection errors and missing builds. The session's build.json is
written before child startup; it records the exact selected executable even
when the child subsequently fails. No Reg diagnostic API metrics or schema
change is necessary: no video/decoder/recorder counters change, and no new
cross-host access or process-management endpoint is exposed. Verify provenance
and actual process exit status independently of successful local build tests.

### Offline review follow-up

Added publisher-side copy verification and a bounded V2 inventory, pre-launch
verification using the existing SHA-256 implementation, and explicit startup
selection handling for missing versus corrupt settings. CTest metadata remains
build evidence, not live process health. No API metric changes: Launcher
reports validation failures locally and records successful verification in
build.json. Windows BCrypt and GUI integration still require runner acceptance.
