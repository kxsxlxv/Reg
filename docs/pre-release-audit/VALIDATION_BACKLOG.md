# Backlog проверки — начальный, NOT RUN
|ID|Сценарий|Критерий|
|---|---|---|
|REG-001|Windows/Linux CLI, длительности вокруг INT_MAX/1000 и INT_MAX/2, invalid/positive/default; искусственный backoff|Отклонение/корректная saturating arithmetic, нет UB|
|REG-002|Raw only и Overlay-off с Telemetry/Recorder on|UDP bind соответствует описанию, нет ложных ожиданий; отсутствие Overlay не отключает нужные данные|
|R1|Fault injection thread creation после старта decode|Завершение с ошибкой без зависания, корректная остановка decode|
|CI|Проверка ctest.xml на точный SHA и feature flags|Список и число фактических тестов, соответствие конфигурации|
|Release|Windows package clean install, Linux separately|Точные SHA, assets, dependency versions, configs и успешный controlled acceptance|
|RTSP incident|Отдельная будущая live диагностика MediaMTX/Reg|Синхронная evidence provenance с источника, сервера и приемника, без предположения о первопричине|
|REG-003|Deterministic lost-wake interleaving on cleanup Ack/stop; repeated RTSP disconnect and shutdown during cleanup (Windows/Linux)|No indefinite wait; reconnect and exit bounded; cleanup before opening next session|
|REG-004|Injected real UDP receive exception, startup bind occupied; Overlay on/off, Telemetry/Recorder on|CV failure explicit, RGB and compressed recording progress, incompatible metadata remains rejected|
|REG-005|Inject second thread construction failure after first starts|Bounded exit with correct partial cleanup, both live and absent source|
|REG-002 update|GET /v1/capabilities and runtime docs|Opt-in localhost actual five routes; no implied auth/MCP or unsupported endpoints|
|REG-006|Replay clock finite positive tiny speed, extreme timestamps/target, 1x/2x|Checked arithmetic, explicit invalid range, no UB|
|REG-007|Invalid selected JSON startup and switching from valid to invalid profile|Launcher remains usable and profile name/content unchanged; no unintended overwrite|
|REG-008|Child alive with absent RTSP or disabled telemetry|No false active video/telemetry status|
|REG-009|Injected VK_ERROR_OUT_OF_DATE_KHR at queue present after successful submit|Count submission and presentation separately; no false PRESENT; safe retirement and replay progression|
|GT interoperability|Real sanitized simulator KGT1 extension, KSM1/KDM1 fixtures and exact identity; hardware acceptance|Schema and source completeness verified separately from synthetic cases|
|Blackbox acceptance (owner: never practically tested)|Первый сквозной тест записи на Windows: начальный запуск/остановка, смена сегмента, повторный запуск, циклическое хранение, отказ диска/ограничение очереди|Файлы читаемы, ошибки и потери явны; проверка сохранности и завершённости отдельно от счётчиков UI; NOT RUN|
|Replay acceptance (owner: never practically tested)|Первое воспроизведение реально записанного набора, режимы VTR/legacy, задержка и пауза/остановка, пропуски/повреждение метаданных, несоответствие эпохи|Воспроизведение без ложного присоединения метаданных, явные неполные данные, достаточная совместимость и отсутствие зависания; NOT RUN|

|REG-010|Fault injection after each successful FFmpeg allocation / before wrapper ownership; constructor fallback/network init failure|Matching release, no retained frame/packet/device ref; NOT RUN|
|REG-011|Mixed Encoded/FrameMismatch metadata publication and concurrent validation, deterministic overlap + supported race sanitizer|No mutable alias after publish, no race; NOT RUN|
|REG-012|Normal Live recorder startup with unwritable or non-directory output; benchmark separately|Raw liveness + visible recorder failure for ordinary Live; benchmark explicit integrity failure; NOT RUN|
|REG-013|Inject write/flush failure after timing CSV open, including header flush|Output error visible, incomplete CSV flagged, no falsely successful diagnostic status; NOT RUN|
|Stage 2 shutdown stress|Slow/blocking output, stop during reconnect/device rebuild, repeated worker teardown|Bounded or explicitly documented shutdown; no deadlock or stale callback; NOT RUN|

