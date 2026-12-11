cmake_minimum_required(VERSION 3.28)

project(Reg VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Embed the factory catalogue in every target that uses VtrCatalog.cpp.
# A delta update needs only its existing managed binary paths.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/config/vtr.toml")
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/config/vtr.toml" REG_VTR_FACTORY_TOML)
configure_file(cmake/VtrFactory.hpp.in "${CMAKE_CURRENT_BINARY_DIR}/generated/VtrFactory.hpp" @ONLY)
include_directories("${CMAKE_CURRENT_BINARY_DIR}/generated")

option(REG_OFFLINE "Require pre-provisioned dependencies; never fetch during configure" OFF)
option(REG_FETCH_SDL3 "Fetch a pinned SDL3 release instead of using a system package" ON)
option(REG_ENABLE_VALIDATION "Enable Vulkan validation-layer integration in development builds" ON)
option(REG_BUILD_TESTS "Build lightweight unit tests" ON)
option(REG_ENABLE_NETIMGUI_REMOTE "Build the experimental NetImgui remote-UI integration" OFF)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

include(RegOffline)
if(REG_OFFLINE)
    foreach(_reg_required_source IN ITEMS imgui/imgui.cpp implot/implot.cpp)
        if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${_reg_required_source}")
            message(FATAL_ERROR "REG_OFFLINE: missing pinned submodule source ${_reg_required_source}. Provision it separately; no network access attempted.")
        endif()
    endforeach()
endif()

find_package(Vulkan 1.3 REQUIRED)
find_package(FFmpeg REQUIRED COMPONENTS avcodec avformat avutil)
# Standard Zstd decoder for KDM1 metric float32; a bundled runtime DLL is
# deployed by DeployWindowsRuntime.cmake when reg_probe links this library.
find_path(REG_ZSTD_INCLUDE_DIR NAMES zstd.h REQUIRED)
find_library(REG_ZSTD_LIBRARY NAMES zstd libzstd REQUIRED)

include(RegFonts)

if(REG_FETCH_SDL3)
    include(FetchContent)

    # OpenGL and OpenGL ES are intentionally disabled. The project is Vulkan-only.
    set(SDL_OPENGL OFF CACHE BOOL "" FORCE)
    set(SDL_OPENGLES OFF CACHE BOOL "" FORCE)
    set(SDL_VULKAN ON CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_TESTS OFF CACHE BOOL "" FORCE)
    set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)

    FetchContent_Declare(
        SDL3
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG release-3.4.16
        GIT_SHALLOW TRUE
    )
    reg_require_cached_dependency(SDL3)
    FetchContent_MakeAvailable(SDL3)
else()
    find_package(SDL3 CONFIG REQUIRED)
endif()

add_library(reg_imgui STATIC
    imgui/imgui.cpp
    imgui/imgui_draw.cpp
    imgui/imgui_tables.cpp
    imgui/imgui_widgets.cpp
    imgui/backends/imgui_impl_vulkan.cpp
)

target_include_directories(reg_imgui PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/imgui"
    "${CMAKE_CURRENT_SOURCE_DIR}/imgui/backends"
)

target_link_libraries(reg_imgui PUBLIC Vulkan::Vulkan)

if(REG_ENABLE_NETIMGUI_REMOTE)
    include(RegNetImgui)
    reg_add_netimgui_client_compat_target()
endif()

add_library(reg_implot STATIC
    implot/implot.cpp
    implot/implot_items.cpp
)

target_include_directories(reg_implot PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/implot"
)

target_link_libraries(reg_implot PUBLIC reg_imgui)

add_library(reg_frame_identity_source STATIC
    src/media/FrameIdentity.cpp
    src/media/FrameIdentitySei.cpp
    src/source/FrameIdentityAccessUnitInjector.cpp
)

