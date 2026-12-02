# Стратегия тестирования

Цель — ловить ошибки логики и контрактов на хосте, а на стенде проверять только то, что физически нельзя проверить в native-сборке: реальную флеш-память, модем, реле, питание и тайминги.

## Слои проверки

1. **Native unit/component** — `test/test_*/`, Unity, production-исходники из `platformio.ini`.
   Проверяют парсеры, состояния, арифметику, границы и контракты JSON/MQTT.
2. **Native integration с подделками** — `test/stubs/`: RAM-LittleFS, fake GSM/UART, fake MQTT-клиент, управляемые часы.
   Здесь проверяются сценарии, которые на железе требуют редкого стечения обстоятельств: обрыв rename, восстановление из `.bak`, preemption запуска, отказ стартера, переполнение очередей.
3. **Сборка прошивки** — `pio run -e esp32c3` и `pio run -e esp32c3_debug`.
   Ловит несовместимость native-заглушек с реальными Arduino/ESP-IDF API и ошибки условной компиляции.
4. **Стенд** — чек-лист в [TESTING.md](TESTING.md) и [bench/README.md](bench/README.md).
   Только реальные провода, модем, реле, предохранители, блок питания, OTA и SoftAP.

## Риск-ориентированный порядок

Сначала модули, ошибка в которых приводит к неправильному управлению машиной или потере данных:

| Модуль | Что важно доказать | Статус |
|---|---|---|
| `ProgramExecutor` | стартер, порядок реле, аварийное завершение, preemption | расширено |
| `ThermostatManager` / `TriggerManager` | фронт, seed, гистерезис, runtime enable | host suites |
| `Config` load/save / PostedApply / Programs | factory rewrite, lenient vs hard parse, bad start_block, reset/delete/index | host suites |
| `FlashCommitCoordinator` / `PostedBody` | deferred queue, busy reject, truncated body | host suites |
| `SensorsController` VBAT | oversample→median5→EMA→deadband | host suite |
| `TimeSyncManager` | epoch/RTC, fail→ErrorCode, backoff, probe localBrokenDown | host suite |
| `ModeManager` | keepWeb на OTA из AP, SILENT stop web, OTA stop+suspend | host suite |
| `MqttClient.Commands` | валидация команд, id-ring, ответы, вытеснение запуска | 100% строк |
| `FsManager.Atomic/Health` | атомарная запись, `.bak`, восстановление конфига, GC | 98% / 100% строк |
| `GsmController` FSM/URC | регистрация, GPRS, CALL/SMS, таймауты, сброс | URC 100%, GPRS 100%, update 100%, READY/ERROR 87%, NTP 86%, Core 87%, INIT 75%, Voice 85%, Bringup 58%, регистрация 85% |
| `OTA` | хвост образа, слот boot, отказ записи | Core 95%, Stream 90% |
| SSE/UI-контракты | форма событий и отсутствие регрессий UI | SseBuilders 87% (SseIncremental — bench / next host) |

Проценты — снимок, а не норматив. Важнее, чтобы были покрыты ветки, меняющие поведение машины, а не каждый defensive `return`.

## Правила

- Падение корректного теста — сигнал искать баг в прошивке, а не подгонять ожидание.
- Сначала публичный API; private-доступ — только через существующий test access, если без него сценарий не собрать.
- Тестовые швы живут в `test/stubs/`, а не в production-коде. Примеры: `ram_fs::failNextRenameTo`, `ProgramExecutorTestFlags`, `MqttClientTestProbe`.
- `GCOV_EXCL_*` не используем. Недостижимый без шва defensive-код остаётся непокрытым; его судьба решается отдельно (шов или удаление).
- 100% строк не самоцель. Для safety-веток важнее проверить отказ и восстановление, чем получить красивую цифру.
- Каждый suite должен быть детерминированным: без `sleep`, без зависимости от реального времени и порядка тестов.

## Что остаётся стенду

- Реальный LittleFS: износ, потеря питания в момент записи, поведение после `format`.
- SIM800: тайминги URC, качество связи, входящий звонок/SMS во время MQTT, зависание модема.
- Реле и стартер: контакты, помехи, обрыв предохранителя, реальные задержки.
- OTA: запись во флеш, смена boot-слота, обрыв питания.
- SoftAP/UI: поведение браузера, повторные POST, мобильные клиенты.

Эти пункты нельзя заменить хост-тестами; их можно только сузить сценариями и заранее проверить логику на native-слоях.