|REG-014|Repeated injected startup device loss, SIGTERM/SIGINT during recovery sleep or next init|Bounded cancellation, no new runtime after stop; NOT RUN|
|REG-015|Benchmark capture writer failure/queue loss and final drain/manifest failure with Telemetry/API both OFF as well as ON|Explicit final outcome agrees with final counters/manifest/exit; NOT RUN|
|REG-016|Failure in secondary window/surface/renderer startup (separately) vs global device loss|Degraded optional display, Raw/recording still progress; global failure explicit; NOT RUN|
|REG-017|API startup with high numeric descriptor on POSIX; two slow clients and stop during handler|No out-of-bounds FD_SET, bounded lifecycle, Raw unaffected; NOT RUN|
|NetImgui lifecycle|No client, connected client, first render transfer, optional server bind failure, repeated receiver/GPU recreation and stop|No stale borrowed data, clean teardown, optional server loss isolated; NOT RUN|

|REG-010 supplement|VulkanHwDevice extension-vector allocation failure|Matching AVBufferRef release, no leak; NOT RUN|
|REG-018|Authenticated URL with sentinel credentials; inspect session manifest and logs|No secret persisted in logs, valid configuration still accepted; NOT RUN|
|REG-019|Timing delta with extreme signed 64-bit valid timestamps and discontinuities|No signed overflow, invalid delta explicit; NOT RUN|
|REG-020|Inject diagnostic producer formatting/enqueue failure|No misattributed RTSP outage, diagnostic loss explicit; NOT RUN|
|REG-021|Fault-inject FFmpeg option insertion failure|Error surfaced and partial dictionary released; NOT RUN|
|RTSP incident (R5)|Separate controlled neutral-source reproduction, compare time-aligned sender/server/receiver logs, visible symptom and recording integrity; no transport tuning based on suspicion|Evidence identifies fault boundary; prior issue root cause remains unverified; NOT RUN|

|REG-022|Isolated native-resource ownership mock, failure after a successful acquisition|Every acquired resource accounted for; NOT RUN|
|REG-023|Generic BMP writer with synthetic pixels and final output error|Success status requires checked completion, incomplete output identified; NOT RUN|
|REG-024|Isolated SDL allocation/resource bookkeeping fault|Matching resource release or documented owner; NOT RUN|
|REG-025|Neutral Win32 window operation failure|Native state and bookkeeping consistent; NOT RUN|

|REG-026|Isolated generic JSON accessor exception-contract check|No mismatch between declared noexcept and throwing operation; NOT RUN|
|REG-027|Isolated enum/array accessor boundary check|Sentinel/unsupported values do not access outside storage; NOT RUN|
|REG-028|Mock generic Winsock startup error|Original result preserved in diagnostics; NOT RUN|
|REG-029|Neutral UDP wrapper interface checks on Windows/Linux|Input completeness and length representability explicit; NOT RUN|

|REG-030|Generic local preferences replacement with injected final output/replacement failure|Previous valid file preserved or recoverable; no false success; NOT RUN|
|REG-031|Generic preferences save status after I/O failure and pending edits at exit|Saved indicator reflects actual checked completion; NOT RUN|
|REG-032|Generic local JSON settings fixture with invalid late field|Failure leaves consistent previous state; version explicit; NOT RUN|
|REG-033|Isolated UI context ownership failure check with unavailable font asset|Allocation ownership accounted for; NOT RUN|
|REG-034|Inspect actual test compile command and independent intentionally failing assertion fixture|Correctness checks active in CI config; NOT RUN|
|REG-035|Isolated test-fixture review|No user config mutation; NOT RUN|

