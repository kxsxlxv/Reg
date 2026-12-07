# Этап 3 — RTSP / FFmpeg / владение видеоресурсами
**COMPLETE, пакет 1; SHA 41a1b2dfc223b19dd54c025aa9f5ce841ebf6d2f.** Статическая инспекция. Основной media pass закрыт, глубокая Vulkan и файловая семантика перенесены в соответствующие этапы. 118 полученных blob проверены по Git SHA; кэш не равнозначен проверке. Ни одного нового запуска Reg, сборки, CI или аппаратного теста.

## Фактическое чтение
- Полностью: src/media/RtspDecoder.cpp (1–477), .hpp (1–99), IoDeadline.hpp, FfmpegError.hpp, CompressedVideoPacket.cpp/.hpp, VideoStreamDescriptor.cpp/.hpp, VulkanHwDevice.cpp/.hpp; src/video/VideoFrame.cpp/.hpp, RawFrameMailbox.hpp.
- Перепроверены main.cpp:430–640,660–793,857–881,1065–1195,1383,1994–1995; обработка логов, callbacks, границы перезапуска. Поздние подробности GPU/WSI и VTR не подписаны.
- Дополнительно: src/recorder/BlackboxRecorder.cpp:33–155, SegmentedMkvWriter.cpp:80–146,200–230; src/diagnostics/FrameTimingLogger.hpp 1–55 и .cpp:93–150,189–240,266–280,344–442,444–499,540–596; src/launcher/LauncherConfig.cpp:411–433, ProcessManager.cpp:123–213 (также Linux outputFile permission). CMakeLists.txt:565–579, 890, 959–989.
- Документация docs/RESTART_RECOVERY_VALIDATION.md полностью. tests/reconnect_render_contract_tests.cpp полностью; tests/vtr_rtsp_integration.cpp полностью (217 строк). Symbol scan tests/frame_identity_tests.cpp, существенный protocol pass отложен. Проверены известные обращения к mutable AVPacket в recorder/diagnostics; writer клонирует пакет перед изменениями.

## Состояния приёма и владения
```mermaid
stateDiagram-v2
    [*] --> Open
    Open --> Probe: avformat_open_input OK
    Probe --> Decode: stream info and decoder OK
    Decode --> Decode: read/send/receive
    Decode --> Close: EOF / exception / stop
    Open --> Close: exception
    Probe --> Close: exception
    Close --> Exit: stop / file EOF
    Close --> Reconnect: live session failure
    Reconnect --> Open: main cleanup ACK + delay
```
Матрица ниже относится к установленной структуре вызовов, не гарантирует поведение внешней библиотеки при аппаратной ошибке.

|Сценарий|Статическая трасса / предел контракта|
|---|---|
|Нет RTSP сервера на старте|open/probe exception -> close -> main retry; ограничения interrupt callback зависят от FFmpeg. No startup device-liveness claim.|
|Успешный open|формируется собственный descriptor, открывается decoder и затем уведомляется приложение; H.264-only и запрет программного fallback.|
|Чтение EAGAIN|в live исходный packet deadline не продлевается без успешного demux; file branch без сетевого дедлайна.|
|Нормальное получение пакета|callback compressed ref, decode, unref временного пакета; прочие потоки получают свои shared refs.|
|Send EAGAIN|drain receive, повтор send, проверка результата; receive EAGAIN/EOF завершает drain. File EOF вызывает flush.|
|Ошибка decode/read/observer|close + rethrow; main классифицирует как session failure; observer failure также попадает сюда REG-020.|
|Live silence / disconnect|ошибка при read или expiry, close, main cleanup request and ACK, backoff. REG-003 остаётся открытым.|
|Нет декодированных кадров|UI no-signal независимо от packet-level watchdog; это разные состояния. Поступление demuxed packets само по себе не доказывает наличие кадров или корректного изображения.|
|Пользовательская остановка|terminal stop atomic, FFmpeg interrupt checks stop/deadline; joins. Не универсальная отмена всех GPU/FFmpeg вызовов.|
|Несовместимый codec|отклонение явным исключением H.264-only; нет silent software fallback; repeated live retry possible.|
|Смена параметров потока|новая сессия получает descriptor; mid-stream configuration change и GPU resources не подтверждены runtime. File mux compatibility отложена stage 8.|

