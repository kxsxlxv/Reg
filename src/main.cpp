#include "app/CommandLine.hpp"
#include <SDL3/SDL_filesystem.h>
#include "app/RuntimeUiState.hpp"
#include "render/GtOverlayBuilder.hpp"
#include "diagnostics/ExactSyncDiagnostics.hpp"
#include "diagnostics/FrameTimingLogger.hpp"
#include "diagnostics/GtIngestStats.hpp"
#include "diagnostics/api/runtime/DiagnosticRuntime.hpp"
#include "media/RtspDecoder.hpp"
#include "media/GtMapWorker.hpp"
#include "media/GtDisplaySelection.hpp"
#include "media/VulkanHwDevice.hpp"
#include "metadata/MetadataReceiver.hpp"
#include "metadata/MetadataStore.hpp"
#include "metadata/TrackHistory.hpp"
#include "vtr/VtrUdpInput.hpp"
#include "metadata/PacketSequenceTracker.hpp"
#include "platform/SDLPlatform.hpp"
#include "render/ImGuiOverlayRenderer.hpp"
#include "render/ImGuiTelemetryRenderer.hpp"
#include "render/TargetOverlayBuilder.hpp"
#include "render/Cvm1SemanticStyleConfig.hpp"
#include "recorder/BlackboxRecorder.hpp"
#include "recorder/GtAuJournal.hpp"
#include "telemetry/TelemetryModel.hpp"
#include "video/FrameSynchronizer.hpp"
#include "video/OverlayFrameBuffer.hpp"
#include "video/RawFrameMailbox.hpp"
#include "video/VideoTransform.hpp"
#include "vulkan/RenderWindow.hpp"
#include "vulkan/VideoRenderer.hpp"
#include "vulkan/NetImguiSettings.hpp"
#include "vulkan/VulkanContext.hpp"
#include "vulkan/VulkanError.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <condition_variable>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <iterator>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>

