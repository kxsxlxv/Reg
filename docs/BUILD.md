# Build and Probe Notes

> For local offline editing/testing see [OFFLINE_DEVELOPMENT.md](OFFLINE_DEVELOPMENT.md). Use `REG_OFFLINE=ON` for full builds from pre-provisioned dependencies; it refuses missing sources/fonts instead of downloading them.

> Current launch workflow and test boundaries: [RUNBOOK.md](RUNBOOK.md). The Phase A notes below concern the original video-only baseline, not the complete live application.

## Required host components

- CMake >= 3.28
- C++23 compiler
- Vulkan SDK / Vulkan 1.3 development headers and loader
- Vulkan SDK `glslc`
- NVIDIA driver with H.264 Vulkan Video decode support
- FFmpeg 9.x development libraries with Vulkan support: `avcodec`, `avformat`, `avutil`

SDL3 is fetched by CMake by default and pinned by the project. Its OpenGL/OpenGL ES options are forcibly disabled. Reg creates only Vulkan windows/surfaces.

## FFmpeg

The repository contains an FFmpeg submodule, but the current build links against an already-built FFmpeg installation. Set `FFMPEG_ROOT` when the libraries are not discoverable through pkg-config.

Expected layout:

```text
FFMPEG_ROOT/
  include/
    libavcodec/
    libavformat/
    libavutil/
  lib/
    avcodec...
    avformat...
    avutil...
```

FFmpeg must expose the Vulkan hardware API used by the probe, including `AV_PIX_FMT_VULKAN`, `AVVulkanDeviceContext`, `AVVulkanFramesContext`, and `AVVkFrame`.

## Configure

Linux:

```bash
cmake -S . -B build \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DFFMPEG_ROOT=/opt/ffmpeg \
  -DREG_ENABLE_VALIDATION=ON

cmake --build build -j
```

Windows, Developer PowerShell:

```powershell
cmake -S . -B build `
  -DFFMPEG_ROOT=C:/deps/ffmpeg `
  -DREG_ENABLE_VALIDATION=ON

cmake --build build --config RelWithDebInfo
```

Use `-DREG_FETCH_SDL3=OFF` if SDL3 is supplied by the package manager/toolchain.

CMake compiles `shaders/video.vert` and `shaders/video.frag` to SPIR-V using `glslc`.

## Legacy Phase A video-only baseline

```bash
./build/reg_probe \
  --url rtsp://HOST/path \
  --max-delay-us 0 \
  --reorder-queue-size 0 \
  --extra-hw-frames 32 \
  --disable-overlay --disable-recorder --disable-telemetry --disable-netimgui
```

The probe performs the complete Phase A path: RTSP demux, H.264 Vulkan decode, direct YCbCr sampling from the decoded `VkImage`, and presentation to the swapchain.

Expected output includes:

```text
[vulkan] GPU: NVIDIA ...
[vulkan] graphics queue family: ...
[vulkan] present queue family: ...
[vulkan] video decode queue family: ...
[vulkan] graphics queue index: ...
[rtsp] connected: ...
[decoder] opened H.264 decoder with extra_hw_frames=32
[decoder] frame=1 size=1920x1080 sei_frame_id=absent
[renderer] presented=1 source=1920x1080 output=...
```

If FFmpeg returns a software/CPU frame format, the application terminates. This is intentional.

Phase A currently accepts an NV12-compatible single multiplanar Vulkan image. It deliberately fails instead of inserting a hidden conversion/copy when FFmpeg exposes a different surface representation.

## Queue ownership

FFmpeg receives queue index 0 for the Vulkan queue families exposed through `AVVulkanDeviceContext`.

If `VK_KHR_internally_synchronized_queues` is available, Reg enables it and passes matching queue creation flags to FFmpeg.

Otherwise, Reg requests a second queue from any queue family shared with renderer/presentation work and uses queue index 1 on the application side. If the required second queue is unavailable, initialization fails rather than creating a cross-thread `VkQueue` race.

## Latency options

`--max-delay-us` and `--reorder-queue-size` are exposed instead of being permanently buried in source. `0/0` is the aggressive low-latency starting point, not a claim that it is always optimal. Deployment testing must compare it against a small RTP reorder/jitter allowance.

## Validation gate

Use [PHASE_A_SMOKE_TEST.md](PHASE_A_SMOKE_TEST.md) as the video-baseline matrix. The exact Overlay is already implemented; use [RUNBOOK.md](RUNBOOK.md) and the current source for full acceptance.


## Windows local bootstrap (MSYS2 UCRT64)

The Windows CI uses MSYS2 UCRT64 for the complete toolchain, including Vulkan
headers/loader, Shaderc/glslc, Ninja/CMake, and the bundled FFmpeg submodule.

From PowerShell, after installing MSYS2 to `C:\\msys64`:

```powershell
cd C:\DEV\Projects\Reg
git submodule update --init --recursive
powershell -ExecutionPolicy Bypass -File .\scripts\windows\bootstrap-ucrt64.ps1
```

The bootstrap installs the same UCRT64 packages as CI, verifies `glslc`,
builds the bundled FFmpeg with `h264_vulkan`, configures Reg, builds it, and
runs unit tests.

The resulting FFmpeg prefix is:

```text
.deps/ffmpeg-ucrt64
```

and the probe executable is:

```text
build-win/reg_probe.exe
```

When launching the probe manually from an MSYS2 UCRT64 shell, keep the FFmpeg
and UCRT64 DLL directories on PATH:

```bash
export PATH="$PWD/.deps/ffmpeg-ucrt64/bin:$PWD/build-win:/ucrt64/bin:$PATH"

./build-win/reg_probe.exe \
  --url rtsp://HOST:8555/reg \
  --identity-probe-frames 300 \
  --disable-overlay \
  --disable-recorder \
  --disable-telemetry
```

If `glslc` is missing, install:

```bash
pacman -S --needed mingw-w64-ucrt-x86_64-shaderc
```

and run CMake from the UCRT64 environment. The package installs `glslc` into
`/ucrt64/bin`.