### Ownership
- VulkanContext владеет Vulkan handles; VulkanHwDevice создаёт FFmpeg-context с заимствованными handles/extension strings; decoder держит дополнительный AVBufferRef и codecContext собственную ссылку. REG-010 обнаружен дополнительный constructor failure путь. Реальный contract внешнего FFmpeg hwcontext и GPU queue synchronization переходит в stage 4.
- RtspDecoder владеет AVFormatContext, AVCodecContext; packet/frame temporaries RAII с av_packet_free/av_frame_free. onStreamOpened получает descriptor clone с собственной копией codecparams. onCompressedPacket получает shared wrapper над FFmpeg ref; mux writer клонирует before mutation. No promise about all future mutable callers.
- VideoFrame держит cloned AVFrame, raw mailbox atomic shared_ptr latest-only; overlay bounded отдельно; последняя main-ссылка/renderer retainedFrame могут пережить clear. REG-010/011 unchanged; physical GPU lifetime stage 4.
- Нормальный close и catch закрывают FFmpeg contexts, reset association. До нового открытия main должен подтвердить очистку GPU session; потерянное уведомление REG-003. Device-level global recovery REG-014 и external device fault handling pending stage 4.

## Find­ings
REG-018 P2 — authenticated RTSP URL log leak despite launcher manifest redaction.
REG-019 P2 — signed int64 timestamp delta overflow in optional CSV diagnostics.
REG-020 P2 — diagnostic producer allocation exceptions terminate session and are misattributed as RTSP.
REG-021 P3 — option dictionary insertion failures not surfaced.
REG-010 supplement — VulkanHwDevice constructor raw resource before throwing vector allocation; same root.
Подробные доказательства, ссылки на baseline, counter-evidence и validation в findings.md.

## Защитные механизмы и границы доказательства
- Terminal atomic stop не очищается на повторном run; дедлайны основаны на steady_clock, distinct open/probe/packet silence/close; callback lifetime tied to decoder owner. Не обещает bounded GPU/OS calls.
- Обычные локальные allocations AVPacket/AVFrame RAII; проверяются null и отрицательные результаты FFmpeg; успешный open проверяет оставшиеся unused options. REG-021 относится к формированию dictionary до open.
- В обычном потоке stdout/stderr сохраняются в сессионные файлы; launcher manifest redacts userinfo; Linux creation mode 0600. REG-018 касается отдельного полного URL в stdout, а не доступности всех файлов для чужих пользователей.
- Recorder queue push handles errors, writer consumes independently; timing logger formats on producer and writes on dedicated thread, REG-020/013. No measured latency/throughput claims.
- Проект различает packet, decoded frame и UI presentation; no-signal and no-demux packet имеют отдельные критерии. REG-009 WSI outcome остаётся нерешённым.

## RTSP / MediaMTX — отдельная линия инцидента R5
Reported symptom (из сообщения владельца): иногда изображение нарушается, MediaMTX сообщает о медленном потребителе. Статический аудит не устанавливает причинности. Наличие synchronous callbacks, diagnostic formatting, shared-resource retention, FFmpeg error propagation и независимого UI no-signal — только факты code paths, не свидетельство конкретной причины. Не предлагается настройка транспорта, delay/queue/codec или оптимизация реального времени на основании этих наблюдений.
Для отдельно согласованной диагностики нужны точный SHA, версии зависимостей, time-aligned logs sender/server/receiver, момент видимого дефекта и данные об integrity файла/кадра, обычный нейтральный видеотест. Возможная ошибка источника, передачи, декодирования, WSI или стороннего наблюдателя остаётся неразграниченной. Не выполнено.

## Существующее тестирование
- reconnect_render_contract проверяет deadline boundary, disarm/re-arm, последовательность overlay recorder без реального FFmpeg transport/driver.
- RESTART_RECOVERY_VALIDATION.md содержит manual cases A–H с ожидаемым поведением. Это не результаты прохождения. Описание старого CVM1 историческое.
- Найден opt-in tests/vtr_rtsp_integration.cpp: synthetic RTSP/headless FFmpeg Vulkan, production decoder, Blackbox MKV/journal, повторное чтение file decoder. CMake ограничивает Windows и REG_TEST_VTR_VULKAN=1; тест не запускает production main/UI, не проверяет физический swapchain, не моделирует repeated recovery. Наличие исходника не является evidence запуска; не опровергает сообщение владельца о непроверенной реальной записи/Replay. Exact CI evidence stage 9/10; file integrity stage 8.
- Вся новая validation backlog NOT RUN.

## Open / handoff
Stage 4: Vulkan/FFmpeg borrowed handles and extension pointer lifetime, queues and fences, WSI surface/format, device-loss propagation from FFmpeg, retirement ACK. Stage 5: input parsing and metadata identity semantics. Stage 7: diagnostic arithmetic/scope and status. Stage 8: recorder timestamp rescaling and durability, actual replay. Stage 9/10: credential handling, integration evidence and test coverage. Incident R5 remains unverified; no final pre-release verdict.

Coverage: 56 REVIEWED, 65 PARTIAL, 201 UNREAD, 4 EXCLUDED gitlinks, 0 BLOCKED. 21 findings (P0 0, P1 3, P2 15, P3 3). Stage 3 complete; next stage 4 batch 1.
