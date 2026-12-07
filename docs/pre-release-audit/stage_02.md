# Этап 2 — orchestration, threading, ownership, lifecycle
**Пакет 1 | PARTIAL | SHA 41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f**. Пакет закрыт, следующий 2; этап не закрыт. Только статическая инспекция; никаких новых сборок, тестов, запуска Reg или CI. Привязка evidence в findings.md. Сверено 95 локально полученных blob с базовым inventory (совпали SHA и содержимое); наличие в кэше не означает прочтение.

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
