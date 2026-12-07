# Этап 2 — orchestration, threading, ownership, lifecycle
**Статус этапа: COMPLETE (пакеты 1–2) | SHA 41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f**. Ниже сохранён исторический отчёт пакета 1 (PARTIAL на момент записи), затем итог пакета 2. Только статическая инспекция; никаких новых сборок, тестов, запуска Reg или CI. Привязка evidence в findings.md. Сверено 95 локально полученных blob с базовым inventory (совпали SHA и содержимое); наличие в кэше не означает прочтение.

## Фактическое чтение
- Полностью: src/main.cpp 1–2065 (повторно приоритетные startup, worker/reconnect, stop и recovery участки); src/app/CommandLine.cpp/.hpp, RuntimeUiState.hpp; src/video/FrameSynchronizer.cpp/.hpp, OverlayFrameBuffer.cpp/.hpp, RawFrameMailbox.hpp, VideoFrame.cpp/.hpp.
- Полностью: src/media/RtspDecoder.cpp/.hpp, GtAccessUnit.hpp, GtMapWorker.cpp/.hpp, CompressedVideoPacket.cpp, VideoStreamDescriptor.cpp; src/vtr/VtrStore.hpp; src/metadata/MetadataStore.cpp; src/recorder/BlackboxRecorder.cpp/.hpp, GtAuJournal.cpp/.hpp; src/diagnostics/api/runtime/DiagnosticRuntime.cpp/.hpp. Глубокий анализ протокола, RTSP, метрик, записи и GPU отложен на соответствующие этапы, статус PARTIAL.
- Участки: src/media/GtSei.cpp:762–820; src/recorder/SegmentedMkvWriter.cpp:45–70, MetadataJournal.cpp:177–200, VtrJournal.cpp:30–38; src/diagnostics/FrameTimingLogger.cpp queue/output/lifecycle and selected timing arithmetic (206–305 in particular); src/vulkan/VulkanError.hpp, src/remote/NetImguiEmbeddedConfig.cpp — предварительная проверка, не финальное чтение.
- Тесты: tests/gt_map_worker_tests.cpp 1–171, command_line_options_tests.cpp 1–83, blackbox_recorder_tests.cpp:226–461. Остальные cached paths не считать прочитанными автоматически. Обновлён coverage.csv.

## Архитектура и начало ledger
```mermaid
flowchart TD
 A["main: parse flags"] --> B["runApplication: platform, GPU, optional workers"]
 B --> C["decode + metadata threads"]
 C --> D["main render/event loop"]
 D --> E["stopAndJoin: API, producers, recorders"]
 E --> F["Scope destruction"]
 D -->|DeviceLostError| E
 F -->|device loss rethrow| G["main watchdog backoff"]
 G --> B
```
На этапе startup исключение до запуска workers обычным образом разрушает полностью построенные объекты; после запуска decode, но до try основного цикла важен REG-005. Путь cleanup/reopen должен дождаться main ACK (REG-003). Stop: сначала DiagnosticRuntime withdraw/stop, затем shutdown flag, decoder interrupt и notify; join producer threads; drain/join recorder и benchmark archive. Самостоятельный GT worker и timing logger завершаются деструкторами. GPU lifetime и cancellation during failed rebuild ещё не закрыты.