target_include_directories(reg_frame_identity_source PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

if(MSVC)
    target_compile_options(reg_frame_identity_source PRIVATE /W4 /permissive- /EHsc)
else()
    target_compile_options(reg_frame_identity_source PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
endif()

add_library(reg_metadata_sender STATIC
    src/metadata/Protocol.cpp
    src/metadata/MetadataSender.cpp
    src/platform/UdpSender.cpp
)

target_include_directories(reg_metadata_sender PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

if(WIN32)
    target_link_libraries(reg_metadata_sender PUBLIC ws2_32)
endif()

if(MSVC)
    target_compile_options(reg_metadata_sender PRIVATE /W4 /permissive- /EHsc)
else()
    target_compile_options(reg_metadata_sender PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
endif()

add_library(reg_jetson_metadata_bridge STATIC
    src/media/FrameIdentity.cpp
    src/media/FrameIdentityAvFrame.cpp
    src/jetson/MetadataBridge.cpp
)

target_include_directories(reg_jetson_metadata_bridge PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(reg_jetson_metadata_bridge PUBLIC
    reg_metadata_sender
    FFmpeg::avutil
)

if(MSVC)
    target_compile_options(reg_jetson_metadata_bridge PRIVATE /W4 /permissive- /EHsc)
else()
    target_compile_options(reg_jetson_metadata_bridge PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
endif()

if(Vulkan_GLSLC_EXECUTABLE)
    set(REG_GLSLC_EXECUTABLE "${Vulkan_GLSLC_EXECUTABLE}")
else()
    find_program(
        REG_GLSLC_EXECUTABLE
        NAMES glslc
        HINTS "$ENV{VULKAN_SDK}"
        PATH_SUFFIXES Bin bin
    )
endif()

if(NOT REG_GLSLC_EXECUTABLE)
    message(FATAL_ERROR
        "glslc was not found. Reg requires the Shaderc compiler for Vulkan shaders.\n"
        "Windows/MSYS2 UCRT64: install mingw-w64-ucrt-x86_64-shaderc and configure "
        "from the UCRT64 shell (or run scripts/windows/bootstrap-ucrt64.ps1).\n"
        "LunarG Vulkan SDK is also supported when VULKAN_SDK points to the SDK root."
    )
endif()

set(REG_SHADER_OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders")
file(MAKE_DIRECTORY "${REG_SHADER_OUTPUT_DIR}")

set(REG_SHADER_OUTPUTS)
foreach(_shader IN ITEMS video.vert video.frag gt_map.frag)
    set(_source "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${_shader}")
    set(_output "${REG_SHADER_OUTPUT_DIR}/${_shader}.spv")

    add_custom_command(
        OUTPUT "${_output}"
        COMMAND "${REG_GLSLC_EXECUTABLE}" "${_source}" -o "${_output}"
        DEPENDS "${_source}"
        COMMENT "Compiling Vulkan shader ${_shader}"
        VERBATIM
    )
    list(APPEND REG_SHADER_OUTPUTS "${_output}")
endforeach()

add_custom_target(reg_shaders DEPENDS ${REG_SHADER_OUTPUTS})

find_package(Threads REQUIRED)
add_library(reg_diagnostic_api_v1 STATIC
    src/diagnostics/api/codec/DiagnosticJsonApi.cpp
    src/diagnostics/api/transport/LoopbackHttpServer.cpp
    src/diagnostics/api/runtime/DiagnosticRuntime.cpp
)
target_include_directories(reg_diagnostic_api_v1 PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(reg_diagnostic_api_v1 PUBLIC Threads::Threads)
if(WIN32)
    target_link_libraries(reg_diagnostic_api_v1 PUBLIC ws2_32)
endif()
if(MSVC)
    target_compile_options(reg_diagnostic_api_v1 PRIVATE /W4 /permissive- /EHsc)
else()
    target_compile_options(reg_diagnostic_api_v1 PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
endif()

add_executable(reg_probe
    src/main.cpp
    src/diagnostics/FrameTimingLogger.cpp
    src/capture/BmpWriter.cpp
    src/app/CommandLine.cpp
    src/platform/SDLPlatform.cpp
    src/vulkan/VulkanContext.cpp
    src/vulkan/RenderWindow.cpp
    src/vulkan/Swapchain.cpp
    src/vulkan/VulkanVideoFrameAccess.cpp
    src/vulkan/VideoRenderer.cpp
    src/vulkan/GtMapCompositor.cpp
    src/vulkan/VideoRendererBlank.cpp
    src/media/CompressedVideoPacket.cpp
    src/media/FrameIdentity.cpp
    src/media/FrameIdentityAvFrame.cpp
    src/media/GtSei.cpp
    src/media/GtMapDecode.cpp
    src/media/GtMapWorker.cpp
    src/media/VideoStreamDescriptor.cpp
    src/media/VulkanHwDevice.cpp
    src/media/RtspDecoder.cpp
    src/metadata/Protocol.cpp
    src/metadata/MetadataStore.cpp
    src/metadata/MetadataReceiver.cpp
    src/metadata/TrackHistory.cpp
    src/platform/UdpSocket.cpp
    src/video/VideoFrame.cpp
    src/video/OverlayFrameBuffer.cpp
    src/video/FrameSynchronizer.cpp
    src/video/VideoTransform.cpp
    src/render/TargetOverlayBuilder.cpp
    src/render/ImGuiTheme.cpp
    src/render/ImGuiOverlayRenderer.cpp
    src/render/ImGuiTelemetryRenderer.cpp
    src/render/GtRangeDashboard.cpp
    src/render/Cvm1SemanticStyleConfig.cpp
    src/vtr/VtrCatalog.cpp
    src/vtr/VtrWire.cpp
    src/vtr/VtrReceiver.cpp
    src/vtr/VtrLegend.cpp
    src/vtr/VtrPhoto.cpp
    src/telemetry/TelemetryModel.cpp
    src/recorder/SegmentedMkvWriter.cpp
    src/recorder/MetadataJournal.cpp
    src/recorder/BlackboxRecorder.cpp
    src/recorder/VtrJournal.cpp
    src/recorder/GtAuJournal.cpp
)

add_dependencies(reg_probe reg_shaders)

target_include_directories(reg_probe PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src" "${REG_ZSTD_INCLUDE_DIR}")

target_link_libraries(reg_probe PRIVATE
    SDL3::SDL3
    Vulkan::Vulkan
    FFmpeg::avcodec
    FFmpeg::avformat
    FFmpeg::avutil
    ${REG_ZSTD_LIBRARY}
    reg_imgui
    reg_implot
    reg_diagnostic_api_v1
)

if(WIN32)
    target_link_libraries(reg_probe PRIVATE ws2_32)
endif()

target_compile_definitions(reg_probe PRIVATE
    REG_ENABLE_VALIDATION=$<BOOL:${REG_ENABLE_VALIDATION}>
    REG_SHADER_DIR=\"${REG_SHADER_OUTPUT_DIR}\"
    REG_FONT_DIR=\"${REG_FONT_OUTPUT_DIR}\"
)

if(MSVC)
    target_compile_options(reg_probe PRIVATE /W4 /permissive- /EHsc)
else()
    target_compile_options(reg_probe PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
endif()

add_executable(reg_replay
    src/replay_main.cpp
    src/capture/BmpWriter.cpp
    src/platform/SDLPlatform.cpp
    src/vulkan/VulkanContext.cpp
    src/vulkan/RenderWindow.cpp
    src/vulkan/Swapchain.cpp
    src/vulkan/VulkanVideoFrameAccess.cpp
    src/vulkan/VideoRenderer.cpp
    src/vulkan/GtMapCompositor.cpp
    src/media/CompressedVideoPacket.cpp
    src/media/FrameIdentity.cpp
    src/media/FrameIdentityAvFrame.cpp
    src/media/GtSei.cpp
    src/media/VideoStreamDescriptor.cpp
    src/media/VulkanHwDevice.cpp
    src/media/RtspDecoder.cpp
    src/metadata/Protocol.cpp
    src/metadata/TrackHistory.cpp
    src/video/VideoFrame.cpp
    src/video/VideoTransform.cpp
    src/render/TargetOverlayBuilder.cpp
    src/render/ImGuiTheme.cpp
    src/render/ImGuiOverlayRenderer.cpp
    src/recorder/MetadataJournal.cpp
    src/replay/ReplayMetadataIndex.cpp
    src/recorder/VtrJournal.cpp
    src/vtr/VtrCatalog.cpp
    src/vtr/VtrWire.cpp
    src/replay/ReplayClock.cpp
)

add_dependencies(reg_replay reg_shaders)

target_include_directories(reg_replay PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")

target_link_libraries(reg_replay PRIVATE
    SDL3::SDL3
    Vulkan::Vulkan
    FFmpeg::avcodec
    FFmpeg::avformat
    FFmpeg::avutil
    reg_imgui
)

if(WIN32)
    target_link_libraries(reg_replay PRIVATE ws2_32)
endif()

target_compile_definitions(reg_replay PRIVATE
    REG_ENABLE_VALIDATION=$<BOOL:${REG_ENABLE_VALIDATION}>
    REG_SHADER_DIR=\"${REG_SHADER_OUTPUT_DIR}\"
    REG_FONT_DIR=\"${REG_FONT_OUTPUT_DIR}\"
)

if(MSVC)
    target_compile_options(reg_replay PRIVATE /W4 /permissive- /EHsc)
else()
    target_compile_options(reg_replay PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
endif()

if(REG_BUILD_TESTS)
    enable_testing()

    add_executable(reg_source_frame_identity_injector_tests
        tests/source_frame_identity_injector_tests.cpp
    )
    target_include_directories(reg_source_frame_identity_injector_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(reg_source_frame_identity_injector_tests PRIVATE
        reg_frame_identity_source
    )
    if(MSVC)
        target_compile_options(reg_source_frame_identity_injector_tests PRIVATE /W4 /permissive- /EHsc)
    else()
        target_compile_options(reg_source_frame_identity_injector_tests PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    endif()

    add_test(NAME source_frame_identity_injector COMMAND reg_source_frame_identity_injector_tests)

    add_executable(reg_frame_identity_tests
        tests/frame_identity_tests.cpp
        src/media/FrameIdentity.cpp
        src/media/FrameIdentityAvFrame.cpp
        src/media/FrameIdentitySei.cpp
    )
    target_include_directories(reg_frame_identity_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(reg_frame_identity_tests PRIVATE FFmpeg::avutil)

    if(MSVC)
        target_compile_options(reg_frame_identity_tests PRIVATE /W4 /permissive- /EHsc)
    else()
        target_compile_options(reg_frame_identity_tests PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    endif()

    add_test(NAME frame_identity COMMAND reg_frame_identity_tests)

    add_executable(reg_gt_au_journal_tests
        tests/gt_au_journal_tests.cpp
        src/recorder/GtAuJournal.cpp
        src/media/CompressedVideoPacket.cpp)
    target_include_directories(reg_gt_au_journal_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(reg_gt_au_journal_tests PRIVATE
        FFmpeg::avcodec FFmpeg::avutil)
    if(MSVC)
        target_compile_options(reg_gt_au_journal_tests PRIVATE /W4 /permissive- /EHsc)
    else()
        target_compile_options(reg_gt_au_journal_tests PRIVATE
            -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    endif()
    add_test(NAME gt_au_journal COMMAND reg_gt_au_journal_tests)

    # The native telemetry renderer receives SDL key and UTF-8 events via
    # its own window-scoped event watch, sharing Raw's SDL->ImGui mapping.
    add_executable(reg_telemetry_keyboard_routing_tests
        tests/telemetry_keyboard_routing_tests.cpp)
    target_include_directories(reg_telemetry_keyboard_routing_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(reg_telemetry_keyboard_routing_tests PRIVATE
        SDL3::SDL3 reg_imgui)
    if(MSVC)
        target_compile_options(reg_telemetry_keyboard_routing_tests PRIVATE
            /W4 /permissive- /EHsc)
    else()
        target_compile_options(reg_telemetry_keyboard_routing_tests PRIVATE
            -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    endif()
    add_test(NAME telemetry_keyboard_routing
        COMMAND reg_telemetry_keyboard_routing_tests)

    add_executable(reg_gt_map_worker_tests
        tests/gt_map_worker_tests.cpp
        src/media/GtMapWorker.cpp
        src/media/GtMapDecode.cpp)
    target_include_directories(reg_gt_map_worker_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src" "${REG_ZSTD_INCLUDE_DIR}")
    target_link_libraries(reg_gt_map_worker_tests PRIVATE ${REG_ZSTD_LIBRARY})
    if(MSVC)
        target_compile_options(reg_gt_map_worker_tests PRIVATE /W4 /permissive- /EHsc)
    else()
        target_compile_options(reg_gt_map_worker_tests PRIVATE
            -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    endif()
    add_test(NAME gt_map_worker COMMAND reg_gt_map_worker_tests)

    add_executable(reg_gt_map_decode_tests
        tests/gt_map_decode_tests.cpp src/media/GtMapDecode.cpp)
    target_include_directories(reg_gt_map_decode_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src" "${REG_ZSTD_INCLUDE_DIR}")
    target_link_libraries(reg_gt_map_decode_tests PRIVATE ${REG_ZSTD_LIBRARY})
    if(MSVC)
        target_compile_options(reg_gt_map_decode_tests PRIVATE /W4 /permissive- /EHsc)
    else()
        target_compile_options(reg_gt_map_decode_tests PRIVATE
            -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    endif()
    add_test(NAME gt_map_decode COMMAND reg_gt_map_decode_tests)

    add_executable(reg_h264_au_sei_tests tests/h264_au_sei_tests.cpp)
    target_include_directories(reg_h264_au_sei_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src")
    if(MSVC)
        target_compile_options(reg_h264_au_sei_tests PRIVATE /W4 /permissive- /EHsc)
    else()
        target_compile_options(reg_h264_au_sei_tests PRIVATE
            -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    endif()
    add_test(NAME h264_au_sei COMMAND reg_h264_au_sei_tests)

    add_executable(reg_gt_sei_osd_tests
        tests/gt_sei_osd_tests.cpp
        src/media/GtSei.cpp
        src/media/FrameIdentity.cpp
        src/media/FrameIdentityAvFrame.cpp
        src/video/VideoTransform.cpp
        src/video/VideoFrame.cpp
        src/media/GtMapWorker.cpp
        src/media/GtMapDecode.cpp
    )
    target_include_directories(reg_gt_sei_osd_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src" "${REG_ZSTD_INCLUDE_DIR}")
    target_link_libraries(reg_gt_sei_osd_tests PRIVATE FFmpeg::avutil Vulkan::Vulkan Threads::Threads ${REG_ZSTD_LIBRARY})
    if(MSVC)
        target_compile_options(reg_gt_sei_osd_tests PRIVATE /W4 /permissive- /EHsc)
    else()
        target_compile_options(reg_gt_sei_osd_tests PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    endif()
    add_test(NAME gt_sei_osd COMMAND reg_gt_sei_osd_tests)



    add_executable(reg_frame_sync_tests
        tests/frame_sync_tests.cpp
        src/metadata/Protocol.cpp
        src/metadata/MetadataStore.cpp
        src/metadata/MetadataReceiver.cpp
        src/platform/UdpSocket.cpp
        src/video/OverlayFrameBuffer.cpp
        src/video/FrameSynchronizer.cpp
    )
    target_include_directories(reg_frame_sync_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(reg_frame_sync_tests PRIVATE FFmpeg::avutil Vulkan::Vulkan)
    if(WIN32)
        target_link_libraries(reg_frame_sync_tests PRIVATE ws2_32)
    endif()

    if(MSVC)
        target_compile_options(reg_frame_sync_tests PRIVATE /W4 /permissive- /EHsc)
    else()
        target_compile_options(reg_frame_sync_tests PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    endif()

    add_test(NAME frame_sync COMMAND reg_frame_sync_tests)

    add_executable(reg_metadata_sender_tests
        tests/metadata_sender_tests.cpp
        src/platform/UdpSocket.cpp
    )
    target_include_directories(reg_metadata_sender_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(reg_metadata_sender_tests PRIVATE reg_metadata_sender)

    if(MSVC)
        target_compile_options(reg_metadata_sender_tests PRIVATE /W4 /permissive- /EHsc)
    else()
        target_compile_options(reg_metadata_sender_tests PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    endif()

    add_test(NAME metadata_sender COMMAND reg_metadata_sender_tests)

    add_executable(reg_jetson_metadata_bridge_tests
        tests/jetson_metadata_bridge_tests.cpp
        src/platform/UdpSocket.cpp
    )
    target_include_directories(reg_jetson_metadata_bridge_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(reg_jetson_metadata_bridge_tests PRIVATE
        reg_jetson_metadata_bridge
        FFmpeg::avutil
    )

    if(MSVC)
        target_compile_options(reg_jetson_metadata_bridge_tests PRIVATE /W4 /permissive- /EHsc)
    else()
        target_compile_options(reg_jetson_metadata_bridge_tests PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    endif()

    add_test(NAME jetson_metadata_bridge COMMAND reg_jetson_metadata_bridge_tests)

    add_executable(reg_overlay_model_tests
        tests/overlay_model_tests.cpp
        src/metadata/TrackHistory.cpp
        src/video/VideoTransform.cpp
        src/render/TargetOverlayBuilder.cpp
    )
    target_include_directories(reg_overlay_model_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")

    if(MSVC)
        target_compile_options(reg_overlay_model_tests PRIVATE /W4 /permissive- /EHsc)
    else()
        target_compile_options(reg_overlay_model_tests PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    endif()

    add_test(NAME overlay_model COMMAND reg_overlay_model_tests)

    add_executable(reg_blackbox_recorder_tests
        tests/blackbox_recorder_tests.cpp
        src/media/CompressedVideoPacket.cpp
        src/media/VideoStreamDescriptor.cpp
        src/metadata/Protocol.cpp
        src/recorder/SegmentedMkvWriter.cpp
        src/recorder/MetadataJournal.cpp
    )
    target_include_directories(reg_blackbox_recorder_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(reg_blackbox_recorder_tests PRIVATE
        FFmpeg::avcodec
        FFmpeg::avformat
        FFmpeg::avutil
    )

    if(MSVC)
        target_compile_options(reg_blackbox_recorder_tests PRIVATE /W4 /permissive- /EHsc)
    else()
        target_compile_options(reg_blackbox_recorder_tests PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    endif()

    add_test(NAME blackbox_recorder COMMAND reg_blackbox_recorder_tests)

    add_executable(reg_reconnect_render_contract_tests
        tests/reconnect_render_contract_tests.cpp
    )
    target_include_directories(reg_reconnect_render_contract_tests
        PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(reg_reconnect_render_contract_tests
        PRIVATE Vulkan::Vulkan)
    if(MSVC)
        target_compile_options(reg_reconnect_render_contract_tests
            PRIVATE /W4 /permissive- /EHsc)
    else()
        target_compile_options(reg_reconnect_render_contract_tests
            PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    endif()
    add_test(NAME reconnect_render_contract COMMAND reg_reconnect_render_contract_tests)

    add_executable(reg_exact_sync_diagnostics_tests
        tests/exact_sync_diagnostics_tests.cpp
    )
    target_include_directories(reg_exact_sync_diagnostics_tests
        PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    if(MSVC)
        target_compile_options(reg_exact_sync_diagnostics_tests
            PRIVATE /W4 /permissive- /EHsc)
    else()
        target_compile_options(reg_exact_sync_diagnostics_tests
            PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    endif()
    add_test(NAME exact_sync_diagnostics COMMAND reg_exact_sync_diagnostics_tests)

    add_executable(reg_telemetry_model_tests
        tests/telemetry_model_tests.cpp
        src/telemetry/TelemetryModel.cpp
    )
    target_include_directories(reg_telemetry_model_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")

    if(MSVC)
        target_compile_options(reg_telemetry_model_tests PRIVATE /W4 /permissive- /EHsc)
    else()
        target_compile_options(reg_telemetry_model_tests PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    endif()

    add_test(NAME telemetry_model COMMAND reg_telemetry_model_tests)

    add_executable(reg_gt_range_history_tests tests/gt_range_history_tests.cpp)
    target_include_directories(reg_gt_range_history_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src")
    if(MSVC)
        target_compile_options(reg_gt_range_history_tests PRIVATE /W4 /permissive- /EHsc)
    else()
        target_compile_options(reg_gt_range_history_tests PRIVATE
            -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    endif()
    add_test(NAME gt_range_history COMMAND reg_gt_range_history_tests)

    add_executable(reg_gt_ingest_stats_tests tests/gt_ingest_stats_tests.cpp)
    target_include_directories(reg_gt_ingest_stats_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src")
    if(MSVC)
        target_compile_options(reg_gt_ingest_stats_tests PRIVATE /W4 /permissive- /EHsc)
    else()
        target_compile_options(reg_gt_ingest_stats_tests PRIVATE
            -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    endif()
    add_test(NAME gt_ingest_stats COMMAND reg_gt_ingest_stats_tests)

    add_executable(reg_gt_pts_association_tests tests/gt_pts_association_tests.cpp)
    target_include_directories(reg_gt_pts_association_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(reg_gt_pts_association_tests PRIVATE Threads::Threads)
    if(MSVC)
        target_compile_options(reg_gt_pts_association_tests PRIVATE /W4 /permissive- /EHsc)
    else()
        target_compile_options(reg_gt_pts_association_tests PRIVATE
            -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    endif()
    add_test(NAME gt_pts_association COMMAND reg_gt_pts_association_tests)

    add_executable(reg_cvm1_semantic_tests tests/cvm1_semantic_style_tests.cpp)
    target_include_directories(reg_cvm1_semantic_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src")
    if(MSVC)
        target_compile_options(reg_cvm1_semantic_tests PRIVATE /W4 /permissive- /EHsc)
    else()
        target_compile_options(reg_cvm1_semantic_tests PRIVATE
            -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    endif()
    add_test(NAME cvm1_semantics COMMAND reg_cvm1_semantic_tests)


    add_executable(reg_replay_foundation_tests
        tests/replay_foundation_tests.cpp
        src/metadata/Protocol.cpp
        src/recorder/MetadataJournal.cpp
        src/replay/ReplayMetadataIndex.cpp
        src/replay/ReplayClock.cpp
    )
    target_include_directories(reg_replay_foundation_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")

    if(MSVC)
        target_compile_options(reg_replay_foundation_tests PRIVATE /W4 /permissive- /EHsc)
    else()
        target_compile_options(reg_replay_foundation_tests PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    endif()

    add_test(NAME replay_foundation COMMAND reg_replay_foundation_tests)

    add_executable(reg_vulkan_error_tests
        tests/vulkan_error_tests.cpp
    )
    target_include_directories(reg_vulkan_error_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(reg_vulkan_error_tests PRIVATE Vulkan::Vulkan)

    if(MSVC)
        target_compile_options(reg_vulkan_error_tests PRIVATE /W4 /permissive- /EHsc)
    else()
        target_compile_options(reg_vulkan_error_tests PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    endif()

    add_test(NAME vulkan_error COMMAND reg_vulkan_error_tests)

    add_executable(reg_bmp_writer_tests
        tests/bmp_writer_tests.cpp
        src/capture/BmpWriter.cpp
    )
    target_include_directories(reg_bmp_writer_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")

    if(MSVC)
        target_compile_options(reg_bmp_writer_tests PRIVATE /W4 /permissive- /EHsc)
    else()
        target_compile_options(reg_bmp_writer_tests PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    endif()

    add_test(NAME bmp_writer COMMAND reg_bmp_writer_tests)
endif()


# The launcher is deliberately isolated from the NVIDIA Vulkan Video runtime.
# It can display errors and edit profiles even when video decoding cannot start.
include(FetchContent)
FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.12.0
    GIT_SHALLOW TRUE
)
reg_require_cached_dependency(nlohmann_json)
FetchContent_MakeAvailable(nlohmann_json)

# Compact human-readable VTR output catalogue (header-only TOML parser).
FetchContent_Declare(
    tomlplusplus
    GIT_REPOSITORY https://github.com/marzer/tomlplusplus.git
    GIT_TAG v3.4.0
    GIT_SHALLOW TRUE
)
reg_require_cached_dependency(tomlplusplus)
FetchContent_MakeAvailable(tomlplusplus)

if(REG_BUILD_TESTS)
    add_executable(reg_vtr_scene_tests tests/vtr_scene_tests.cpp)
    target_include_directories(reg_vtr_scene_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    add_test(NAME vtr_scene COMMAND reg_vtr_scene_tests)
    add_executable(reg_vtr_wire_tests tests/vtr_wire_tests.cpp
        src/vtr/VtrWire.cpp src/vtr/VtrReceiver.cpp
        src/platform/UdpSocket.cpp src/platform/UdpSender.cpp)
    target_include_directories(reg_vtr_wire_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    if(WIN32)
        target_link_libraries(reg_vtr_wire_tests PRIVATE ws2_32)
    endif()
    add_test(NAME vtr_wire COMMAND reg_vtr_wire_tests)
    add_executable(reg_optional_receiver_health_tests tests/optional_receiver_health_tests.cpp
        src/platform/UdpSocket.cpp)
    target_include_directories(reg_optional_receiver_health_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(reg_optional_receiver_health_tests PRIVATE Threads::Threads)
    if(WIN32)
        target_link_libraries(reg_optional_receiver_health_tests PRIVATE ws2_32)
    endif()
    add_executable(reg_decoder_cleanup_gate_tests tests/decoder_cleanup_gate_tests.cpp)
    target_include_directories(reg_decoder_cleanup_gate_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(reg_decoder_cleanup_gate_tests PRIVATE Threads::Threads)
    add_test(NAME decoder_cleanup_gate COMMAND reg_decoder_cleanup_gate_tests)
    set_tests_properties(decoder_cleanup_gate PROPERTIES TIMEOUT 20)
    add_test(NAME optional_receiver_health COMMAND reg_optional_receiver_health_tests)
    add_executable(reg_recorder_health_tests tests/recorder_health_tests.cpp)
    target_include_directories(reg_recorder_health_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    add_test(NAME recorder_health COMMAND reg_recorder_health_tests)
    add_executable(reg_optional_display_startup_tests tests/optional_display_startup_tests.cpp)
    target_include_directories(reg_optional_display_startup_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    add_test(NAME optional_display_startup COMMAND reg_optional_display_startup_tests)
    add_executable(reg_recovery_wait_tests tests/recovery_wait_tests.cpp)
    target_include_directories(reg_recovery_wait_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(reg_recovery_wait_tests PRIVATE Threads::Threads)
    add_test(NAME recovery_wait COMMAND reg_recovery_wait_tests)
    add_executable(reg_frame_timing_csv_writer_tests tests/frame_timing_csv_writer_tests.cpp)
    target_include_directories(reg_frame_timing_csv_writer_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(reg_frame_timing_csv_writer_tests PRIVATE Threads::Threads)
    add_test(NAME frame_timing_csv_writer COMMAND reg_frame_timing_csv_writer_tests)
    set_tests_properties(optional_receiver_health PROPERTIES TIMEOUT 10)
    # Byte-identical source snapshot of kernel-vision PR 14's portable sender.
    # This proves codec interoperability; it is not a Jetson production build.
    add_executable(reg_jetson_vtr_contract
        tests/jetson-vtr-contract/tests/vtrSenderTest.cpp
        src/vtr/VtrCatalog.cpp src/vtr/VtrWire.cpp src/vtr/VtrReceiver.cpp
        src/platform/UdpSocket.cpp src/platform/UdpSender.cpp)
    target_include_directories(reg_jetson_vtr_contract PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/jetson-vtr-contract/source"
        "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(reg_jetson_vtr_contract PRIVATE tomlplusplus::tomlplusplus Threads::Threads)
    if(WIN32)
        target_link_libraries(reg_jetson_vtr_contract PRIVATE ws2_32)
    endif()
    add_test(NAME jetson_vtr_contract COMMAND reg_jetson_vtr_contract
        "${CMAKE_CURRENT_SOURCE_DIR}/config/vtr.toml")

    add_executable(reg_vtr_catalog_tests
        tests/vtr_catalog_tests.cpp src/vtr/VtrCatalog.cpp)
    target_include_directories(reg_vtr_catalog_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(reg_vtr_catalog_tests PRIVATE tomlplusplus::tomlplusplus)
    add_custom_command(TARGET reg_vtr_catalog_tests POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory
            "$<TARGET_FILE_DIR:reg_vtr_catalog_tests>/config"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/config/vtr.toml"
            "$<TARGET_FILE_DIR:reg_vtr_catalog_tests>/config/vtr.toml"
        VERBATIM)
    add_test(NAME vtr_catalog COMMAND reg_vtr_catalog_tests)
    set_tests_properties(vtr_catalog PROPERTIES
        WORKING_DIRECTORY "$<TARGET_FILE_DIR:reg_vtr_catalog_tests>")
endif()

if(REG_BUILD_TESTS)

    add_executable(reg_cvm1_style_config_tests
        tests/cvm1_style_config_tests.cpp
        src/render/Cvm1SemanticStyleConfig.cpp)
    target_include_directories(reg_cvm1_style_config_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(reg_cvm1_style_config_tests PRIVATE
        nlohmann_json::nlohmann_json SDL3::SDL3)
    add_test(NAME cvm1_style_hot_reload COMMAND reg_cvm1_style_config_tests)
    if(WIN32)
        # CTest executes before the runtime-DLL deployment step. Keep the
        # shared SDL3 runtime next to this standalone test executable.
        add_custom_command(TARGET reg_cvm1_style_config_tests POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:SDL3::SDL3>"
                "$<TARGET_FILE_DIR:reg_cvm1_style_config_tests>"
            VERBATIM)
    endif()
endif()

# Graph styles/labels are user-editable at runtime, without rebuilding REG.
target_link_libraries(reg_probe PRIVATE nlohmann_json::nlohmann_json tomlplusplus::tomlplusplus)
target_link_libraries(reg_replay PRIVATE tomlplusplus::tomlplusplus)
if(REG_BUILD_TESTS)
    add_executable(reg_vtr_journal_tests tests/vtr_journal_tests.cpp
        src/recorder/VtrJournal.cpp src/vtr/VtrCatalog.cpp src/vtr/VtrWire.cpp
        src/recorder/BlackboxRecorder.cpp src/recorder/MetadataJournal.cpp src/metadata/Protocol.cpp
        src/recorder/SegmentedMkvWriter.cpp src/media/CompressedVideoPacket.cpp src/media/VideoStreamDescriptor.cpp)
    target_include_directories(reg_vtr_journal_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(reg_vtr_journal_tests PRIVATE tomlplusplus::tomlplusplus FFmpeg::avcodec FFmpeg::avformat FFmpeg::avutil)
    add_test(NAME vtr_journal COMMAND reg_vtr_journal_tests "${CMAKE_CURRENT_SOURCE_DIR}/config/vtr.toml")
endif()
add_custom_command(TARGET reg_probe POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:reg_probe>/config"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/config/gt-range-ui.json"
        "$<TARGET_FILE_DIR:reg_probe>/config/gt-range-ui.json"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/config/vtr.toml"
        "$<TARGET_FILE_DIR:reg_probe>/config/vtr.default.toml"
    VERBATIM)


add_library(reg_launcher_core STATIC
    src/launcher/LauncherConfig.cpp
    src/launcher/ProcessManager.cpp
)
target_include_directories(reg_launcher_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(reg_launcher_core PUBLIC nlohmann_json::nlohmann_json)
if(REG_BUILD_TESTS)
    add_executable(reg_window_identity_tests tests/window_identity_tests.cpp)
    target_include_directories(reg_window_identity_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src")
    if(MSVC)
        target_compile_options(reg_window_identity_tests PRIVATE /UNDEBUG)
    else()
        target_compile_options(reg_window_identity_tests PRIVATE -UNDEBUG)
    endif()
    add_test(NAME window_identity COMMAND reg_window_identity_tests)
endif()
# Lock responsive dashboard breakpoints independently of SDL/ImGui.
if(REG_BUILD_TESTS)
    add_executable(reg_launcher_layout_tests tests/launcher_layout_tests.cpp)
    target_include_directories(reg_launcher_layout_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src")
    if(MSVC)
        target_compile_options(reg_launcher_layout_tests PRIVATE /UNDEBUG)
    else()
        target_compile_options(reg_launcher_layout_tests PRIVATE -UNDEBUG)
    endif()
    add_test(NAME launcher_layout COMMAND reg_launcher_layout_tests)
endif()
# Standalone local build catalogue contract (no graphics or DLL loading).
if(REG_BUILD_TESTS)
    add_executable(reg_local_build_catalog_tests tests/local_build_catalog_tests.cpp)
    target_include_directories(reg_local_build_catalog_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    add_test(NAME local_build_catalog COMMAND reg_local_build_catalog_tests)
endif()
# Regression: GitHub's releases API may be out of chronological order.
# Test release selection on both Windows and Linux, independently of WinHTTP.
if(REG_BUILD_TESTS)
    add_executable(reg_update_release_selection_tests
        tests/update_release_selection_tests.cpp
    )
    target_include_directories(reg_update_release_selection_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(reg_update_release_selection_tests PRIVATE
        nlohmann_json::nlohmann_json)
    if(MSVC)
        target_compile_options(reg_update_release_selection_tests PRIVATE /UNDEBUG)
    else()
        target_compile_options(reg_update_release_selection_tests PRIVATE -UNDEBUG)
    endif()
    add_test(NAME update_release_selection COMMAND reg_update_release_selection_tests)
endif()
if(WIN32)
    target_sources(reg_launcher_core PRIVATE
        src/launcher/UpdateManager.cpp
        src/launcher/UpdateShared.cpp
    )
    target_link_libraries(reg_launcher_core PUBLIC winhttp bcrypt)
    add_executable(reg_updater WIN32
        src/launcher/updater_main.cpp
        src/launcher/UpdateShared.cpp
    )
    target_include_directories(reg_updater PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(reg_updater PRIVATE nlohmann_json::nlohmann_json bcrypt shell32)
    if(MINGW)
        # The updater is copied outside the install directory while replacing
        # DLLs. It must not need MinGW runtime DLLs from that install directory.
        target_link_options(reg_updater PRIVATE -static -static-libgcc -static-libstdc++)
    endif()
endif()
if(WIN32)
    target_link_libraries(reg_launcher_core PUBLIC user32)
endif()

add_library(reg_launcher_imgui STATIC
    imgui/imgui.cpp
    imgui/imgui_draw.cpp
    imgui/imgui_tables.cpp
    imgui/imgui_widgets.cpp
    imgui/backends/imgui_impl_sdl3.cpp
    imgui/backends/imgui_impl_sdlrenderer3.cpp
)
target_include_directories(reg_launcher_imgui PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/imgui"
    "${CMAKE_CURRENT_SOURCE_DIR}/imgui/backends"
)
target_link_libraries(reg_launcher_imgui PUBLIC SDL3::SDL3)

# Renderer-independent regression of BBOX paths, including small boxes.
if(REG_BUILD_TESTS)
    add_executable(reg_vtr_box_geometry_tests tests/vtr_box_geometry_tests.cpp)
    target_include_directories(reg_vtr_box_geometry_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    add_test(NAME vtr_box_geometry COMMAND reg_vtr_box_geometry_tests)
endif()

# Offline screenshot uses the SAME ImGui VTR legend draw function as Telemetry,
# with SDL's software renderer (no physical GPU or running Jetson needed).
if(REG_BUILD_TESTS AND WIN32)
    add_executable(reg_vtr_legend_snapshot
        tests/vtr_legend_snapshot.cpp
        src/vtr/VtrCatalog.cpp
        src/vtr/VtrLegend.cpp
        src/vtr/VtrPhoto.cpp
        src/video/VideoTransform.cpp
        src/vtr/VtrWire.cpp src/vtr/VtrReceiver.cpp
        src/recorder/VtrJournal.cpp
        src/platform/UdpSocket.cpp src/platform/UdpSender.cpp
        src/render/GtRangeDashboard.cpp
        src/render/ImGuiTheme.cpp
        imgui/backends/imgui_impl_sdlrenderer3.cpp)
    target_include_directories(reg_vtr_legend_snapshot PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src" "${REG_ZSTD_INCLUDE_DIR}")
    target_link_libraries(reg_vtr_legend_snapshot PRIVATE
        # reg_imgui and reg_implot share ImDrawIdx (32-bit with NetImgui).
        # Compile the software backend with the same ABI, not launcher ImGui.
        reg_imgui reg_implot tomlplusplus::tomlplusplus SDL3::SDL3
        nlohmann_json::nlohmann_json ws2_32 ${REG_ZSTD_LIBRARY})
    target_compile_definitions(reg_vtr_legend_snapshot PRIVATE
        REG_FONT_DIR="${REG_FONT_OUTPUT_DIR}")
    add_custom_command(TARGET reg_vtr_legend_snapshot POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:SDL3::SDL3>"
            "$<TARGET_FILE_DIR:reg_vtr_legend_snapshot>"
        VERBATIM)
    add_test(NAME vtr_legend_snapshot
        COMMAND reg_vtr_legend_snapshot
            "${CMAKE_CURRENT_SOURCE_DIR}/config/vtr.toml"
            "${CMAKE_CURRENT_BINARY_DIR}/vtr-legend-preview.bmp")
    add_test(NAME vtr_primitives_snapshot
        COMMAND reg_vtr_legend_snapshot
            "${CMAKE_CURRENT_SOURCE_DIR}/config/vtr.toml"
            "${CMAKE_CURRENT_BINARY_DIR}/vtr-primitives-preview.bmp" primitives)
    add_test(NAME vtr_bbox_raster
        COMMAND reg_vtr_legend_snapshot
            "${CMAKE_CURRENT_SOURCE_DIR}/config/vtr.toml"
            "${CMAKE_CURRENT_BINARY_DIR}/vtr-bbox-raster.bmp" raster)
    add_test(NAME vtr_editor_snapshot
        COMMAND reg_vtr_legend_snapshot
            "${CMAKE_CURRENT_SOURCE_DIR}/config/vtr.toml"
            "${CMAKE_CURRENT_BINARY_DIR}/vtr-editor-preview.bmp" editor)
    add_test(NAME vtr_raster_editor_snapshot
        COMMAND reg_vtr_legend_snapshot
            "${CMAKE_CURRENT_SOURCE_DIR}/config/vtr.toml"
            "${CMAKE_CURRENT_BINARY_DIR}/vtr-raster-editor-preview.bmp" raster-editor)
    add_test(NAME vtr_composite_snapshot
        COMMAND reg_vtr_legend_snapshot
            "${CMAKE_CURRENT_SOURCE_DIR}/config/vtr.toml"
            "${CMAKE_CURRENT_BINARY_DIR}/vtr-composite-preview.bmp" composite)
    add_test(NAME vtr_scene_raster
        COMMAND reg_vtr_legend_snapshot
            "${CMAKE_CURRENT_SOURCE_DIR}/config/vtr.toml"
            "${CMAKE_CURRENT_BINARY_DIR}/vtr-scene-raster.bmp" scene)
    add_test(NAME vtr_live_overlay_snapshot
        COMMAND reg_vtr_legend_snapshot
            "${CMAKE_CURRENT_SOURCE_DIR}/config/vtr.toml"
            "${CMAKE_CURRENT_BINARY_DIR}/vtr-live-overlay.bmp" live)
    add_test(NAME vtr_gt_snapshot
        COMMAND reg_vtr_legend_snapshot
            "${CMAKE_CURRENT_SOURCE_DIR}/config/vtr.toml"
            "${CMAKE_CURRENT_BINARY_DIR}/vtr-gt-preview.bmp" gt)
    add_test(NAME vtr_replay_snapshot COMMAND reg_vtr_legend_snapshot
        "${CMAKE_CURRENT_SOURCE_DIR}/config/vtr.toml"
        "${CMAKE_CURRENT_BINARY_DIR}/vtr-replay-preview.bmp" replay)
    add_test(NAME vtr_launcher_snapshot COMMAND reg_vtr_legend_snapshot
        "${CMAKE_CURRENT_SOURCE_DIR}/config/vtr.toml"
        "${CMAKE_CURRENT_BINARY_DIR}/vtr-launcher-preview.bmp" launcher)
    # A real Vulkan offscreen check is opt-in for runners with a graphics GPU.
    if("$ENV{REG_TEST_VTR_VULKAN}" STREQUAL "1")
        add_executable(reg_vtr_vulkan_snapshot tests/vtr_vulkan_snapshot.cpp
            src/capture/BmpWriter.cpp src/video/VideoTransform.cpp)
        target_include_directories(reg_vtr_vulkan_snapshot PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
        target_link_libraries(reg_vtr_vulkan_snapshot PRIVATE reg_imgui Vulkan::Vulkan)
        add_test(NAME vtr_vulkan_snapshot COMMAND reg_vtr_vulkan_snapshot
            "${CMAKE_CURRENT_BINARY_DIR}/vtr-vulkan-preview.bmp")
        find_package(Python3 REQUIRED COMPONENTS Interpreter)
        add_executable(reg_vtr_rtsp_integration tests/vtr_rtsp_integration.cpp
            src/media/RtspDecoder.cpp src/media/CompressedVideoPacket.cpp
            src/media/VideoStreamDescriptor.cpp src/media/FrameIdentity.cpp
            src/media/FrameIdentityAvFrame.cpp src/media/GtSei.cpp
            src/video/VideoFrame.cpp src/video/OverlayFrameBuffer.cpp src/video/FrameSynchronizer.cpp
            src/metadata/MetadataStore.cpp src/metadata/Protocol.cpp
            src/recorder/BlackboxRecorder.cpp src/recorder/SegmentedMkvWriter.cpp
            src/recorder/MetadataJournal.cpp src/recorder/VtrJournal.cpp
            src/vtr/VtrCatalog.cpp src/vtr/VtrWire.cpp src/vtr/VtrReceiver.cpp
            src/platform/UdpSocket.cpp)
        target_include_directories(reg_vtr_rtsp_integration PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
        target_link_libraries(reg_vtr_rtsp_integration PRIVATE FFmpeg::avcodec FFmpeg::avformat FFmpeg::avutil
            Vulkan::Vulkan tomlplusplus::tomlplusplus nlohmann_json::nlohmann_json ws2_32 Threads::Threads)
        add_test(NAME vtr_rtsp_integration COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/vtr_synthetic_source.py"
            --catalog "${CMAKE_CURRENT_SOURCE_DIR}/config/vtr.toml"
            --probe "$<TARGET_FILE:reg_vtr_rtsp_integration>"
            --evidence "${CMAKE_CURRENT_BINARY_DIR}/vtr-rtsp-metrics.json")
        set_tests_properties(vtr_rtsp_integration PROPERTIES TIMEOUT 75)

    endif()
endif()

add_executable(reg_launcher WIN32
    src/launcher/main.cpp
    src/launcher/LauncherDisplay.cpp
    src/launcher/WindowTiling.cpp
)
target_link_libraries(reg_launcher PRIVATE reg_launcher_core reg_launcher_imgui)
if(WIN32)
    target_link_libraries(reg_launcher PRIVATE shell32 user32 dwmapi)
endif()
target_compile_definitions(reg_launcher PRIVATE
    REG_FONT_DIR=\"${REG_FONT_OUTPUT_DIR}\"
)

# Installed layout is relocatable: binaries find adjacent assets and private libs.
set_target_properties(reg_probe reg_replay reg_launcher PROPERTIES
    INSTALL_RPATH "$ORIGIN/../lib"
)
install(TARGETS reg_launcher reg_probe reg_replay RUNTIME DESTINATION bin)
if(WIN32)
    install(TARGETS reg_updater RUNTIME DESTINATION bin)
endif()
install(DIRECTORY "${REG_FONT_OUTPUT_DIR}/" DESTINATION bin/fonts)
install(DIRECTORY "${REG_SHADER_OUTPUT_DIR}/" DESTINATION bin/shaders)
# VTR legend and the future binary receiver read the same relocatable catalogue.
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/config/vtr.toml" DESTINATION bin/config RENAME vtr.default.toml)
if(UNIX AND NOT APPLE)
    # install(FILES) cannot follow soname symlink chains. This variant can.
    # Delay the copy until installation so the built SDL3 library exists.
    foreach(_reg_runtime_library IN ITEMS
        "$<TARGET_FILE:SDL3::SDL3>"
        "${FFMPEG_AVCODEC_LIBRARY}"
        "${FFMPEG_AVFORMAT_LIBRARY}"
        "${FFMPEG_AVUTIL_LIBRARY}")
        install(CODE "file(INSTALL \"${_reg_runtime_library}\" DESTINATION \"\${CMAKE_INSTALL_PREFIX}/lib\" FOLLOW_SYMLINK_CHAIN)")
    endforeach()
endif()
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/scripts/linux/reg-launcher.desktop"
    DESTINATION share/applications OPTIONAL)

if(REG_BUILD_TESTS)
    add_executable(reg_command_line_options_tests
        tests/command_line_options_tests.cpp
        src/app/CommandLine.cpp
    )
    target_include_directories(reg_command_line_options_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src")
    if(MSVC)
        target_compile_options(reg_command_line_options_tests PRIVATE /UNDEBUG)
    else()
        target_compile_options(reg_command_line_options_tests PRIVATE -UNDEBUG)
    endif()
    add_test(NAME command_line_options COMMAND reg_command_line_options_tests)

    add_executable(reg_launcher_config_tests
        tests/launcher_config_tests.cpp
    )
    target_link_libraries(reg_launcher_config_tests PRIVATE reg_launcher_core)
    if(MSVC)
        target_compile_options(reg_launcher_config_tests PRIVATE /UNDEBUG)
    else()
        target_compile_options(reg_launcher_config_tests PRIVATE -UNDEBUG)
    endif()
    add_test(NAME launcher_config COMMAND reg_launcher_config_tests)

    add_executable(reg_launcher_process_tests tests/launcher_process_tests.cpp)
    target_link_libraries(reg_launcher_process_tests PRIVATE reg_launcher_core)
    if(MSVC)
        target_compile_options(reg_launcher_process_tests PRIVATE /UNDEBUG)
    else()
        target_compile_options(reg_launcher_process_tests PRIVATE -UNDEBUG)
    endif()
    add_test(NAME launcher_process COMMAND reg_launcher_process_tests)

    if(WIN32)
        add_executable(reg_update_protocol_tests
            tests/update_protocol_tests.cpp
            src/launcher/UpdateShared.cpp
        )
        target_include_directories(reg_update_protocol_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
        target_link_libraries(reg_update_protocol_tests PRIVATE bcrypt)
        if(MSVC)
            target_compile_options(reg_update_protocol_tests PRIVATE /UNDEBUG)
        else()
            target_compile_options(reg_update_protocol_tests PRIVATE -UNDEBUG)
        endif()
        add_test(NAME update_protocol COMMAND reg_update_protocol_tests)
        add_test(NAME updater_install COMMAND reg_updater --self-test)
    endif()
endif()


# Offline-safe, single-writer diagnostics statistics primitive (Agent A).
# Independent standalone build is available under src/diagnostics/stats.
add_library(reg_diagnostics_core INTERFACE)
target_include_directories(reg_diagnostics_core INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/src")
if(REG_BUILD_TESTS)
    add_executable(reg_diagnostic_statistics_tests tests/diagnostic_statistics_tests.cpp)
    target_link_libraries(reg_diagnostic_statistics_tests PRIVATE reg_diagnostics_core)
    if(MSVC)
        target_compile_options(reg_diagnostic_statistics_tests PRIVATE /W4 /permissive- /EHsc /UNDEBUG)
    else()
        target_compile_options(reg_diagnostic_statistics_tests PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow -UNDEBUG)
    endif()

    # Deterministic offline cross-module integration: B fixtures -> A Stats + C Exact Sync.
    # CTest invokes Python from the repository root; no live RTSP, Jetson, GPU, or display.
    find_package(Python3 REQUIRED COMPONENTS Interpreter)

    add_executable(reg_diagnostic_fixture_bridge tests/diagnostic_fixture_bridge.cpp)
    target_link_libraries(reg_diagnostic_fixture_bridge PRIVATE reg_diagnostics_core)
    if(MSVC)
        target_compile_options(reg_diagnostic_fixture_bridge PRIVATE /W4 /permissive- /EHsc)
    else()
        target_compile_options(reg_diagnostic_fixture_bridge
            PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    endif()

    add_test(NAME diagnostic_scenarios_python
        COMMAND "${Python3_EXECUTABLE}" -m unittest discover
            -s tools/diagnostic_scenarios -p test_lab.py -q)
    add_test(NAME diagnostic_fixture_bridge
        COMMAND "${Python3_EXECUTABLE}" -m tools.diagnostic_scenarios.test_cpp_integration
            "$<TARGET_FILE:reg_diagnostic_fixture_bridge>")
    set_tests_properties(diagnostic_scenarios_python diagnostic_fixture_bridge
        PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" TIMEOUT 90)
    add_test(NAME diagnostic_statistics COMMAND reg_diagnostic_statistics_tests)

    # Minimal API v1 DTO boundary contract, no network/GPU/RTSP dependencies.
    add_executable(reg_diagnostic_api_contract_tests tests/diagnostic_api_contract_tests.cpp)
    target_link_libraries(reg_diagnostic_api_contract_tests PRIVATE reg_diagnostics_core)
    if(MSVC)
        target_compile_options(reg_diagnostic_api_contract_tests PRIVATE /W4 /permissive- /EHsc)
    else()
        target_compile_options(reg_diagnostic_api_contract_tests
            PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    endif()
    add_test(NAME diagnostic_api_contract COMMAND reg_diagnostic_api_contract_tests)
endif()

if(REG_BUILD_TESTS)
    add_executable(reg_diag_adapter_v1_tests tests/diagnostic_telemetry_adapter_tests.cpp)
    target_link_libraries(reg_diag_adapter_v1_tests PRIVATE reg_diagnostic_api_v1)
    add_test(NAME diagnostic_telemetry_adapter_v1 COMMAND reg_diag_adapter_v1_tests)

    add_executable(reg_diag_codec_v1_tests tests/diagnostic_api_codec_tests.cpp)
    target_link_libraries(reg_diag_codec_v1_tests PRIVATE reg_diagnostic_api_v1)
    add_test(NAME diagnostic_api_codec_v1 COMMAND reg_diag_codec_v1_tests)

    add_executable(reg_diag_http_v1_tests tests/diagnostic_http_transport_tests.cpp)
    target_link_libraries(reg_diag_http_v1_tests PRIVATE reg_diagnostic_api_v1)
    add_test(NAME diagnostic_http_transport_v1 COMMAND reg_diag_http_v1_tests)
    set_tests_properties(diagnostic_http_transport_v1 PROPERTIES TIMEOUT 30)

    add_executable(reg_diag_runtime_v1_tests
        tests/diagnostic_runtime_v1_tests.cpp
        src/telemetry/TelemetryModel.cpp)
    target_link_libraries(reg_diag_runtime_v1_tests PRIVATE reg_diagnostic_api_v1)
    add_test(NAME diagnostic_runtime_v1 COMMAND reg_diag_runtime_v1_tests)
    set_tests_properties(diagnostic_runtime_v1 PROPERTIES TIMEOUT 20)
endif()
