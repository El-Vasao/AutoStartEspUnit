# Тесты

Стратегия и границы хост-проверок: [TESTING_STRATEGY.md](TESTING_STRATEGY.md).

## Нативные (хост)

```bash
pio test -e native
```

Наборы Unity в `test/test_*/`. Производственные исходники перечислены в `platformio.ini`, секция `[env:native] build_src_filter`. Заглушки: `test/stubs/`. `test/native_pre.py` обходит пути MinGW; на Linux это пустая операция.

Покрытие: CI задаёт `PLATFORMIO_BUILD_FLAGS=--coverage`, затем `gcovr --fail-under-line 18` по `src/` и `include/`. Отдельная job `native-asan` с ASan/UBSan. Локально: `pio test -e native`.

100% строк не самоцель: недостижимый defensive-код не исключается из отчёта маркерами. Если ветку нельзя покрыть через публичный API, она остаётся вне 100%; для её покрытия нужен тестовый шов или удаление кода, а не `GCOV_EXCL_*`.

Хост дополнительно: `test_fs_atomic` (`readFile`, `atomicWrite`, `copyFileAtomic_` через `healthCheck`, `deleteFile`, потоковые open/close, `reclaimOrphans`/`gc`, fault injection для open/write/remove/mkdir; для `closeWriteStream` — цель → `.bak`, затем `.tmp` → цель, `.bak` удаляется на общем пути, а `/programs/*.json` кроме `index.json` его оставляют, при неудачном rename `.tmp` возвращается `.bak`), `test_ota_stream` (белый список хвоста OTA, слот boot вокруг `Update.end` / `streamFinish`, границы размера, неполные пакеты, нормализация имён, HTTP idle/fail, отказы begin/write/end, pin/activate boot, сбои ФС в хвосте), `test_relay_controller`, `test_digital_inputs`, `test_battery_saver`, `test_thermostat_manager`, `test_trigger_manager`, `test_config_persistence` (load/save/factory rewrite, PostedApply, плохой start_block), `test_config_programs` (factory `resetPrograms`, delete+index, `ensureProgramIndex`), `test_flash_commit` (очередь deferred FS, reject while busy, truncated posted config), `test_sensors_voltage` (VBAT oversample→median→EMA→deadband), `test_mqtt_status_builder` (slim state / meta / err pack), `test_tele_store` (anchor, coalesce, pack, spill), `test_gsm_fsm` (URC/await, регистрация, GPRS setup/attach/getip, INIT PreCfun/baud search/IPR/CREG/CGATT/SAPBR/Mod*, update/drain, READY/reattach, recovery L1–L4, CCLK/CIPGSMLOC/CNTP, Core/Bringup), `test_gsm_voice` (входящий/исходящий CALL, SMS, DTMF, таймауты, abort/CLIP-guards), `test_program_executor`, `test_posted_body`, `test_sse_snapshot` (hardware/runtime/program/flash/clocks/snapshot JSON), `test_time_sync_manager` (epoch/RTC/backoff/fail→ErrorCode, `localBrokenDown`), `test_mode_manager` (SETUP/OTA keepWeb, NORMAL→SILENT stop web, OTA stop program + domain suspend/restore), `test_program_json_io`, `test_json_streaming_parser`, `test_config_json`, `test_mqtt_command_parser`, `test_sim800_lines`, `test_sim800_tcp_transport`.

## JavaScript

Node 18+ (без npm). Загрузчик: `test/js/helpers/browser-env.mjs`.

```bash
node --test "test/js/**/*.test.mjs"
```

В том числе контрактные тесты: заводской `DEFAULT_CONFIG_JSON` против `settings.schema.json`, пути UI против схемы, действия программ против `ProgramAction.cpp`, эндпоинты `contract.js` против `server.on`.

## Прошивка

```bash
pio run -e esp32c3
python build.py release
python build.py fs
```

Снимок размера на момент записи этого абзаца, не норматив: `pio run -e esp32c3` давал RAM 58340 / 327680 (17.8%), Flash 1035108 / 1310720 (79.0%). Перед опорой на цифры прогон нужно повторить.

## Стенд (устройство)

Аудит MQTT на проводе (birth / idle / edge / cmd RTT): [bench/](bench/README.md). Контракт proto 2 (`/meta`+panel `/state`+`/telemetry`+`/faults`): в CarEmu `pytest -m topics` (домен 16).

**SoftAP:** автоматизация стенда не подключается к SoftAP и не шлёт SoftAP HTTP. Если нужен выход из `setup_ap` / `emergency_ap` — только ручное вмешательство оператора (см. [bench/README.md](bench/README.md) § SoftAP).

- Закрытие TCP брокера при живом MQTT; входящий RING во время MQTT (CIP должен стечь, затем голос).
- MQTT `run`, пока программа выполняется: старый запуск вытесняется, его id получает финальный ответ. Во время `ENGINE_START` удачный `run` тоже забирает слот и снимает только крутящийся стартер.
- Стоп **во время** программы (UI или MQTT): `stop()` гасит все реле, не только стартер. После **успешного** завершения «Запуск» (слот свободен, ACC/IGN ещё on) голый `stop` реле не снимает — нужен `run` программы «Стоп»/«Все выкл» (см. BEHAVIOR).
- Входящий DTMF во время `ENGINE_START` в том же тике вызывает `start()`: слот передаётся, стартер снимается, остальные реле остаются.
- ATH без OK до таймаута сброса срывает голосовую эпоху и не стартует программу по DTMF.
- ENGINE_START: по времени (двигатель завёлся — стартер снимается раньше конца прокрутки; напряжение не ниже «заведён» — не крутит) / rpm / входу; обрыв предохранителя стартера → `RELAY_TIMEOUT`; вход блокировки включён, выключен и отключён (`start_block_input_id = 0`). Исчерпание попыток: все реле гаснут, `START_FAILED`, в журнале маска реле до выключения (`relays on=0x..`). Между попытками зажигание и обход остаются включёнными.
- Сохранение настроек с полями, скрытыми `showIf` (время прокрутки, параметры импульса, таймаут AP) — значения должны вернуться как были.
- Параллельные POST и обрыв посередине загрузки; нет LittleFS → FallbackWebPage. Поток OTA на хосте (`test_ota_stream`): белый список хвоста (`/index.html.gz`, `/validation/settings.schema.json`) принимается, `/config.json` и `/programs/1.json` отклоняются.
- Хвост LittleFS после `Update.end`: запись хвоста идёт при закрытой сессии Update. Ошибка хвоста не вызывает `Update.abort`; boot возвращается на выполняемый образ. Хост (`test_ota_stream`): после `Update.end` и до успешного `streamFinish` boot — выполняемый слот, после успеха — новый; сбой хвоста не зовёт `Update.abort`, boot остаётся на выполняемом. Запись на реальной флеш — на стенде.
- UI: тост, баннер аппаратной ошибки, неизвестный шаг программы отклоняется с `PROGRAM_INVALID_REF`.

Полевой лист: [`modules/gsm_mqtt_field_log.md`](modules/gsm_mqtt_field_log.md).