|Владелец / данные|Producer → consumer|Синхронизация / предел|Остановка / риск|
|---|---|---|---|
|main / decoder jthread|RTSP/FFmpeg → callbacks, raw mailbox, overlay, recorder|shutdownRequested atomics; FFmpeg interrupt; cleanup request/ack atomics + CV|join после stop; REG-003 lost wake, REG-005 partial construction|
|RawFrameMailbox|decoder → main|atomic shared_ptr, newest only; внешние ссылки могут жить дольше|очистка mailbox не освобождает ещё используемые refs; GPU retirement stage 4|
|OverlayFrameBuffer|decoder → main FrameSynchronizer|mutex, 64 frames default, deadline/epoch; external refs|takeDue, clear; нет ожидания producer под consumer lock; exact-key match|
|Metadata/VTR stores|UDP metadata → main|mutex; native VTR default 128 entries/64 MiB + 64 MiB raster bound|take/clear; внешние leases вне store accounting; копирование под mutex, нагрузка не измерена|
|GtMapWorker|decoder/Pts-associated parts → worker → main|try-lock submit; 32 tasks /24 MiB; 128 cache /96 MiB; generation and atomic result slot|stop token + CV, join; per-AU external results not global cache bounded; REG-011 mutable alias|
|BlackboxRecorder|decoder and VTR → writer thread|mutex+CV; default 2048 tasks, VTR queue 64 MiB; no separate compressed-byte quota established in this wrapper|stop sets flag, drains then joins; disk I/O outside queue mutex; blocked actual output can delay exit; REG-012 startup|
|GtAuJournal (benchmark)|compressed AU → archive writer|mutex+CV, 1024 packets /64 MiB, file cap 8 GiB|stop drains, joins, writes manifest; integrity/exit status stage 8|
|FrameTimingLogger|decode/main → CSV writer|mutex, 16384 pending rows; additional swapped local batch; producer formats rows before enqueue|periodic 250 ms wake, destructor stop/notify/join; REG-013 write/flush state ignored|
|DiagnosticRuntime|TelemetryModel snapshots → sampler → HTTP listeners|cache mutex/shared immutable snapshot; stop token; own server|listener stopped before sampler join, telemetry source outlives both; startup failure rolls back; transport bounds pending|
|main GPU/render/UI|main owns renderers, platform, UI; imports AVFrame references|render main thread; ownership extends past mailbox consumption|cleanup ACK before next session; specific Vulkan/NetImgui destruction/callbacks pending|

Limits are per container, NOT total process memory ceilings. Bounded queue count alone cannot establish bounded compressed heap bytes or bounded stop time under disk stalls. No observed leak, stall, or resource-pressure measurement claimed.

## Матрица feature-off (статически; NOT RUN)
|Конфигурация|Следствие в коде|Риск/проверка|
|---|---|---|
|Raw only: Overlay/Telemetry/Recorder OFF|cvEnabled false, VTR catalog read/receiver skipped, no Blackbox|GT/media still independent; UI/GPU/remote startup and runtime test pending|
|Overlay OFF, Telemetry OR Recorder ON|VTR input remains active; no Overlay renderer|REG-002 docs, REG-004 VTR exception|
|Telemetry OFF, Overlay OR Recorder ON|VTR remains active|UI vs internal model/diagnostic sampling distinction pending|
|Recorder OFF (Live)|Blackbox construction/submit guarded; other features remain|REG-012 avoided, VTR still needed if other consumers enabled|
|Benchmark + Recorder OFF|CLI rejects|strict capture semantics, exit code and completeness stage 8|
|API OFF (default)|no DiagnosticRuntime listener/sampler|standalone telemetry still possible|
|API ON|main catches startup failure, resets diagnostic runtime|verified rollback; actual server lifecycle/bounded stop in next batch|
|NetImgui OFF/ON|CLI config opt out/in passed into global configure before watchdog loop|teardown and startup failures not closed yet|

## Находки и последовательности
REG-011 P1: worker dequeues immutable-labelled GT parts; decoder retains mutable alias; on frame creation writes previously mismatched status; worker concurrently reads. No shared lock. REG-010 P2: allocation failure after FFmpeg clone before RAII constructor transfers ownership; additionally constructor failure of RtspDecoder. REG-012 P2: recorder constructor throws during directory creation → no decode/Raw started. REG-013 P2: timing CSV output failbit ignored, batch discarded. Полные доказательства, точные ссылки, trigger, counter-evidence, fix and validation в findings.md.