namespace {

volatile std::sig_atomic_t gStopSignal = 0;
void onStopSignal(int) noexcept { gStopSignal = 1; }

constexpr auto kVideoSignalStaleAfter =
    std::chrono::milliseconds{1500};
constexpr auto kCvSignalStaleAfter =
    std::chrono::milliseconds{1000};
constexpr auto kNoSignalRefreshInterval =
    std::chrono::milliseconds{100};
constexpr auto kTelemetryRenderInterval =
    std::chrono::milliseconds{16};

std::int64_t steadyNowNs() noexcept {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

std::uint64_t signalAgeMs(
    const std::int64_t lastSignalNs,
    const std::int64_t nowNs) noexcept {
    if (lastSignalNs <= 0 || nowNs <= lastSignalNs) {
        return 0;
    }
    return static_cast<std::uint64_t>(
        (nowNs - lastSignalNs) / 1'000'000LL);
}

std::filesystem::path makeScreenshotPath(
    const char* role) {
    static std::uint64_t sequence = 0;

    const auto timestampMs =
        std::chrono::duration_cast<
            std::chrono::milliseconds>(
                std::chrono::system_clock::now()
                    .time_since_epoch())
            .count();

    return std::filesystem::path{
        "screenshots"} /
        (std::string(role) +
         "_" +
         std::to_string(timestampMs) +
         "_" +
         std::to_string(sequence++) +
         ".bmp");
}

reg::render::OverlayScene makeFrameIdentityDiagnosticScene(
    const reg::video::VideoFrame& frame,
    const VkExtent2D extent) {
    reg::render::OverlayScene scene;

    reg::render::TextPrimitive text;
    text.position = {
        16.0F,
        std::max(
            16.0F,
            static_cast<float>(extent.height) - 180.0F)};

    if (const auto identity = frame.identity()) {
        text.utf8 =
            "REG SEI frame_id (Engine): " +
            std::to_string(identity->key.frameId) +
            "\nREG SEI pts_ns: " +
            std::to_string(identity->sourceTimeNs);
    } else {
        text.utf8 = "REG SEI frame identity: ABSENT";
    }

    text.textColor = {1.0F, 1.0F, 1.0F, 1.0F};
    text.backgroundColor = {0.0F, 0.0F, 0.0F, 0.78F};
    text.fontSizePx = 18.0F;
    text.paddingPx = 6.0F;
    scene.primitives.emplace_back(std::move(text));

    return scene;
}

int runApplication(
    const reg::app::CommandLineOptions& options) {
        reg::platform::SDLPlatform platform;
        reg::diagnostics::FrameTimingLogger frameTimingLog;
        reg::diagnostics::GtIngestStats gtIngestStats;
        reg::media::GtMapWorker gtMapWorker;

        SDL_Window* rawSdlWindow = platform.createVulkanWindow(
            "Reg - Raw",
            1280,
            720);

        if (!platform.placeWindowOnDisplay(
                rawSdlWindow,
                0,
                options.rawDisplay, options.reservedDisplay)) {
            std::cerr
                << "[display] raw display 0 unavailable; using window-manager placement\n";
        }

        reg::vulkan::VulkanContext vulkan(
            rawSdlWindow,
            options.validation);

        // A/B diagnostic for the visible horizontal tear during fast camera
        // motion. Keep CV/Telemetry presentation unchanged and synchronize only
        // Raw to display scanout.
        reg::vulkan::RenderWindow rawWindow(
            vulkan,
            rawSdlWindow,
            reg::vulkan::PresentPolicy::VSync);

        std::unique_ptr<reg::vulkan::RenderWindow> overlayWindow;
        std::unique_ptr<reg::vulkan::RenderWindow> telemetryWindow;

        if (options.overlayEnabled) {
            SDL_Window* overlaySdlWindow = platform.createVulkanWindow(
                "Reg - Exact CV Overlay",
                1280,
                720,
                false);

            if (!platform.placeWindowOnDisplay(
                    overlaySdlWindow,
                    1,
                    options.overlayDisplay, options.reservedDisplay)) {
                std::cerr
                    << "[display] overlay display 1 unavailable; using window-manager placement\n";
            }

            overlayWindow = std::make_unique<reg::vulkan::RenderWindow>(
                vulkan,
                overlaySdlWindow,
                reg::vulkan::PresentPolicy::Stable);
        }

        if (options.telemetryEnabled) {
            // Telemetry hosts editable ImGui controls. Unlike passive
            // CV Overlay, this window MUST be keyboard-focusable; Raw
            // receives its own U/T/NetImgui keys again when refocused.
            SDL_Window* telemetrySdlWindow =
                platform.createVulkanWindow(
                    "Reg - Telemetry",
                    1280,
                    720,
                    true);

            if (!platform.placeWindowOnDisplay(
                    telemetrySdlWindow,
                    2,
                    options.telemetryDisplay, options.reservedDisplay)) {
                std::cerr
                    << "[display] telemetry display 2 unavailable; using window-manager placement\n";
            }

            telemetryWindow =
                std::make_unique<reg::vulkan::RenderWindow>(
                    vulkan,
                    telemetrySdlWindow,
                    reg::vulkan::PresentPolicy::
                        LowLatencyTearingAllowed);
        }

        reg::media::VulkanHwDevice hwDevice(vulkan);

        reg::media::RtspDecoder decoder(
            hwDevice.ref(),
            reg::media::RtspDecoderConfig{
                .url = options.rtspUrl,
                .maxDelayUs = options.maxDelayUs,
                .reorderQueueSize = options.reorderQueueSize,
                .extraHwFrames = options.extraHwFrames,
            });

        auto vtrCatalogPath=std::filesystem::u8path(options.vtrCatalog);
        if(options.vtrSession){
            vtrCatalogPath=std::filesystem::absolute(vtrCatalogPath).lexically_normal();
            // The installed default is allowed to be seeded; custom missing
            // catalogues fail closed rather than silently using another hash.
            if(options.vtrCatalog=="config/vtr.toml"||
                (SDL_GetBasePath()&&vtrCatalogPath==(std::filesystem::u8path(SDL_GetBasePath())/"config/vtr.toml").lexically_normal()))
                reg::vtr::seedFactoryCatalog(vtrCatalogPath);
        }
        const auto vtrCatalogBytes=options.vtrSession?reg::vtr::readCatalogBytes(vtrCatalogPath):std::string{};
        std::unique_ptr<reg::recorder::BlackboxRecorder>
            blackboxRecorder;

        if (options.recorderEnabled) {
            blackboxRecorder =
                std::make_unique<
                    reg::recorder::BlackboxRecorder>(
                    reg::recorder::BlackboxRecorderConfig{
                        .writer =
                            reg::recorder::SegmentWriterConfig{
                                .directory =
                                    options.recordDirectory,
                                .targetSegmentDuration =
                                    std::chrono::milliseconds{
                                        options.recordSegmentMs},
                                .retention =
                                    std::chrono::seconds{
                                        options.recordRetentionSeconds},
                            },
                        .metadataJournal =
                            reg::recorder::MetadataJournalConfig{
                                .directory =
                                    options.recordDirectory,
                                .targetSegmentDuration =
                                    std::chrono::milliseconds{
                                        options.recordSegmentMs},
                                .retention =
                                    std::chrono::seconds{
                                        options.recordRetentionSeconds},
                            },
                        .queueCapacity =
                            static_cast<std::size_t>(
                                options.recordQueueCapacity),
                        .vtrCatalogBytes=vtrCatalogBytes,
                    });
        }

        std::unique_ptr<reg::recorder::GtAuJournal> benchmarkAuJournal;
        if (options.gtCapturePolicy ==
                reg::app::GtCapturePolicy::Benchmark) {
            // A fresh non-rolling, byte-exact archive per process/test run.
            const auto fileName = "reg-gt-benchmark-" +
                std::to_string(steadyNowNs()) + ".rgau";
            benchmarkAuJournal = std::make_unique<reg::recorder::GtAuJournal>(
                reg::recorder::GtAuJournalConfig{
                    .path = std::filesystem::path(options.recordDirectory) /
                             fileName,
                });
        }

        reg::video::RawFrameMailbox rawMailbox;
        reg::render::GtOverlayBuilder gtOverlayBuilder;
        reg::video::OverlayFrameBuffer overlayFrames(
            std::chrono::milliseconds{options.overlayDelayMs},
            64);
        reg::metadata::MetadataStore metadataStore(512);
        std::optional<reg::vtr::Catalog> vtrCatalog;
        std::unique_ptr<reg::vtr::UdpInput> vtrInput;
        if(options.vtrSession&&(options.overlayEnabled||options.telemetryEnabled||options.recorderEnabled)){
            vtrCatalog=reg::vtr::parseCatalog(vtrCatalogBytes,vtrCatalogPath);
            vtrInput=std::make_unique<reg::vtr::UdpInput>(
                options.metadataBindAddress,options.metadataPort,*vtrCatalog,options.vtrSession);
        }
        reg::video::FrameSynchronizer synchronizer=vtrInput
            ?reg::video::FrameSynchronizer(overlayFrames,vtrInput->store())
            :reg::video::FrameSynchronizer(overlayFrames,metadataStore);
        const auto clearMetadata=[&]{
            if(vtrInput)vtrInput->store().clear();else metadataStore.clear();
        };

        reg::vulkan::VideoRenderer rawRenderer(vulkan, true);
        auto rawSignalRenderer =
            std::make_unique<reg::render::ImGuiOverlayRenderer>(
                vulkan,
                rawWindow.swapchain());
        std::unique_ptr<reg::vulkan::VideoRenderer> overlayRenderer;
        std::unique_ptr<reg::render::ImGuiOverlayRenderer>
            overlaySceneRenderer;
        std::unique_ptr<reg::render::ImGuiTelemetryRenderer>
            telemetryRenderer;

        reg::telemetry::TelemetryModel telemetryModel(
            std::chrono::minutes{5},
            std::chrono::milliseconds{250},
            4096);
        telemetryModel.log(
            reg::telemetry::Severity::Info,
            "Application started");

        // This service is opt-in and never reads the Vulkan/decoder/CV
        // hot path. Its own sampler copies only previously published Reg
        // counters, while the HTTP workers read an immutable cached DTO.
        std::unique_ptr<reg::diagnostics::api::runtime::DiagnosticRuntime>
            diagnosticRuntime;
        if (options.diagnosticApiEnabled) {
            try {
                diagnosticRuntime = std::make_unique<
                    reg::diagnostics::api::runtime::DiagnosticRuntime>(
                        telemetryModel, options.diagnosticApiPort);
                diagnosticRuntime->start();
                std::cout << "[diagnostic-api] listening on 127.0.0.1:"
                          << diagnosticRuntime->boundPort() << '\n';
            } catch (const std::exception& error) {
                std::cerr << "[diagnostic-api] disabled after startup error: "
                          << error.what() << '\n';
                telemetryModel.log(
                    reg::telemetry::Severity::Warning,
                    "Diagnostic API listener unavailable");
                diagnosticRuntime.reset();
            }
        }

        reg::metadata::TrackHistory trackHistory(
            std::chrono::seconds{5},
            1024);
        reg::render::TargetOverlayBuilder overlayBuilder;

        if (options.overlayEnabled) {
            // Construct after the decoder so renderer-owned VkImageViews are
            // destroyed before FFmpeg releases its hardware-frame pool.
            overlayRenderer =
                std::make_unique<reg::vulkan::VideoRenderer>(vulkan);

            overlaySceneRenderer =
                std::make_unique<
                    reg::render::ImGuiOverlayRenderer>(
                        vulkan,
                        overlayWindow->swapchain());
        }

        if (options.telemetryEnabled) {
            telemetryRenderer =
                std::make_unique<
                    reg::render::ImGuiTelemetryRenderer>(
                        vulkan,
                        telemetryWindow->swapchain(),options.vtrSession?vtrCatalogPath:std::filesystem::path{});
        }

        reg::diagnostics::ExactSyncDiagnostics exactSyncDiagnostics;
        std::atomic<std::int64_t> lastAcceptedMetadataNs{0};

        std::unique_ptr<reg::metadata::MetadataReceiver> metadataReceiver;
        // Temporary mutually exclusive legacy baseline during cutover.
        if (!vtrInput && (options.overlayEnabled || options.telemetryEnabled)) {
            metadataReceiver =
                std::make_unique<reg::metadata::MetadataReceiver>(
                    metadataStore,
                    reg::metadata::MetadataReceiverConfig{
                        .bindAddress = options.metadataBindAddress,
                        .port = options.metadataPort,
                        .receiveTimeoutMs = 100,
                    },
                    [&](reg::metadata::FrameMetadata metadata) {
                        // This callback only runs for valid CVM1 snapshots that
                        // were accepted into the exact-key store. Duplicates do
                        // not artificially keep the CV signal watchdog alive.
                        lastAcceptedMetadataNs.store(
                            steadyNowNs(),
                            std::memory_order_release);
                        exactSyncDiagnostics.metadataAccepted(metadata);
                        telemetryModel.observeCvForGt(metadata);

                        if (blackboxRecorder) {
                            static_cast<void>(
                                blackboxRecorder->submitMetadata(
                                    std::move(metadata)));
                        }
                    });
        }

        std::atomic_uint64_t vtrAccepted{0},vtrTargets{0},vtrStoreDuplicates{0},vtrStoreRejected{0},
            vtrSequenceGaps{0},vtrOutOfOrder{0};
        const auto readReceiverStats=[&] {
            if(metadataReceiver)return metadataReceiver->stats();
            reg::metadata::MetadataReceiverStats result{};
            if(vtrInput){
                const auto s=vtrInput->stats();
                result.packetsReceived=s.datagrams;
                result.packetsInvalid=s.invalid+s.foreignSession+s.conflict+vtrStoreRejected.load();
                result.framesDecoded=s.completed;result.framesAccepted=vtrAccepted.load();
                result.targetsAccepted=vtrTargets.load();
                result.packetDuplicates=s.duplicate;result.frameDuplicates=vtrStoreDuplicates.load();
                result.sequenceGaps=vtrSequenceGaps.load();result.packetsOutOfOrder=vtrOutOfOrder.load();
                result.storeEvictions=vtrInput->store().evictions();
            }
            return result;
        };
        std::atomic_uint64_t demuxedVideoPackets{0};
        std::atomic_uint64_t decodedFrames{0};
        std::atomic_uint64_t identityPresentFrames{0};
        std::atomic_uint64_t identityMissingFrames{0};
        std::atomic_uint64_t identityNonMonotonicFrames{0};
        std::atomic_uint64_t identityEpochChanges{0};
        std::atomic_uint64_t rawPresentedFrames{0};
        std::atomic_uint64_t overlayPresentedFrames{0};
        std::atomic_uint64_t overlayMissingIdentity{0};
        std::atomic_uint64_t overlayBufferEvictions{0};
        std::atomic_uint64_t overlayMissingMetadataDrops{0};
        std::atomic<std::int64_t> lastDecodedFrameNs{0};

        std::atomic_bool shutdownRequested{false};
        std::atomic_bool decoderFinished{false};
        std::atomic_bool decoderConnected{false};
        std::atomic_bool metadataFailed{false};

        std::atomic_uint64_t decoderSessionGeneration{0};
        std::atomic_uint64_t decoderReconnects{0};
        std::atomic_uint64_t decoderCleanupRequest{0};
        std::atomic_uint64_t decoderCleanupAck{0};

        std::mutex cleanupMutex;
        std::condition_variable cleanupCondition;

        std::mutex errorMutex;
        std::string lastDecoderError;
        std::exception_ptr metadataError;

        std::mutex identityMutex;
        std::optional<reg::media::FrameKey> lastIdentity;

        std::jthread decodeThread([&] {
            int reconnectDelayMs =
                options.reconnectInitialMs;

            while (!shutdownRequested.load(
                std::memory_order_acquire)) {
                bool sessionOpened = false;

                try {
                    decoder.run(
                        reg::media::RtspDecoderCallbacks{
                            .onStreamOpened =
                                [&](reg::media::VideoStreamDescriptorPtr descriptor) {
                                    // The new session owns a fresh stream identity
                                    // domain. Remove stale frame/metadata state before
                                    // any frame from this session can be published.
                                    rawMailbox.clear();
                                    reg::app::gPresentedGtStatus.store(
                                        reg::media::GtStatus::Missing,
                                        std::memory_order_relaxed);
                                    overlayFrames.clear();
                                    clearMetadata();
                                    telemetryModel.resetGtRanges();
                                    gtMapWorker.reset();
                                    exactSyncDiagnostics.clearPending();
                                    lastDecodedFrameNs.store(
                                        0,
                                        std::memory_order_release);
                                    lastAcceptedMetadataNs.store(
                                        0,
                                        std::memory_order_release);

                                    const AVRational timingTimeBase =
                                        descriptor->timeBase();
                                    frameTimingLog.beginSession(
                                        timingTimeBase.num,
                                        timingTimeBase.den);

                                    if (blackboxRecorder) {
                                        blackboxRecorder->configure(
                                            std::move(descriptor));
                                    }

                                    sessionOpened = true;
                                    reconnectDelayMs =
                                        options.reconnectInitialMs;

                                    decoderConnected.store(
                                        true,
                                        std::memory_order_release);

                                    decoderSessionGeneration.fetch_add(
                                        1,
                                        std::memory_order_acq_rel);

                                    telemetryModel.log(
                                        reg::telemetry::Severity::Info,
                                        "RTSP session opened");

                                    std::cout
                                        << "[watchdog] RTSP session opened\n";
                                },
                            .onCompressedPacket =
                                [&](reg::media::CompressedVideoPacketPtr packet) {
                                    demuxedVideoPackets.fetch_add(1U, std::memory_order_relaxed);
                                    frameTimingLog.logPacket(*packet);
                                    if (benchmarkAuJournal) {
                                        // Reference-counted AVPacket: no payload copy
                                        // or file I/O in the decoder callback.
                                        static_cast<void>(
                                            benchmarkAuJournal->submit(
                                                packet,
                                                decoderSessionGeneration.load(
                                                    std::memory_order_relaxed)));
                                    }

                                    if (blackboxRecorder) {
                                        static_cast<void>(
                                            blackboxRecorder->submit(
                                                std::move(packet)));
                                    }
                                },
                            .onGtParts =
                                [&](std::shared_ptr<const reg::media::FrameGtParts> parts) {
                                    // Queue compressed maps before hardware
                                    // video decode so both paths can overlap.
                                    static_cast<void>(gtMapWorker.submit(std::move(parts)));
                                },
                            .onFrame =
                                [&](reg::video::VideoFramePtr frame) {
                                    const auto identity =
                                        frame->identity();

                                    bool identityViolation = false;

                                    if (identity) {
                                        exactSyncDiagnostics.videoDecoded(identity->key);
                                        identityPresentFrames.fetch_add(
                                            1,
                                            std::memory_order_relaxed);

                                        {
                                            std::scoped_lock lock(
                                                identityMutex);

                                            if (lastIdentity) {
                                                if (lastIdentity->streamEpoch ==
                                                    identity->key.streamEpoch) {
                                                    if (identity->key.frameId <=
                                                        lastIdentity->frameId) {
                                                        identityNonMonotonicFrames.fetch_add(
                                                            1,
                                                            std::memory_order_relaxed);
                                                        identityViolation = true;
                                                    }
                                                } else {
                                                    identityEpochChanges.fetch_add(
                                                        1,
                                                        std::memory_order_relaxed);
                                                }
                                            }

                                            lastIdentity = identity->key;
                                        }
                                    } else {
                                        identityMissingFrames.fetch_add(
                                            1,
                                            std::memory_order_relaxed);
                                        identityViolation = true;
                                    }

                                    lastDecodedFrameNs.store(
                                        steadyNowNs(),
                                        std::memory_order_release);
                                    reg::app::observeGt(frame->gt().status);
                                    gtIngestStats.observe(frame->gt());
                                    gtIngestStats.observeMaps(frame->allGt());
                                    telemetryModel.observeGtRange(
                                        frame->gt(), frame->decodedAt());
                                    rawMailbox.publish(frame);

                                    if (options.overlayEnabled) {
                                        const auto pushResult =
                                            overlayFrames.push(frame);

                                        if (pushResult ==
                                            reg::video::OverlayPushResult::
                                                MissingIdentity) {
                                            overlayMissingIdentity.fetch_add(
                                                1,
                                                std::memory_order_relaxed);
                                        } else if (
                                            pushResult ==
                                            reg::video::OverlayPushResult::
                                                EvictedOldest) {
                                            overlayBufferEvictions.fetch_add(
                                                1,
                                                std::memory_order_relaxed);
                                        }
                                    }

                                    const auto count =
                                        decodedFrames.fetch_add(
                                            1,
                                            std::memory_order_relaxed) +
                                        1;

                                    frameTimingLog.logDecodedFrame(
                                        *frame,
                                        count);

                                    if (count == 1 ||
                                        count % 120 == 0) {
                                        std::cout
                                            << "[decoder] frame="
                                            << count
                                            << " size="
                                            << frame->width()
                                            << 'x'
                                            << frame->height();

                                        if (identity) {
                                            std::cout
                                                << " epoch="
                                                << identity->key.streamEpoch
                                                << " source_frame="
                                                << identity->key.frameId;
                                        } else {
                                            std::cout
                                                << " sei_frame_id=absent";
                                        }

                                        std::cout << '\n';
                                    }

                                    if (options.requireFrameIdentity &&
                                        identityViolation) {
                                        shutdownRequested.store(
                                            true,
                                            std::memory_order_release);
                                        decoder.requestStop();
                                    }

                                    if (options.identityProbeFrames > 0 &&
                                        count >=
                                            options.identityProbeFrames) {
                                        shutdownRequested.store(
                                            true,
                                            std::memory_order_release);
                                        decoder.requestStop();
                                    }
                                },
                        });

                    decoderConnected.store(
                        false,
                        std::memory_order_release);

                    if (shutdownRequested.load(
                            std::memory_order_acquire)) {
                        break;
                    }

                    {
                        std::scoped_lock lock(errorMutex);
                        lastDecoderError =
                            "RTSP decoder session ended unexpectedly";
                    }

                    telemetryModel.log(
                        reg::telemetry::Severity::Warning,
                        "RTSP decoder session ended unexpectedly");
                } catch (const std::exception& error) {
                    decoderConnected.store(
                        false,
                        std::memory_order_release);

                    if (shutdownRequested.load(
                            std::memory_order_acquire)) {
                        break;
                    }

                    {
                        std::scoped_lock lock(errorMutex);
                        lastDecoderError = error.what();
                    }

                    telemetryModel.log(
                        reg::telemetry::Severity::Warning,
                        std::string("RTSP session failed: ") +
                            error.what());

                    std::cerr
                        << "[watchdog] RTSP session failed: "
                        << error.what()
                        << '\n';
                } catch (...) {
                    decoderConnected.store(
                        false,
                        std::memory_order_release);

                    if (shutdownRequested.load(
                            std::memory_order_acquire)) {
                        break;
                    }

                    {
                        std::scoped_lock lock(errorMutex);
                        lastDecoderError =
                            "unknown RTSP decoder failure";
                    }

                    telemetryModel.log(
                        reg::telemetry::Severity::Error,
                        "RTSP session failed: unknown error");

                    std::cerr
                        << "[watchdog] RTSP session failed: unknown error\n";
                }

                if (shutdownRequested.load(
                        std::memory_order_acquire)) {
                    break;
                }

                if (sessionOpened) {
                    const std::uint64_t cleanupToken =
                        decoderCleanupRequest.fetch_add(
                            1,
                            std::memory_order_acq_rel) +
                        1;

                    std::unique_lock cleanupLock(
                        cleanupMutex);

                    cleanupCondition.wait(
                        cleanupLock,
                        [&] {
                            return shutdownRequested.load(
                                       std::memory_order_acquire) ||
                                   decoderCleanupAck.load(
                                       std::memory_order_acquire) >=
                                       cleanupToken;
                        });

                    if (shutdownRequested.load(
                            std::memory_order_acquire)) {
                        break;
                    }
                }

                const auto reconnectNumber =
                    decoderReconnects.fetch_add(
                        1,
                        std::memory_order_relaxed) +
                    1;

                telemetryModel.log(
                    reg::telemetry::Severity::Info,
                    std::string("RTSP reconnect attempt ") +
                        std::to_string(reconnectNumber) +
                        " after " +
                        std::to_string(reconnectDelayMs) +
                        " ms");

                std::cerr
                    << "[watchdog] reconnect="
                    << reconnectNumber
                    << " delay_ms="
                    << reconnectDelayMs
                    << '\n';

                constexpr int sleepQuantumMs = 25;
                int sleptMs = 0;

                while (sleptMs < reconnectDelayMs &&
                       !shutdownRequested.load(
                           std::memory_order_acquire)) {
                    const int remaining =
                        reconnectDelayMs - sleptMs;
                    const int step =
                        std::min(
                            remaining,
                            sleepQuantumMs);

                    std::this_thread::sleep_for(
                        std::chrono::milliseconds{step});
                    sleptMs += step;
                }

                if (!sessionOpened) {
                    reconnectDelayMs =
                        std::min(
                            reconnectDelayMs * 2,
                            options.reconnectMaxMs);
                }
            }

            decoderConnected.store(
                false,
                std::memory_order_release);

            decoderFinished.store(
                true,
                std::memory_order_release);
        });

        std::jthread metadataThread;
        if (metadataReceiver||vtrInput) {
            metadataThread = std::jthread([&](std::stop_token stop) {
                try {
                    if(vtrInput){
                        reg::metadata::PacketSequenceTracker sequences;
                        while(!stop.stop_requested()&&!shutdownRequested.load(std::memory_order_acquire)){
                            reg::vtr::FramePtr accepted;
                            const auto status=vtrInput->poll(&accepted);
                            if(!status)continue;
                            if(*status==reg::vtr::StoreResult::Duplicate){++vtrStoreDuplicates;continue;}
                            if(!accepted){++vtrStoreRejected;continue;}
                            if(*status==reg::vtr::StoreResult::Augmented){
                                if(blackboxRecorder)blackboxRecorder->submitVtr(accepted);
                                continue; // same analytical observations, not a second CV frame
                            }
                            const auto seq=sequences.observe(accepted->sequence);
                            vtrSequenceGaps.fetch_add(seq.missingBefore);
                            if(seq.outOfOrder)++vtrOutOfOrder;
                            ++vtrAccepted;
                            const auto count=reg::vtr::benchmarkObservations(*accepted,*vtrCatalog).size();
                            vtrTargets.fetch_add(count);
                            lastAcceptedMetadataNs.store(steadyNowNs(),std::memory_order_release);
                            exactSyncDiagnostics.metadataAccepted(accepted->scene.key,accepted->receivedAt,count);
                            telemetryModel.observeVtrForGt(*accepted,*vtrCatalog);
                            if(blackboxRecorder)blackboxRecorder->submitVtr(accepted);
                        }
                    }else metadataReceiver->run();
                } catch (...) {
                    const std::exception_ptr error =
                        std::current_exception();

                    {
                        std::scoped_lock lock(errorMutex);
                        metadataError = error;
                    }

                    std::string message =
                        "Metadata receiver failed";

                    try {
                        if (error) {
                            std::rethrow_exception(error);
                        }
                    } catch (const std::exception& exception) {
                        message += ": ";
                        message += exception.what();
                    } catch (...) {
                        message += ": unknown error";
                    }

                    telemetryModel.log(
                        reg::telemetry::Severity::Error,
                        std::move(message));

                    metadataFailed.store(
                        true,
                        std::memory_order_release);
                }
            });
        }

        const auto stopAndJoin = [&] {
            if (diagnosticRuntime) {
                diagnosticRuntime->stop();
            }
            shutdownRequested.store(
                true,
                std::memory_order_release);

            decoder.requestStop();
            cleanupCondition.notify_all();

            if (metadataReceiver) {
                metadataReceiver->requestStop();
            }

            if (decodeThread.joinable()) {
                decodeThread.join();
            }
            if (metadataThread.joinable()) {
                metadataThread.join();
            }

            if (blackboxRecorder) {
                blackboxRecorder->stop();
            }
            if (benchmarkAuJournal) {
                benchmarkAuJournal->stop();
            }
        };

        reg::video::VideoFramePtr lastRawPresented;
        // Never present an encoded GT frame before its own AU result has had
        // a small chance to finish. This does not block RTSP/decode threads.
        reg::video::VideoFramePtr rawGtWaitingFrame;
        std::chrono::steady_clock::time_point rawGtWaitSince{};
        std::uint64_t gtAttachedReady{0},gtDeferred{0},gtWaitTimedOut{0};
        std::uint64_t rawRenderNotReadyAttempts{0};
        double rawRenderAttemptTotalMs{0.0};
        std::optional<reg::video::SynchronizedFrame>
            pendingOverlayFrame;
        std::uint64_t observedSessionGeneration{0};
        bool recorderFailureLogged{false};
        bool gtBenchmarkLossLogged{false};
        bool gtBenchmarkLossObserved{false};
        bool videoSignalStateInitialized{false};
        bool previousVideoSignalPresent{false};
        bool cvSignalStateInitialized{false};
        bool previousCvSignalPresent{false};
        auto nextTelemetryRenderAt =
            std::chrono::steady_clock::now();
        auto nextDiagnosticCountersAt =
            std::chrono::steady_clock::now();
        auto nextNoSignalRenderAt =
            std::chrono::steady_clock::now();

        bool rawSurfaceRecoveryPending{false};
        bool overlaySurfaceRecoveryPending{false};
        bool telemetrySurfaceRecoveryPending{false};

        auto nextRawSurfaceRecovery =
            std::chrono::steady_clock::time_point{};
        auto nextOverlaySurfaceRecovery =
            std::chrono::steady_clock::time_point{};
        auto nextTelemetrySurfaceRecovery =
            std::chrono::steady_clock::time_point{};

        try {
            while (!decoderFinished.load(
                std::memory_order_acquire)) {
                if (gStopSignal != 0 || platform.pollQuitRequested()) {
                    break;
                }
                // One style configuration for Overlay and GT chart markers.
                if(!vtrInput)reg::render::cvm1::refreshConfig();

                if (platform.takeRawScreenshotRequested()) {
                    const auto path =
                        makeScreenshotPath("raw");

                    if (rawRenderer.requestScreenshot(
                            path)) {
                        telemetryModel.log(
                            reg::telemetry::Severity::Info,
                            std::string("Raw screenshot requested: ") +
                                path.string());
                    } else {
                        telemetryModel.log(
                            reg::telemetry::Severity::Warning,
                            "Raw screenshot request ignored because one is already pending");
                    }
                }

                if (platform.takeOverlayScreenshotRequested()) {
                    if (overlayRenderer) {
                        const auto path =
                            makeScreenshotPath(
                                "overlay");

                        if (overlayRenderer->requestScreenshot(
                                path)) {
                            telemetryModel.log(
                                reg::telemetry::Severity::Info,
                                std::string("Overlay screenshot requested: ") +
                                    path.string());
                        } else {
                            telemetryModel.log(
                                reg::telemetry::Severity::Warning,
                                "Overlay screenshot request ignored because one is already pending");
                        }
                    } else {
                        telemetryModel.log(
                            reg::telemetry::Severity::Warning,
                            "Overlay screenshot requested while Overlay output is disabled");
                    }
                }

                if (metadataFailed.load(
                        std::memory_order_acquire)) {
                    break;
                }

                const auto loopNow =
                    std::chrono::steady_clock::now();

                const bool displayTopologyChanged =
                    platform.takeDisplayTopologyChanged();

                if (displayTopologyChanged) {
                    telemetryModel.log(
                        reg::telemetry::Severity::Info,
                        "Display topology changed");

                    static_cast<void>(
                        platform.placeWindowOnDisplay(
                            rawWindow.sdlWindow(),
                            0, options.rawDisplay, options.reservedDisplay));

                    if (overlayWindow) {
                        static_cast<void>(
                            platform.placeWindowOnDisplay(
                                overlayWindow->sdlWindow(),
                                1, options.overlayDisplay, options.reservedDisplay));
                    }

                    if (telemetryWindow) {
                        static_cast<void>(
                            platform.placeWindowOnDisplay(
                                telemetryWindow->sdlWindow(),
                                2, options.telemetryDisplay, options.reservedDisplay));
                    }

                    nextRawSurfaceRecovery = loopNow;
                    nextOverlaySurfaceRecovery = loopNow;
                    nextTelemetrySurfaceRecovery = loopNow;
                }

                const auto recoverWindow =
                    [&](reg::vulkan::RenderWindow& window,
                        bool& pending,
                        std::chrono::steady_clock::time_point& nextAttempt,
                        const char* name) {
                        if (!pending &&
                            window.available()) {
                            return false;
                        }

                        if (loopNow < nextAttempt) {
                            return false;
                        }

                        if (window.recoverSurface()) {
                            pending = false;
                            telemetryModel.log(
                                reg::telemetry::Severity::Info,
                                std::string(name) +
                                    " Vulkan surface recovered");
                            return true;
                        }

                        pending = true;
                        nextAttempt =
                            loopNow +
                            std::chrono::milliseconds{500};
                        return false;
                    };

                static_cast<void>(
                    recoverWindow(
                        rawWindow,
                        rawSurfaceRecoveryPending,
                        nextRawSurfaceRecovery,
                        "Raw"));

                if (overlayWindow) {
                    static_cast<void>(
                        recoverWindow(
                            *overlayWindow,
                            overlaySurfaceRecoveryPending,
                            nextOverlaySurfaceRecovery,
                            "Overlay"));
                }

                if (telemetryWindow) {
                    static_cast<void>(
                        recoverWindow(
                            *telemetryWindow,
                            telemetrySurfaceRecoveryPending,
                            nextTelemetrySurfaceRecovery,
                            "Telemetry"));
                }

                bool didWork = false;

                const std::uint64_t cleanupRequest =
                    decoderCleanupRequest.load(
                        std::memory_order_acquire);

                if (cleanupRequest >
                    decoderCleanupAck.load(
                        std::memory_order_acquire)) {
                    // No new decoder session is allowed to open until this
                    // render-thread cleanup is acknowledged.
                    rawMailbox.clear();
                    overlayFrames.clear();
                    clearMetadata();
                    exactSyncDiagnostics.clearPending();
                    lastAcceptedMetadataNs.store(
                        0,
                        std::memory_order_release);

                    pendingOverlayFrame.reset();
                    lastRawPresented.reset();
                    rawGtWaitingFrame.reset();
                    trackHistory.clear();
                    telemetryModel.clearTargets();
                    telemetryModel.log(
                        reg::telemetry::Severity::Info,
                        "Retiring Vulkan video session resources");

                    rawRenderer.resetVideoSession();
                    if (overlayRenderer) {
                        overlayRenderer->resetVideoSession();
                    }

                    decoderCleanupAck.store(
                        cleanupRequest,
                        std::memory_order_release);
                    cleanupCondition.notify_all();
                    didWork = true;
                }

                const std::uint64_t sessionGeneration =
                    decoderSessionGeneration.load(
                        std::memory_order_acquire);

                if (sessionGeneration !=
                    observedSessionGeneration) {
                    observedSessionGeneration =
                        sessionGeneration;
                    pendingOverlayFrame.reset();
                    lastRawPresented.reset();
                    rawGtWaitingFrame.reset();
                    trackHistory.clear();
                    telemetryModel.clearTargets();
                    didWork = true;
                }

                const std::int64_t nowNs = steadyNowNs();
                const std::int64_t lastFrameNs =
                    lastDecodedFrameNs.load(std::memory_order_acquire);
                const std::int64_t lastMetadataNs =
                    lastAcceptedMetadataNs.load(std::memory_order_acquire);
                const std::uint64_t frameAgeMs =
                    signalAgeMs(lastFrameNs, nowNs);
                const std::uint64_t cvPacketAgeMs =
                    signalAgeMs(lastMetadataNs, nowNs);
                const bool signalPresent =
                    decoderConnected.load(std::memory_order_acquire) &&
                    lastFrameNs > 0 &&
                    frameAgeMs <= static_cast<std::uint64_t>(
                        kVideoSignalStaleAfter.count());
                const bool cvSignalPresent =
                    options.overlayEnabled &&
                    signalPresent &&
                    lastMetadataNs > 0 &&
                    cvPacketAgeMs <= static_cast<std::uint64_t>(
                        kCvSignalStaleAfter.count());

                if (!videoSignalStateInitialized ||
                    signalPresent != previousVideoSignalPresent) {
                    videoSignalStateInitialized = true;
                    previousVideoSignalPresent = signalPresent;
                    nextNoSignalRenderAt = loopNow;

                    if (signalPresent) {
                        telemetryModel.log(
                            reg::telemetry::Severity::Info,
                            "Video signal restored");
                    } else {
                        rawMailbox.clear();
                        overlayFrames.clear();
                        clearMetadata();
                        exactSyncDiagnostics.clearPending();
                        pendingOverlayFrame.reset();
                        lastRawPresented.reset();
                        rawGtWaitingFrame.reset();
                        trackHistory.clear();
                        telemetryModel.clearTargets();
                        telemetryModel.log(
                            reg::telemetry::Severity::Warning,
                            "NO SIGNAL: decoded video is not arriving");
                    }
                }

                if (options.overlayEnabled &&
                    (!cvSignalStateInitialized ||
                     cvSignalPresent != previousCvSignalPresent)) {
                    cvSignalStateInitialized = true;
                    previousCvSignalPresent = cvSignalPresent;
                    nextNoSignalRenderAt = loopNow;

                    if (cvSignalPresent) {
                        telemetryModel.log(
                            reg::telemetry::Severity::Info,
                            "CV / Jetson signal restored");
                    } else if (signalPresent) {
                        overlayFrames.clear();
                        clearMetadata();
                        exactSyncDiagnostics.clearPending();
                        pendingOverlayFrame.reset();
                        trackHistory.clear();
                        telemetryModel.clearTargets();
                        telemetryModel.log(
                            reg::telemetry::Severity::Warning,
                            "NO SIGNAL: CV metadata is not arriving");
                    }
                }

                if (!signalPresent) {
                    reg::app::gPresentedGtStatus.store(
                        reg::media::GtStatus::Missing,
                        std::memory_order_relaxed);
                    if (loopNow >= nextNoSignalRenderAt) {
                        if (rawWindow.available()) {
                            try {
                                rawSignalRenderer->prepareNoSignal(
                                    rawWindow.swapchain());
                                if (rawRenderer.renderBlank(
                                        rawWindow.swapchain(),
                                        rawSignalRenderer.get())) {
                                    didWork = true;
                                }
                            } catch (const reg::vulkan::SurfaceLostError& error) {
                                rawSurfaceRecoveryPending = true;
                                nextRawSurfaceRecovery = loopNow;
                                telemetryModel.log(
                                    reg::telemetry::Severity::Warning,
                                    std::string("Raw surface lost: ") +
                                        error.what());
                            }
                        }

                        if (options.overlayEnabled &&
                            overlayWindow &&
                            overlayWindow->available() &&
                            overlayRenderer &&
                            overlaySceneRenderer) {
                            try {
                                overlaySceneRenderer->prepareNoSignal(
                                    overlayWindow->swapchain());
                                if (overlayRenderer->renderBlank(
                                        overlayWindow->swapchain(),
                                        overlaySceneRenderer.get())) {
                                    didWork = true;
                                }
                            } catch (const reg::vulkan::SurfaceLostError& error) {
                                overlaySurfaceRecoveryPending = true;
                                nextOverlaySurfaceRecovery = loopNow;
                                telemetryModel.log(
                                    reg::telemetry::Severity::Warning,
                                    std::string("Overlay surface lost: ") +
                                        error.what());
                            }
                        }

                        nextNoSignalRenderAt =
                            loopNow + kNoSignalRefreshInterval;
                    }
                } else {
                    const auto latest = rawMailbox.latest();
                    bool deferRawForGt = false;
                    if(latest && latest!=lastRawPresented &&
                       rawWindow.available()) {
                        const auto& parts=latest->allGt();
                        const bool requestedEncoded=
                            (reg::app::showGtSky() &&
                             parts.sky.status==reg::media::GtMapStatus::Encoded) ||
                            (reg::app::showGtDepth() &&
                             parts.depth.status==reg::media::GtMapStatus::Encoded);
                        if(requestedEncoded && parts.decodedMaps &&
                           !parts.decodedMaps->ready.load(std::memory_order_acquire)) {
                            if(rawGtWaitingFrame!=latest) {
                                rawGtWaitingFrame=latest;
                                rawGtWaitSince=loopNow;
                            }
                            if(loopNow-rawGtWaitSince<
                               std::chrono::milliseconds{8}) {
                                deferRawForGt=true;
                                ++gtDeferred;
                            } else {
                                ++gtWaitTimedOut;
                                rawGtWaitingFrame.reset();
                            }
                        } else {
                            rawGtWaitingFrame.reset();
                        }
                    } else if(!latest || latest==lastRawPresented) {
                        rawGtWaitingFrame.reset();
                    }
                    if (latest &&
                        latest != lastRawPresented &&
                        rawWindow.available() &&
                        !deferRawForGt) {
                        try {
                            const auto renderBegin =
                                std::chrono::steady_clock::now();
                            auto identityScene =
                                makeFrameIdentityDiagnosticScene(
                                    *latest,
                                    rawWindow.swapchain().extent());
                            if (reg::app::showGtBoxes() &&
                                latest->gt().status == reg::media::GtStatus::Ready) {
                                auto gtScene = gtOverlayBuilder.build(
                                    latest->gt(),
                                    rawWindow.swapchain().extent().width,
                                    rawWindow.swapchain().extent().height,
                                    reg::app::showGtIds(),
                                    reg::app::showGtRanges());
                                identityScene.primitives.insert(
                                    identityScene.primitives.end(),
                                    std::make_move_iterator(gtScene.primitives.begin()),
                                    std::make_move_iterator(gtScene.primitives.end()));
                            }
                            rawSignalRenderer->prepare(
                                identityScene,
                                rawWindow.swapchain());

                            // The asynchronous worker may be late: never
                            // reuse a map from another FrameKey or timestamp.
                            std::shared_ptr<const reg::media::GtDecodedBundle> gtMaps;
                            reg::vulkan::GtMapStyle mapStyle{
                                .sky=reg::app::showGtSky(),
                                .depth=reg::app::showGtDepth(),
                                .skySmooth=reg::app::gGtSkySmooth.load(),
                                .depthSmooth=reg::app::gGtDepthSmooth.load(),
                                .skyOpacity=reg::app::gGtSkyOpacity.load(),
                                .depthOpacity=reg::app::gGtDepthOpacity.load(),
                                .nearM=reg::app::gGtDepthNearM.load(),
                                .farM=reg::app::gGtDepthFarM.load(),
                            };
                            if (mapStyle.sky || mapStyle.depth) {
                                if (const auto id=latest->identity()) {
                                    // Prefer the immutable decoded result
                                    // attached to this exact compressed AU.
                                    // It survives arbitrary eviction of the
                                    // worker's bounded global frame cache.
                                    const auto parts=latest->gtParts();
                                    if(parts->decodedMaps) {
                                        gtMaps=parts->decodedMaps->ready.load(
                                            std::memory_order_acquire);
                                        if(gtMaps)++gtAttachedReady;
                                    } else {
                                        gtMaps=gtMapWorker.find(id->key);
                                    }
                                    if (gtMaps) {
                                        const auto selected=reg::media::selectGtDisplayLayers(
                                            latest->allGt(),*gtMaps,
                                            latest->width(),latest->height(),
                                            mapStyle.sky,mapStyle.depth);
                                        mapStyle.sky=selected.sky;
                                        mapStyle.depth=selected.depth;
                                        if (!selected.sky && !selected.depth)
                                            gtMaps.reset();
                                    }
                                }
                            }
                            const bool renderSucceeded =
                                rawRenderer.renderRaw(
                                    latest,
                                    rawWindow.swapchain(),
                                    rawSignalRenderer.get(),
                                    gtMaps,
                                    mapStyle);
                            const auto renderEnd =
                                std::chrono::steady_clock::now();
                            const double renderAttemptMs =
                                std::chrono::duration<double, std::milli>(
                                    renderEnd - renderBegin)
                                    .count();
                            rawRenderAttemptTotalMs +=
                                renderAttemptMs;

                            if (renderSucceeded) {
                                lastRawPresented = latest;
                                reg::app::gPresentedGtStatus.store(
                                    latest->gt().status,
                                    std::memory_order_relaxed);
                                reg::app::gPresentedRawWidth.store(static_cast<std::uint32_t>(latest->width()));
                                reg::app::gPresentedRawHeight.store(static_cast<std::uint32_t>(latest->height()));
                                reg::app::gPresentedSkyWidth.store(latest->skyGt().width);
                                reg::app::gPresentedSkyHeight.store(latest->skyGt().height);
                                reg::app::gPresentedDepthWidth.store(latest->depthGt().width);
                                reg::app::gPresentedDepthHeight.store(latest->depthGt().height);
                                reg::app::gPresentedSkyStatus.store(
                                    latest->skyGt().status,std::memory_order_relaxed);
                                reg::app::gPresentedDepthStatus.store(
                                    latest->depthGt().status,std::memory_order_relaxed);
                                reg::app::gPresentedSkyMapReady.store(
                                    rawRenderer.lastGtSkyDrawn(),
                                    std::memory_order_relaxed);
                                reg::app::gPresentedDepthMapReady.store(
                                    rawRenderer.lastGtDepthDrawn(),
                                    std::memory_order_relaxed);
                                reg::app::gPresentedGtGpuError.store(
                                    rawRenderer.gtMapGpuError(),std::memory_order_relaxed);
                                didWork = true;

                                const auto count =
                                    rawPresentedFrames.fetch_add(
                                        1,
                                        std::memory_order_relaxed) +
                                    1;

                                frameTimingLog.logPresent(
                                    *latest,
                                    decodedFrames.load(
                                        std::memory_order_relaxed),
                                    count,
                                    renderBegin,
                                    renderEnd,
                                    rawRenderNotReadyAttempts,
                                    rawRenderAttemptTotalMs);

                                rawRenderNotReadyAttempts = 0;
                                rawRenderAttemptTotalMs = 0.0;

                                if (count == 1 ||
                                    count % 120 == 0) {
                                    std::cout
                                        << "[raw] presented="
                                        << count
                                        << " source="
                                        << latest->width()
                                        << 'x'
                                        << latest->height()
                                        << " output="
                                        << rawWindow.swapchain().extent().width
                                        << 'x'
                                        << rawWindow.swapchain().extent().height
                                        << '\n';
                                }
                            } else {
                                ++rawRenderNotReadyAttempts;
                            }
                        } catch (const reg::vulkan::SurfaceLostError& error) {
                            rawSurfaceRecoveryPending = true;
                            nextRawSurfaceRecovery = loopNow;
                            telemetryModel.log(
                                reg::telemetry::Severity::Warning,
                                std::string("Raw surface lost: ") +
                                    error.what());
                        }
                    }

                    if (options.overlayEnabled &&
                        overlayWindow &&
                        overlayWindow->available() &&
                        overlayRenderer &&
                        overlaySceneRenderer) {
                        if (!cvSignalPresent) {
                            if (loopNow >= nextNoSignalRenderAt) {
                                try {
                                    overlaySceneRenderer->prepareNoSignal(
                                        overlayWindow->swapchain());
                                    if (overlayRenderer->renderBlank(
                                            overlayWindow->swapchain(),
                                            overlaySceneRenderer.get())) {
                                        didWork = true;
                                    }
                                } catch (const reg::vulkan::SurfaceLostError& error) {
                                    overlaySurfaceRecoveryPending = true;
                                    nextOverlaySurfaceRecovery = loopNow;
                                    telemetryModel.log(
                                        reg::telemetry::Severity::Warning,
                                        std::string("Overlay surface lost: ") +
                                            error.what());
                                }

                                nextNoSignalRenderAt =
                                    loopNow + kNoSignalRefreshInterval;
                            }
                        } else {
                            if (!pendingOverlayFrame) {
                                // Drain a small number of expired frames per iteration.
                                // Missing metadata is an intentional drop, not a reason
                                // to stall all later exact pairs.
                                for (int attempt = 0; attempt < 8; ++attempt) {
                                    auto decision = synchronizer.next(
                                        std::chrono::steady_clock::now());

                                    if (decision.type ==
                                        reg::video::SyncDecisionType::None) {
                                        break;
                                    }

                                    if (decision.type ==
                                        reg::video::SyncDecisionType::
                                            DropMissingMetadata) {
                                        overlayMissingMetadataDrops.fetch_add(
                                            1,
                                            std::memory_order_relaxed);
                                        if (decision.droppedKey && decision.droppedDeadline) {
                                            exactSyncDiagnostics.frameDueWithoutMetadata(
                                                *decision.droppedKey,
                                                *decision.droppedDeadline);
                                        }
                                        didWork = true;
                                        continue;
                                    }

                                    if (decision.type ==
                                            reg::video::SyncDecisionType::Present &&
                                        decision.frame) {
                                        const auto& pair = *decision.frame;
                                        const auto matchedAt=std::chrono::steady_clock::now();
                                        const bool exact=pair.vtrFrame
                                            ?exactSyncDiagnostics.exactPair(pair.buffered.key,pair.vtrFrame->scene.key,
                                                pair.vtrFrame->receivedAt,reg::vtr::benchmarkObservations(*pair.vtrFrame,*vtrCatalog).size(),
                                                pair.buffered.decodedAt,pair.buffered.deadline,matchedAt)
                                            :exactSyncDiagnostics.exactPair(pair.buffered.key,*pair.metadata,
                                                pair.buffered.decodedAt,pair.buffered.deadline,matchedAt);
                                        if (!exact) {
                                            telemetryModel.log(
                                                reg::telemetry::Severity::Error,
                                                "Exact Sync: rejected mismatched video/CV keys");
                                            didWork = true;
                                            continue;
                                        }
                                        if(pair.metadata){
                                            trackHistory.update(*pair.metadata,matchedAt);
                                            telemetryModel.setTargets(*pair.metadata);
                                        }else if(pair.vtrFrame){
                                            if(!telemetryModel.setVtrTargets(*pair.vtrFrame,*vtrCatalog,pair.buffered.key)){
                                                telemetryModel.clearTargets();
                                                telemetryModel.log(reg::telemetry::Severity::Error,"VTR target snapshot rejected");
                                            }
                                        }

                                        pendingOverlayFrame =
                                            std::move(*decision.frame);
                                        break;
                                    }
                                }
                            }

                            if (pendingOverlayFrame) {
                                const auto& synchronized =
                                    *pendingOverlayFrame;

                                const auto extent =
                                    overlayWindow->swapchain().extent();

                                reg::video::VideoTransform transform(
                                    static_cast<std::uint32_t>(
                                        synchronized.buffered.video->width()),
                                    static_cast<std::uint32_t>(
                                        synchronized.buffered.video->height()),
                                    extent.width,
                                    extent.height);

                                if(synchronized.vtrFrame){
                                    if(!overlaySceneRenderer->prepareVtr(synchronized.vtrFrame,*vtrCatalog,
                                        synchronized.buffered.key,transform,overlayWindow->swapchain())){
                                        telemetryModel.log(reg::telemetry::Severity::Error,"VTR scene rejected by renderer");
                                        pendingOverlayFrame.reset();continue;
                                    }
                                }else{
                                    const auto scene=overlayBuilder.build(*synchronized.metadata,trackHistory,transform);
                                    overlaySceneRenderer->prepare(scene,overlayWindow->swapchain());
                                }

                                bool overlayPresented = false;

                                try {
                                    overlayPresented =
                                        overlayRenderer->render(
                                            synchronized.buffered.video,
                                            overlayWindow->swapchain(),
                                            overlaySceneRenderer.get());
                                } catch (const reg::vulkan::SurfaceLostError& error) {
                                    overlaySurfaceRecoveryPending = true;
                                    nextOverlaySurfaceRecovery = loopNow;

                                    pendingOverlayFrame.reset();
                                    overlayFrames.clear();
                                    clearMetadata();
                                    exactSyncDiagnostics.clearPending();
                                    trackHistory.clear();
                                    telemetryModel.clearTargets();

                                    telemetryModel.log(
                                        reg::telemetry::Severity::Warning,
                                        std::string("Overlay surface lost: ") +
                                            error.what());
                                }

                                if (overlayPresented) {
                                    const auto count =
                                        overlayPresentedFrames.fetch_add(
                                            1,
                                            std::memory_order_relaxed) +
                                        1;

                                    if (count == 1 || count % 120 == 0) {
                                        std::cout
                                            << "[overlay] presented="
                                            << count
                                            << " epoch="
                                            << synchronized.buffered.key.streamEpoch
                                            << " frame="
                                            << synchronized.buffered.key.frameId
                                            << " metadata_sequence="
                                            << (synchronized.vtrFrame?synchronized.vtrFrame->sequence:synchronized.metadata->sequence)
                                            << '\n';
                                    }

                                    pendingOverlayFrame.reset();
                                    didWork = true;
                                }
                            }
                        }
                    }
                }

                const auto telemetryNow =
                    std::chrono::steady_clock::now();

                // Continue publishing source-owned telemetry when the
                // optional read-only API is on, even if the Telemetry
                // window has been disabled or its surface is unavailable.
                const bool telemetryWindowReady =
                    options.telemetryEnabled &&
                    telemetryWindow &&
                    telemetryWindow->available() &&
                    telemetryRenderer;
                const bool renderTelemetryNow =
                    telemetryWindowReady &&
                    telemetryNow >= nextTelemetryRenderAt;
                // Without a visible Telemetry window, sample the existing
                // counters at 4 Hz rather than doing the expensive observer
                // snapshot at the 60 Hz telemetry render cadence.
                const bool sampleApiNow =
                    diagnosticRuntime &&
                    telemetryNow >= nextDiagnosticCountersAt;
                if (renderTelemetryNow || sampleApiNow) {
                    const auto receiverStats=readReceiverStats();
                    const auto vtrStats=vtrInput?vtrInput->stats():reg::vtr::ReceiverStats{};

                    reg::recorder::BlackboxRecorderStats
                        recorderStats{};

                    reg::recorder::GtAuJournalStats archiveStats{};
                    if (benchmarkAuJournal) {
                        archiveStats = benchmarkAuJournal->stats();
                    }
                    if (blackboxRecorder) {
                        recorderStats =
                            blackboxRecorder->stats();
                        if (options.gtCapturePolicy ==
                                reg::app::GtCapturePolicy::Benchmark &&
                            (recorderStats.packetsDroppedQueueFull != 0U ||
                             recorderStats.failed ||
                             recorderStats.failures != 0U ||
                             recorderStats.packetsWaitingForKeyframe != 0U ||
                             archiveStats.failed ||
                             archiveStats.dropped != 0U ||
                             archiveStats.fileErrors != 0U)) {
                            gtBenchmarkLossObserved = true;
                            if (!gtBenchmarkLossLogged) {
                                gtBenchmarkLossLogged = true;
                                telemetryModel.log(
                                    reg::telemetry::Severity::Error,
                                    "BENCHMARK CAPTURE FAILED: compressed AU "
                                    "recorder lost packets or failed; "
                                    "capture is not lossless");
                            }
                        }

                        if (recorderStats.failed &&
                            !recorderFailureLogged) {
                            recorderFailureLogged = true;
                            telemetryModel.log(
                                reg::telemetry::Severity::Error,
                                std::string("Blackbox recorder degraded: ") +
                                    blackboxRecorder->lastError());
                        }
                    }

                    const auto gtStats = gtIngestStats.snapshot();
                    const auto mapStats = gtMapWorker.stats();
                    telemetryModel.updateCounters(
                        reg::telemetry::Counters{
                            .rtspConnected =
                                decoderConnected.load(
                                    std::memory_order_relaxed),
                            .videoSignalPresent = signalPresent,
                            .videoFrameAgeMs = frameAgeMs,
                            .cvSignalPresent = cvSignalPresent,
                            .cvPacketAgeMs = cvPacketAgeMs,
                            .decoderSessions =
                                decoderSessionGeneration.load(
                                    std::memory_order_relaxed),
                            .reconnects =
                                decoderReconnects.load(
                                    std::memory_order_relaxed),
                            .demuxedVideoPackets = demuxedVideoPackets.load(std::memory_order_relaxed),
                            .gtKgt1Frames = gtStats.framesWithKgt1,
                            .gtReadyFrames = gtStats.gtReady,
                            .gtParseErrors = gtStats.gtParseErrors,
                            .gtOversizePackets = gtStats.gtTooLarge,
                            .imuReadyFrames = gtStats.imuReady,
                            .imuInvalidFrames = gtStats.imuInvalid,
                            .imuNullFrames = gtStats.imuNull,
                            .imuSamplesParsed = gtStats.imuSamplesParsed,
                            .gtParseTotalUs = gtStats.gtParseTotalUs,
                            .gtParseMaxUs = gtStats.gtParseMaxUs,
                            .gtMaxJsonBytes = gtStats.gtJsonMaxBytes,
                            .skyMissingFrames = gtStats.skyMissing,
                            .skyEncodedFrames = gtStats.skyEncoded,
                            .skyNonReadyFrames = gtStats.skyNonReady,
                            .skyInvalidFrames = gtStats.skyInvalid,
                            .depthMissingFrames = gtStats.depthMissing,
                            .depthEncodedFrames = gtStats.depthEncoded,
                            .depthNonReadyFrames = gtStats.depthNonReady,
                            .depthInvalidFrames = gtStats.depthInvalid,
                            .gtMalformedAu = gtStats.auMalformed,
                            .gtConflictingSei = gtStats.auConflicts,
                            .gtIdenticalDuplicates = gtStats.auIdenticalDuplicates,
                            .gtWorkerQueueDrops = mapStats.queueDrops,
                            .gtWorkerLockDrops = mapStats.lockDrops,
                            .gtWorkerSkyReady = mapStats.decodedSky,
                            .gtWorkerDepthReady = mapStats.decodedDepth,
                            .gtWorkerInvalidSky = mapStats.invalidSky,
                            .gtWorkerInvalidDepth = mapStats.invalidDepth,
                            .gtWorkerChecksumFailures = mapStats.checksumFailures,
                            .gtWorkerTotalUs = mapStats.durationUs,
                            .gtWorkerMaxUs = mapStats.longestUs,
                            .gtWorkerQueueBytes = mapStats.pendingBytes,
                            .gtWorkerQueueFrames = mapStats.pendingFrames,
                            .gtWorkerQueueAgeMs = mapStats.oldestPendingAgeMs,
                            .gtFrameAttachedReady = gtAttachedReady,
                            .gtFrameDeferred = gtDeferred,
                            .gtFrameDeferredTimeout = gtWaitTimedOut,
                            .gtWorkerCacheFrames = mapStats.readyFrames,
                            .gtWorkerCacheBytes = mapStats.readyBytes,
                            .gtWorkerEvictedAge = mapStats.cacheEvictedAge,
                            .gtWorkerEvictedCapacity = mapStats.cacheEvictedCapacity,
                            .gtWorkerLookupHits = mapStats.lookupHits,
                            .gtWorkerLookupMisses = mapStats.lookupMisses,
                            .gtWorkerLookupBusy = mapStats.lookupBusy,
                            .gtBenchmarkEnabled = options.gtCapturePolicy ==
                                reg::app::GtCapturePolicy::Benchmark,
                            .gtBenchmarkFailed = gtBenchmarkLossObserved,
                            .gtArchiveAccepted = archiveStats.accepted,
                            .gtArchiveWritten = archiveStats.written,
                            .gtArchiveDropped = archiveStats.dropped,
                            .gtArchiveFileErrors = archiveStats.fileErrors,
                            .gtArchiveBytesWritten = archiveStats.bytesWritten,
                            .gtArchivePendingBytes = archiveStats.queuedBytes,
                            .gtArchivePendingPackets = archiveStats.queuedPackets,
                            .decodedFrames =
                                decodedFrames.load(
                                    std::memory_order_relaxed),
                            .rawPresentedFrames =
                                rawPresentedFrames.load(
                                    std::memory_order_relaxed),
                            .overlayPresentedFrames =
                                overlayPresentedFrames.load(
                                    std::memory_order_relaxed),
                            .overlayMissingMetadataDrops =
                                overlayMissingMetadataDrops.load(
                                    std::memory_order_relaxed),
                            .overlayBufferEvictions = overlayBufferEvictions.load(std::memory_order_relaxed),
                            .overlayMissingIdentity = overlayMissingIdentity.load(std::memory_order_relaxed),
                            .identityMissingFrames =
                                identityMissingFrames.load(std::memory_order_relaxed),
                            .metadataPackets =
                                receiverStats.packetsReceived,
                            .metadataValidFrames = receiverStats.framesDecoded,
                            .metadataAcceptedFrames = receiverStats.framesAccepted,
                            .metadataTargets = receiverStats.targetsAccepted,
                            .metadataInvalid =
                                receiverStats.packetsInvalid,
                            .metadataDuplicates =
                                receiverStats.packetDuplicates +
                                receiverStats.frameDuplicates,
                            .metadataSequenceGaps =
                                receiverStats.sequenceGaps,
                            .metadataOutOfOrder = receiverStats.packetsOutOfOrder,
                            .metadataStoreEvictions = receiverStats.storeEvictions,
                            .exactSync = exactSyncDiagnostics.snapshot(),
                            .configuredOverlayDelayMs = static_cast<std::uint32_t>(options.overlayDelayMs),
                            .recorderPacketsWritten =
                                recorderStats.packetsWritten,
                            .recorderQueueDrops =
                                recorderStats.packetsDroppedQueueFull,
                            .recorderMetadataWritten =
                                recorderStats.metadataWritten,
                            .recorderMetadataQueueDrops =
                                recorderStats.metadataDroppedQueueFull,
                            .recorderFailures =
                                recorderStats.failures,
                            .overlayBufferDepth =
                                overlayFrames.size(),
                            .metadataStoreDepth =
                                vtrInput?vtrInput->store().size():metadataStore.size(),
                            .recorderQueueDepth =
                                recorderStats.queueDepth,
                            .vtrActive = static_cast<bool>(vtrInput),
                            .vtrCatalogHash = vtrCatalog?vtrCatalog->hash:0,
                            .vtrExpired = vtrStats.expired,
                            .vtrReassemblyEvictions = vtrStats.evicted,
                            .vtrStoreBytes = vtrInput?vtrInput->store().bytes():0,
                            .vtrRasterCompleted=vtrStats.rasterCompleted,
                            .vtrRasterAttached=vtrStats.rasterAttached,
                            .vtrRasterDropped=vtrStats.rasterExpired+vtrStats.rasterEvicted+vtrStats.rasterRejected,
                        },
                        telemetryNow);

                    if (renderTelemetryNow) {
                        const auto telemetrySnapshot =
                            telemetryModel.snapshot();
                        try {
                            if (telemetryRenderer->render(
                                    telemetrySnapshot,
                                    telemetryWindow->swapchain())) {
                                didWork = true;
                            }
                        } catch (const reg::vulkan::SurfaceLostError& error) {
                            telemetrySurfaceRecoveryPending = true;
                            nextTelemetrySurfaceRecovery = loopNow;

                            telemetryModel.log(
                                reg::telemetry::Severity::Warning,
                                std::string("Telemetry surface lost: ") +
                                    error.what());
                        }
                    }

                    if (renderTelemetryNow) {
                        nextTelemetryRenderAt =
                            telemetryNow + kTelemetryRenderInterval;
                    }
                    if (sampleApiNow) {
                        nextDiagnosticCountersAt =
                            telemetryNow + std::chrono::milliseconds{250};
                    }
                }

                if (!didWork) {
                    std::this_thread::sleep_for(
                        std::chrono::milliseconds(1));
                }
            }
        } catch (...) {
            stopAndJoin();
            throw;
        }

        stopAndJoin();

        {
            std::scoped_lock lock(errorMutex);
            if (metadataError) {
                std::rethrow_exception(metadataError);
            }
        }

        std::cout
            << "[probe] RTSP sessions="
            << decoderSessionGeneration.load(
                std::memory_order_relaxed)
            << " reconnects="
            << decoderReconnects.load(
                std::memory_order_relaxed)
            << " connected="
            << (decoderConnected.load(
                    std::memory_order_relaxed)
                    ? "yes"
                    : "no")
            << '\n';

        {
            std::scoped_lock lock(errorMutex);
            if (!lastDecoderError.empty()) {
                std::cout
                    << "[probe] last RTSP error: "
                    << lastDecoderError
                    << '\n';
            }
        }

        std::cout
            << "[probe] decoded Vulkan frames: "
            << decodedFrames.load(std::memory_order_relaxed)
            << '\n';
        std::cout
            << "[probe] raw presented frames: "
            << rawPresentedFrames.load(std::memory_order_relaxed)
            << '\n';

        if (blackboxRecorder) {
            const auto recorderStats =
                blackboxRecorder->stats();

            std::cout
                << "[probe] recorder accepted="
                << recorderStats.packetsAccepted
                << " written="
                << recorderStats.packetsWritten
                << " queue_drops="
                << recorderStats.packetsDroppedQueueFull
                << " waiting_keyframe="
                << recorderStats.packetsWaitingForKeyframe
                << " rotations="
                << recorderStats.segmentRotations
                << " metadata_accepted="
                << recorderStats.metadataAccepted
                << " metadata_written="
                << recorderStats.metadataWritten
                << " metadata_queue_drops="
                << recorderStats.metadataDroppedQueueFull
                << " failures="
                << recorderStats.failures
                << '\n';

            if (recorderStats.failed) {
                std::cerr
                    << "[recorder] degraded: "
                    << blackboxRecorder->lastError()
                    << '\n';
            }
        }

        if (options.overlayEnabled) {
            const auto receiverStats = readReceiverStats();

            std::cout
                << "[probe] overlay presented frames: "
                << overlayPresentedFrames.load(
                    std::memory_order_relaxed)
                << '\n';
            std::cout
                << "[probe] overlay missing identity: "
                << overlayMissingIdentity.load(
                    std::memory_order_relaxed)
                << '\n';
            std::cout
                << "[probe] overlay buffer evictions: "
                << overlayBufferEvictions.load(
                    std::memory_order_relaxed)
                << '\n';
            std::cout
                << "[probe] overlay missing-metadata drops: "
                << overlayMissingMetadataDrops.load(
                    std::memory_order_relaxed)
                << '\n';
            std::cout
                << "[probe] metadata packets: "
                << receiverStats.packetsReceived
                << " invalid="
                << receiverStats.packetsInvalid
                << " packet_duplicates="
                << receiverStats.packetDuplicates
                << " out_of_order="
                << receiverStats.packetsOutOfOrder
                << " sequence_gaps="
                << receiverStats.sequenceGaps
                << '\n';
        }

        if (options.requireFrameIdentity) {
            const auto decoded =
                decodedFrames.load(
                    std::memory_order_relaxed);
            const auto present =
                identityPresentFrames.load(
                    std::memory_order_relaxed);
            const auto missing =
                identityMissingFrames.load(
                    std::memory_order_relaxed);
            const auto nonMonotonic =
                identityNonMonotonicFrames.load(
                    std::memory_order_relaxed);
            const auto epochChanges =
                identityEpochChanges.load(
                    std::memory_order_relaxed);

            const bool reachedProbeTarget =
                options.identityProbeFrames == 0 ||
                decoded >= options.identityProbeFrames;

            const bool passed =
                decoded > 0 &&
                present == decoded &&
                missing == 0 &&
                nonMonotonic == 0 &&
                reachedProbeTarget;

            std::cout
                << "[identity-probe] "
                << (passed ? "PASS" : "FAIL")
                << " decoded="
                << decoded
                << " identified="
                << present
                << " missing="
                << missing
                << " non_monotonic="
                << nonMonotonic
                << " epoch_changes="
                << epochChanges;

            if (options.identityProbeFrames > 0) {
                std::cout
                    << " target="
                    << options.identityProbeFrames;
            }

            std::cout << '\n';

            if (!passed) {
                return 2;
            }
        }

        return 0;
}

} // namespace

int main(int argc, char** argv) {
#ifndef _WIN32
    std::signal(SIGTERM, onStopSignal);
    std::signal(SIGINT, onStopSignal);
#endif
    std::cout << std::unitbuf;
    std::cerr << std::unitbuf;
    reg::app::CommandLineOptions options;

    try {
        options =
            reg::app::parseCommandLine(
                argc,
                argv);
    } catch (const std::exception& error) {
        std::cerr
            << "fatal: "
            << error.what()
            << '\n';

        reg::app::printUsage(
            argc > 0
                ? argv[0]
                : "reg_probe");
        return 1;
    }

#if defined(REG_ENABLE_NETIMGUI_REMOTE) && REG_ENABLE_NETIMGUI_REMOTE
    reg::vulkan::configureNetImguiServer(
        options.netImguiPort, options.netImguiEnabled);
#endif

    std::uint64_t deviceRecoveryAttempt = 0;
    auto recoveryDelay =
        std::chrono::milliseconds{500};

    constexpr auto maxRecoveryDelay =
        std::chrono::milliseconds{5000};

    while (true) {
        try {
            return runApplication(options);
        } catch (
            const reg::vulkan::DeviceLostError&
                error) {
            ++deviceRecoveryAttempt;

            std::cerr
                << "[watchdog] Vulkan device lost: "
                << error.what()
                << "; rebuilding full GPU runtime, attempt="
                << deviceRecoveryAttempt
                << " delay_ms="
                << recoveryDelay.count()
                << '\n';

            std::this_thread::sleep_for(
                recoveryDelay);

            recoveryDelay =
                std::min(
                    recoveryDelay * 2,
                    maxRecoveryDelay);
        } catch (const std::exception& error) {
            std::cerr
                << "fatal: "
                << error.what()
                << '\n';

            reg::app::printUsage(
                argc > 0
                    ? argv[0]
                    : "reg_probe");
            return 1;
        }
    }
}
