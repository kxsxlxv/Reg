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