REG-003 and REG-005 confirmed by re-reading main:713–736,857–881,1065–1100,428–437,795–857,920. REG-004 unchanged. No duplicates. No claim that particular historical RTSP incident was caused by any finding.

## Verified safeguards
- Raw latest-only atomic publication; frame lifetime is shared, not borrowed. Overlay instead bounded/ordered and never consumes metadata by arbitrary latest frame; FrameSynchronizer::next (entire 1–36) takes matching keys and drops unmatched frames; native VTR dimensions validated before returning matched scene. This is not verification of whole protocol.
- GtMapWorker checks generation before cache publication; stale in-flight result cannot enter new generation cache. Results use per-AU atomic slot, allowing correct same-AU lease independent from cache eviction. REG-011 is a separate underlying pointee mutability issue.
- Blackbox/GtAuJournal use queue boundaries and writer thread; normal disk writing does not keep producer queue lock throughout I/O. Neither proves shutdown bounded.
- DiagnosticRuntime.cpp start/stop explicitly rolls back listener if sampler spawn throws; stops callbacks before model destruction. main catches API startup failure, contrary to recorder/VTR failures.
- FFmpeg wrappers reject null input and free resource in ordinary destructor; VideoFrame explicitly rejects software pixels. Failure atomicity concern is REG-010, not normal release.
- CLI rejects invalid ports, invalid benchmark policy, benchmark + disabled recording; range arithmetic REG-001 remains.

## Test gap
Tests read, none executed: gt_map_worker_tests exercises publication, reset, cache eviction, per-AU slot and exact selection; not concurrent mixed mismatch revalidation or cancellation stress. command_line_options_tests checks defaults/flags/ports, not duration extremes or multi-thread startup. blackbox_recorder_tests exercises synthetic individual MKV writer wait-keyframe, rotation, readable segments, metadata journal roundtrip/rotation; not full async Blackbox pipeline, real RTSP inputs, disk failure or real replay. Owner explicitly reports no practical recording/replay acceptance to date: treat as unverified, not as absent unit tests nor as confirmed functional failures. All proposed validations NOT RUN, see backlog.

## Open and next batch
- Verify SIGTERM handling during repeated DeviceLostError before event loop; main:1989–2065 has unconditional retry and sleep; need actual device-loss startup call chain before registering finding.
- NetImgui global/static ownership and teardown callback contract, HTTP listener shutdown, FFmpeg IoDeadline, reset and feature-off remaining cross-checks.
- Read frame_sync_tests.cpp; check compile/test feature conditions; deeper Vulkan stage 4, GT/protocol stage 5, UI stage 6, metrics stage 7, Blackbox/Replay stage 8. Stage 9/10 verify CI provenance and release candidate artifacts.
- Benchmark exit/fail-closed policy and disk-blocked shutdown unresolved. No stage-wide or project-wide verdict.

Coverage: 43 REVIEWED, 56 PARTIAL, 223 UNREAD (322 tracked blobs); 4 EXCLUDED gitlinks; 0 BLOCKED. 13 findings: P0 0, P1 3, P2 8, P3 2. Resume stage 2 batch 2 via handoff.md.

---

# Пакет 2 — завершение stage 2 (COMPLETE)
Базовый SHA тот же. Ветка документов отдельно. 111 полученных исходных blob сверены с master inventory по Git SHA; наличие в кэше не является прочтением. Ни одного нового runtime/CI test.

