# Стенд / MQTT-аудит

Снимок результатов аудита MQTT (car-server) на железе, 2026-11-24.

| Файл | Содержание |
|------|------------|
| [mqtt-audit-report.md](mqtt-audit-report.md) | Compliance, трафик, latency, решения |
| [mqtt-audit-hw-gap.md](mqtt-audit-hw-gap.md) | Host-тесты vs только железо |
| [mqtt-audit-analysis.json](mqtt-audit-analysis.json) | Сырые метрики analyze_jsonl по S1–S4 |
| [func-results.md](func-results.md) | Функциональный стенд A–F + gap (`run_func_de.py` / `run_func_gap.py`) |

Скрипты и jsonl-захваты живут в соседнем проекте **CarEmu**:

- `../CarEmu/tools/bench/bench.py`
- `../CarEmu/tools/bench/run_func_de.py` — D/E rpm/input + C1-регрессия + debug MQTT tail
- `../CarEmu/tools/bench/run_func_gap.py` — «Стоп» после успеха, debug reset/set/id-ring, LWT via `modem_reboot`
- `../CarEmu/tools/bench/run_func_timed.py` / `run_debug_mqtt_cmds.py`
- `../CarEmu/tools/bench/run_audit_sessions.py`
- `../CarEmu/tools/bench/analyze_jsonl.py`
- `../CarEmu/tools/bench/audit-captures/`

## Политика SoftAP

Автоматизация стенда идёт **только** по MQTT + COM (AS UART1 / CarEmu).  
**Запрещено** агенту/скриптам: join `AutoStart-*`, SoftAP HTTP (`/config/save`, OTA UI и т.п.).

Если плата ушла в `setup_ap` / `emergency_ap` (например после `cfg reset` + reboot с `setup_required=true`) — **остановить прогон** и запросить вмешательство человека. Восстановление SoftAP делает оператор.

Контракт: [modules/mqtt.md](../modules/mqtt.md). Чеклист функций на стенде: [TESTING.md](../TESTING.md).

## Topic split (домен 16)

Автотесты в CarEmu: `pytest -m topics` (`tests/test_16_topics.py`).

| ID | Проверка |
|----|----------|
| 16.1 | Retained `/meta` `{fw,proto:2,prgList,hwMap,trigMap}` |
| 16.2 | Full `/state` с панелью `io`, без faults в JSON |
| 16.3 | VBAT край → delta `/state` `io.voltage` (`StateEdge`) |
| 16.4 | Engine → delta `/state` + событие кольца `/telemetry` |
| 16.5 | Temp → delta `/state` + кольцо `t1`… |
| 16.6 | `/faults` pack без `msg` |
| 16.7 | Relay по-прежнему delta `/state` |
| 16.8 | Birth: meta → full state → online |
| 16.9 | Каталог: `prglist`/`hwmap`/`trigmap` → fat `/reply`; хэши только в `/meta` |
| 16.10 | `telemetry`+`after` → packs QoS1 на `/telemetry`, no retain |

Нужна прошивка с `Telemetry::MQTT_PROTO_VERSION` (alias `Tele::`) **2**. UART лога стенда: **IO6** (см. [HARDWARE.md](../HARDWARE.md)).
