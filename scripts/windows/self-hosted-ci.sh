#!/usr/bin/env bash
set -euo pipefail
[[ "$MSYSTEM" == UCRT64 ]] || { echo "UCRT64 required"; exit 2; }
cd "$(cygpath -u "$GITHUB_WORKSPACE")"
root="$PWD"
cache="$(cygpath -u "$REG_LOCAL_CACHE")"
mkdir -p "$cache"
jobs=8
export PATH="/ucrt64/bin:/usr/bin:$PATH"
export PKG_CONFIG_PATH=/ucrt64/lib/pkgconfig
flags=(--disable-programs --disable-doc --enable-shared --disable-static
       --disable-avdevice --disable-avfilter --disable-swscale --disable-swresample
       --disable-encoders --disable-muxers --enable-muxer=matroska
       --disable-decoders --enable-decoder=h264 --enable-hwaccel=h264_vulkan --enable-vulkan)
toolchain="$(pacman -Q | sha256sum | cut -c1-16)"
ffsha="$(git -C ffmpeg rev-parse HEAD)"
ffkey="$(printf '%s\n' "$ffsha" "$toolchain" "${flags[@]}" | sha256sum | cut -c1-20)"
prefix="$cache/ffmpeg-$ffkey"
ffbuild="$cache/ffmpeg-build-$ffkey"
if [[ -f "$prefix/.complete" && -f "$prefix/include/libavcodec/avcodec.h" && -f "$prefix/lib/libavcodec.dll.a" ]]; then
    echo "FFmpeg cache HIT $ffkey"
else
    echo "FFmpeg cache MISS $ffkey"
    mkdir -p "$prefix" "$ffbuild"
    (
      cd "$ffbuild"
      CFLAGS="-I/ucrt64/include" CPPFLAGS="-I/ucrt64/include" LDFLAGS="-L/ucrt64/lib" \
        "$root/ffmpeg/configure" --prefix="$prefix" "${flags[@]}"
      grep -E '^#define CONFIG_H264_VULKAN_HWACCEL 1$' config_components.h
      make -j"$jobs"
      make install
    )
    touch "$prefix/.complete"
fi
submodules="$(git submodule status --recursive)"
key="$(printf '%s\n' "$toolchain" "$ffkey" "$root" "$submodules" | sha256sum | cut -c1-20)"
build="$cache/reg-$key"
echo "Reg build directory: $build"
export REG_TEST_VTR_VULKAN=1
cmake -S "$root" -B "$build" -G Ninja \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DFFMPEG_ROOT="$(cygpath -m "$prefix")" \
    -DREG_ENABLE_VALIDATION=OFF -DREG_BUILD_TESTS=ON -DREG_ENABLE_NETIMGUI_REMOTE=ON \
    -DVulkan_INCLUDE_DIR=/ucrt64/include -DVulkan_LIBRARY=/ucrt64/lib/libvulkan-1.dll.a
cmake --build "$build" --parallel "$jobs"
export PATH="$prefix/bin:$build:$PATH"
objdump -p "$build/reg_updater.exe" | grep 'DLL Name:'
if objdump -p "$build/reg_updater.exe" | grep -iE 'DLL Name:.*(libstdc\+\+|libgcc|libwinpthread)'; then
    echo "Updater must not depend on application-shipped MinGW DLLs"
    exit 1
fi
snapshots=(vtr-vulkan-preview.bmp vtr-legend-preview.bmp vtr-primitives-preview.bmp vtr-bbox-raster.bmp vtr-editor-preview.bmp vtr-raster-editor-preview.bmp vtr-composite-preview.bmp vtr-scene-raster.bmp vtr-live-overlay.bmp vtr-gt-preview.bmp vtr-replay-preview.bmp vtr-launcher-preview.bmp)
for f in "${snapshots[@]}"; do rm -f "$build/$f"; done
rm -f "$build/vtr-rtsp-metrics.json"
ctest --test-dir "$build" --output-on-failure --output-junit "$build/ctest.xml"
cmake "-DREG_BUILD_DIR=$(cygpath -m "$build")" \
      "-DREG_FFMPEG_BIN=$(cygpath -m "$prefix/bin")" \
      "-DREG_UCRT_BIN=$(cygpath -m /ucrt64/bin)" \
      -P cmake/DeployWindowsRuntime.cmake
mkdir -p "$root/local-ci-evidence"
for f in "${snapshots[@]}"; do
    test -s "$build/$f"
    cp "$build/$f" "$root/local-ci-evidence/"
done
test -s "$build/vtr-rtsp-metrics.json"
cp "$build/vtr-rtsp-metrics.json" "$root/local-ci-evidence/"
cp "$build/ctest.xml" "$root/local-ci-evidence/"
printf '%s\n' "$GITHUB_SHA" > "$root/local-ci-evidence/revision.txt"
printf '%s\n' "$ffkey" "$key" > "$root/local-ci-evidence/cache-keys.txt"