## Фактическое чтение
- Повторная трассировка src/main.cpp:52–53,132–226,274–428,430–485,620–708,764–881,920–1195,1580–1646,1704–1711,1810–2065. Полный текст ранее прочитан.
- Полностью: src/media/IoDeadline.hpp; src/vulkan/VulkanError.hpp; src/vulkan/VideoRendererNetImgui.cpp; src/remote/NetImguiHost.cpp/.hpp, NetImguiEmbeddedApp.cpp, NetImguiEmbeddedBridge.hpp, NetImguiEmbeddedConfig.cpp, RemoteInputState.hpp, RemoteTextFocusGate.hpp; src/render/RemoteImGuiRenderer.cpp/.hpp; src/diagnostics/api/transport/LoopbackHttpServer.cpp/.hpp; tests/frame_sync_tests.cpp 1–308.
- Целевые участки: RtspDecoder.cpp:80–142,198–225,248–305,385–409,471–475; VulkanContext.cpp startup error callsites; RenderWindow.cpp:185–345; Swapchain.cpp:48–95,195–260; VideoRenderer.cpp:86–105,145–215; SDLPlatform.cpp:433–464; CMakeLists.txt:470–491 and assertions option scan; BlackboxRecorder.cpp:153–190,210–260; GtAuJournal.cpp:92–140,190–224; DiagnosticRuntime.cpp:105–136; selected RuntimeUiState declarations. Документация DIAGNOSTICS_API_SPEC.md:431–450 и SIMULATOR_GT_INTEGRATION_STAGES.md:20–23,63. Не считать полностью проверенными последующие subsystem passes.

## Доказанные новые дефекты
REG-014 (P2): repeated startup DeviceLostError before event loop → watchdog ignores user stop flag. REG-015 (P2): benchmark status sampled only with observer, no final archive outcome in return status. REG-016 (P2): ordinary optional display creation failure aborts whole initialization. REG-017 (P2): POSIX diagnostic listener fd_set numeric range not checked. Полный evidence register в findings.md; новых P1 нет. REG-003/004/005/011 остаются открытыми; не утверждается ни одного наблюдавшегося runtime failure.

## Lifecycle and boundary closure
```mermaid
stateDiagram-v2
    [*] --> Startup
    Startup --> Running: initial resources ready
    Startup --> Recovering: DeviceLostError
    Startup --> Fatal: other exception
    Running --> Stopping: quit / error
    Stopping --> Recovering: device loss rethrow
    Recovering --> Startup: capped delay
    Stopping --> Exit: joins complete
    Fatal --> Exit
    Exit --> [*]
```
Нормальный stop проходит через флаг, interrupt, ACK notify и joins. REG-003 показывает, почему ACK notify ещё не гарантирует progress. REG-005 показывает, почему std::jthread сам по себе не обеспечивает отмену при частичной инициализации. REG-014 — независимая внешняя петля восстановления, не внутренний RTSP watchdog.

|Дополнение ledger|Владелец / исполнители|Граница lifetime и ограничение|
|---|---|---|
|LoopbackHttpServer|DiagnosticRuntime; 2 std::thread, один listener; по одному активному клиенту на worker|lifecycle mutex; active mutex сериализует shutdown/close; nonblocking accept, 100ms poll, 100ms socket timeout, 1.9s read / 2s send deadline; 8KiB header, 2KiB target, 1MiB response. Handler finite by contract; final join before listener close. REG-017.|
|DiagnosticRuntime sampler|runtime owns sampler, source TelemetryModel outlives it|immutable cached snapshot shared across HTTP workers; short cache mutex; stop listener before sampler. No new query forwarded after stop/joins.|
|NetImgui|global prestart holder before GPU construction, then Raw-only RemoteImGuiRenderer owns recreated host; upstream network workers|weak role token; host destructor calls Network::Shutdown before Client::Shutdown. Main-thread update borrows draw data until next update/shutdown. Renderer waits device idle, releases host, GPU textures, CPU texture objects, backend, descriptor pool, context. Actual behavior of dependency threads and texture allocation bounds deferred stage 6; device-idle and retirement stage 4.|
|NetImgui config/input|global config vector mutex; SDL/render main thread input collection/generation; mutex mailbox and atomic focus|bounded text input 256 chars, not a network packet quota. Config teardown and global prestarted host static-destruction order depend on upstream implementation; no confirmed failure claimed.|
|FFmpeg I/O cancellation|decoder thread owns ffmpeg context; main sets terminal stop flag; callback borrows decoder while contexts alive|atomic steady time deadline, 12s open/info per call, 5s packet silence, 3s live close; callback polls both stop and deadline. Return bounds contingent on FFmpeg polling; avcodec/GPU operations not guaranteed interruptible. Full stage 3.|
|Optional writer shutdown|owner stops after producers joined|bounded queues but disk close/flush can be blocked by OS. No deadline or forced thread cancellation; explicit system-level stall tests remain NOT RUN, no deterministic indefinite disk stall asserted.|