|REG-036|Generic multi-file export to an isolated temporary directory with a previous valid artifact set|Failed export does not silently damage the prior valid set; NOT RUN|
|REG-037|Generic offline file reader size-limit evidence|Enforced bounds include input read before parse; NOT RUN|

|REG-038|Review local storage privacy policy against files left by earlier application instances|User-visible retention statement accurately reflects verified file retention; NOT RUN|
|REG-039|Generic file exporter provenance check in a disposable directory|Pre-existing unrelated user file preserved on collision/failure; NOT RUN|
|REG-040|Generic local archive preservation check with incomplete new export|Previous valid artifacts not silently discarded on failed output; NOT RUN|

|REG-041|Generic output directory ownership and preservation review|Unrelated user data never silently removed; NOT RUN|
|REG-042|Compare immutable release identity claims with archived package digests and repository policy|Provenance and mutability accurately represented; NOT VERIFIED|
|REG-043|Inspect build evidence and dependency input identities independently|Cache keys not mistaken for byte provenance; NOT VERIFIED|
|REG-044|Review effective CI token roles and publication separation|Least privilege documented; NOT VERIFIED|
|REG-045|Review local asset content provenance against pinned source|Asset identity verified by contents; NOT VERIFIED|
|REG-046|Independent portable-package dependency inventory|No unverified claim of dependency completeness; NOT VERIFIED|

|REG-047|Independent neutral test-fixture ownership review|No deletion or write to non-owned paths; NOT RUN|
|REG-048|Inspect local secret-bearing temporary-file permission policy using nonsecret dummy data|Confidentiality scope and permissions documented; NOT VERIFIED|
|REG-049|Review generic installation failure reporting and file preservation evidence|Reported restoration outcome distinguishable from unknown; NOT VERIFIED|

## Дополнение DR01 (2026-12-08)
Исторические отметки выше не заменены. [Новые доказательства](deep_review_01.md): REG-041 — локальный искусственный сбой на фиктивных файлах, критерий сохранности FAIL; REG-048 — подтверждение режимов обычного файла на Linux, фактическая конфиденциальность NOT VERIFIED; REG-047 и REG-030 — повторная статическая проверка, динамическая проверка NOT RUN. Runner NOT VERIFIED, Windows NOT RUN.

## Дополнение DR02
REG-007/031/032 — статическая перепроверка, динамика NOT RUN. REG-034/035 — обычный C++ эксперимент с assert, NDEBUG и фиктивным файлом подтвердил механизм, фактические флаги runner NOT VERIFIED. REG-050 — новый ID; проверка фактического сохранения имени профиля при I/O failure NOT RUN, обычный Linux stream close failure подтверждён независимой пробой. [Доказательства](deep_review_02.md).

## Дополнение DR03
REG-042: метаданные 10 опубликованных релизов получены, фактическое изменение байтов NOT VERIFIED, exact audited tag 404. REG-043/044/046: статическая сверка ограничений, исторический API digest CI evidence совпадает с ранее вычисленным, содержимое cache, effective roles и состав реального пакета не проверены. REG-045: независимый dummy Size/SHA-256, фактический font NOT VERIFIED. [Доказательства](deep_review_03.md).

## Дополнение DR04
REG-018 — статическая повторная проверка без реальных журналов, NOT RUN. REG-051 — чистая строковая функция проверена на фиктивных данных, фактический manifest с секретами NOT RUN. REG-052 — статическое подтверждение, GUI/коллизия реального профиля NOT RUN. Положительные проверки имени отдельно в [DR04](deep_review_04.md).

## Дополнение DR05
REG-053: direct default branch metadata and exact README verified; documentation presentation only, no changes. 42 Markdown files hashed, 39 relative inline links resolved, no broken paths in that bounded scan. Semantic review and application UI NOT RUN. [DR05](deep_review_05.md).
