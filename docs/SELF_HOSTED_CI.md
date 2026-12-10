# Trusted local Windows CI

The local Windows runner is deliberately restricted to the owner-controlled
test/self-hosted-reg-ci push branch. Do not route public pull requests or
untrusted code to a persistent personal runner. The existing hosted release
workflow is unchanged. No release publication or portable bundle upload here.

MSYS2 UCRT64 must already be installed. The workflow never runs pacman updates
or installs system packages. PowerShell execution policy is process-scoped.
FFmpeg is built with the existing hosted build flags, keyed by its Git revision,
installed package inventory and configure arguments. The Reg Ninja tree, SDL3,
fonts and FetchContent dependencies survive checkout cleanup outside the
workspace in the runner's _reg-cache directory. A dependency/toolchain change
selects a fresh build tree. No automatic deletion of older caches is performed.
Inspect disk space and remove obsolete cache directories manually when idle.
Parallelism starts at eight jobs. The workflow runs all CTest tests and the
manifest packager tests, checks updater dependencies, deploys runtime DLLs,
and uploads only four fresh VTR snapshots plus test evidence for three days.
A successful warm rebuild must be verified separately; no speedup is assumed.


## Local runtime snapshots

After successful CTest, packager and publisher tests, the workflow creates a separate local runtime snapshot (not a GitHub Release). Origin branch labels are exact fetched-head aliases of the tested commit. The mutable compiler cache is not the execution catalogue. See [LOCAL_BUILDS.md](LOCAL_BUILDS.md) for root selection, master, version rollback and manual retention. No new runner trigger or privilege is introduced.

For ordinary development, use [offline development](OFFLINE_DEVELOPMENT.md): the
trusted runner and GitHub are not prerequisites for editing or source-only
checks. Runner checkout/synchronization and final Windows installation tests
are separate integration steps.
