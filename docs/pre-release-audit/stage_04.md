# Stage 4 — Vulkan / SDL3: resource and output integrity checkpoint

Baseline: `41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f`. Status: **PARTIAL — general software review checkpoint complete; application-specific rendering and recovery contract not signed off.** No source edits, build, CI, runtime tests or validation layer observations. Cached source blobs verified against baseline inventory (125 files).

## Results

REG-022 P2: partial-construction Vulkan raw-resource ownership.
REG-023 P2: unchecked final BMP output status.
REG-024 P3: SDL temporary resource ownership under exceptions.
REG-025 P3: Win32 native UI bookkeeping on failure.
Evidence, triggering conditions, limitations and stable references in findings.md. No new P0/P1.

## Ownership evidence (bounded)

| Owner / resource | Observed scope | Status |
|---|---|---|
| VulkanContext instance/device | Explicit bootstrap failure rollback, normal destructor | Static; device contracts not certified |
| Swapchain handle/image views | Normal explicit release, partial initialization gap | REG-022 |
| VideoRenderer command pool/native handles, shader modules | Normal explicit release, partial initialization gap | REG-022 |
| SDLPlatform window/list | Explicit normal release; exceptions bypass selected ownership transfer | REG-024 |
| RenderWindow Win32 window procedure | Native registration and map entry are separate operations | REG-025 |
| Screenshot file | Checks header/row writes; no checked final completion | REG-023 |

## Format and platform evidence boundary

| Category | Code evidence | Validation |
|---|---|---|
| BMP | BGRA8/RGBA8 inputs, 32-bit BMP output; 2x2 successful round-trip test source | NOT RUN |
| Vulkan error classification | dedicated DeviceLostError / SurfaceLostError and generic result-preserving error; unit test source | NOT RUN |
| Windows | native procedure registration present | NOT RUN |
| Linux | SDL window/list ownership paths present | NOT RUN |
| Runtime GPU/FFmpeg synchronization, display recovery, shader/image/coordinate correctness | not signed off in this checkpoint | UNVERIFIED |

Existing tests/bmp_writer_tests.cpp: normal 2x2 RGBA file, header/size/channel order. No final output failure test. tests/vulkan_error_tests.cpp: synthetic return codes only; not GPU validation nor evidence of recovery. Both registered in baseline CMakeLists.txt (660–686). None run in this audit.

## Coverage / handoff

65 REVIEWED, 65 PARTIAL, 192 UNREAD, 4 EXCLUDED gitlinks, 0 BLOCKED. 25 findings: P0 0, P1 3, P2 17, P3 5.
This checkpoint does not claim complete original stage 4 coverage. Shader/map compositor, rendering synchronization, visual geometry, display routing and operational recovery remain unverified; no optimization or corrective development performed. Preserve UNREAD/PARTIAL in coverage.csv. Proceed with the next general defensive input/data-integrity review (stage 5) without implying stage 4 passed. Prior known risks, including actual GPU/WSI validation, remain open.