## Feature-off matrix — final static pass
- Raw alone (Overlay/Telemetry/Recorder OFF, Live): CV receiver/catalog and Blackbox absent; API independent and off by default; NetImgui conditional on compiled support and CLI. Raw always required.
- Overlay OFF + Telemetry or Recorder ON: CV remains active; REG-002 doc drift, REG-004 receive failure. Telemetry OFF + Recorder or Overlay ON: CV remains active; API alone does not enable CV (R3 design question); independent mechanism for API sample at 4 Hz exists.
- Recorder OFF in Live: no Blackbox; CLI rejects benchmark without Recorder. Ordinary Recorder startup failure kills Raw (REG-012); runtime writer catches errors. Benchmark health observer-dependent/final completion REG-015.
- Telemetry/Overlay ON: startup can fail before receive starts (REG-016); runtime local surface recovery handles specific surface loss; true global GPU failure rethrows/rebuilds. Full Vulkan stage 4.
- NetImgui OFF: configure skips prestart, ensureNetImguiOverlay early return. ON: prestart catches errors; Raw ownership token; ordinary setup/prepare exception disables optional overlay, DeviceLostError rethrows. Prestarted listener is destroyed and recreated, not a preserved socket transfer; no guaranteed uninterrupted connection. Dependency thread stop and data bounds stage 6.
- API OFF: no workers. ON: localhost only, failed start falls back without terminating Raw; listener worker count and timeouts bounded, except numeric descriptor index issue REG-017. R3 diagnostics-only CV inputs and metrics availability stage 7.

## Resets and safeguards
Decoder session startup clears raw/overlay/store/pending diagnostic state and resets GT worker generation; main cleanup separately clears held frame refs before ACK and discards previous main-side refs on generation change. No-signal transitions clear queues and observer targets. Identity key matching and generation guards are good local safeguards; independent producer/consumer epochs, clearing data during asynchronous state transitions, UI globals retained across device rebuild, counter scope/reset consistency require stages 3/5/6/7. Do not equate the intentional persistence of UI preferences with stale scientific observations. No claim of complete GPU retirement or production source synchronization. Existing recorder/diagnostic stop patterns prevent late producer callbacks on normal exit, subject to above findings and dependency behavior.

## Test gap / stage decision
frame_sync_tests uses explicit require() (not release-disabled assertions); checks exact identity, neighboring metadata rejection, queue eviction, deadline boundary, changed delay, native/legacy store paths, CRC and sequence wrap. It does not run real GPU frame lifetime or multithreaded start/stop. CMake target is registered in test block; no execution proof inferred from registration. Proposed four new tests and NetImgui lifecycle test appended to backlog. Existing owner clarification about Blackbox/Replay remains. No tests run.

Stage 2 COMPLETE as application-orchestration review. Deeper first-party correctness pass continues module-by-module in stages 3–9; stage 10 cross-checks overall coverage. Remaining GPU synchronization, media behavior under driver faults, protocol and external dependencies, metrics, recorder durability are deliberately not signed off. Handoff stage 3 batch 1. 
Final stage 2 coverage: 44 REVIEWED / 70 PARTIAL / 208 UNREAD; 4 EXCLUDED, 0 BLOCKED. 17 findings: P0 0, P1 3, P2 12, P3 2.
