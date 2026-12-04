# `mqtt`: MqttFsmClient, команды и статус

```mermaid
stateDiagram-v2
  [*] --> Disconnected
  Disconnected --> Connecting
  Connecting --> Connected: CONNACK
  Connecting --> Disconnected: отказ / таймаут
  Connected --> Disconnected: drop / keepalive
```

## Роль
MQTT-публикация статуса и подписка на команды выполняются **встроенным неблокирующим клиентом** (`MqttFsmClient`) через обёртку `MqttClient`. Транспорт — `Client&` из GSM (SIM800 TCP).

Основные файлы:
- `include/mqtt/MqttClient.h`, `src/mqtt/MqttClient.Core.cpp`, `src/mqtt/MqttClient.Commands.cpp`
- `include/mqtt/MqttFsmClient.h`, `src/mqtt/MqttFsmClient.cpp`
- парсинг команд: `include/mqtt/MqttCommandParser.h`, `src/mqtt/MqttCommandParser.cpp`
- JSON статуса: `src/mqtt/MqttStatusBuilder.cpp`
- каталог: `src/mqtt/HwMapJson.cpp`
- кольцо телеметрии: `include/mqtt/TeleStore.h`, `src/mqtt/TeleStore.cpp`
- лимиты cmd/reply: `MqttCmd::*` в `Constants.h`

## Контракт
### Идентификация устройства
- Устройство **идентифицируется только по топикам**.
- В payload **нет** `deviceId`/`unitId`.
- Один device = один `mqtt.topic_prefix`.
- Устройство: `cleanSession=true` (команды офлайн не копятся и не заводят машину после появления связи).
- QoS2 нет. Кадр ≤ `MQTT_CIPSEND_MAX`.

### Embedded constraints
1. Static budgets — no `malloc` on telemetry ingest; capacities in `Telemetry::*` (`Constants.h`; alias `Tele::`).
2. Pipeline: ingest (fast) → persist (deferred FS) → transmit (best-effort MQTT). Ingest never waits on LittleFS/CIPSEND.
3. RAM = cache, flash = durability, MQTT = delivery; losses counted via `dropped` / logs.
4. Wear-aware flash: batched segments; partial spill ≤1 / 30 min (except full/reboot); NVS epoch seed ≤1/h.
5. RAM timestamps = uptime; flash/wire = epoch via `TimeAnchor`.
6. One shared QoS1 in-flight (`faults` > `telemetry` pack > not `state`). State stays QoS0.
7. Fail-soft: FS/MQTT fail → counter + continue; do not block birth/`online`.

### Топики (из `mqtt.topic_prefix`)

| Суффикс | Топик | Назначение |
|---------|-------|------------|
| `/online` | `{prefix}/online` | Presence: retained `true` / `false` (LWT `false` QoS1) |
| `/meta` | `{prefix}/meta` | Retained `{fw,proto,prgList,hwMap,trigMap}` — first on birth; хэши 8 hex, см. ниже |
| `/state` | `{prefix}/state` | Панель UI: full retained (birth/period/`status`); delta no retain |
| `/telemetry` | `{prefix}/telemetry` | Кольцо событий для графиков: packs QoS1, **no retain** (только по `cmd=telemetry`) |
| `/faults` | `{prefix}/faults` | Хронология ошибок QoS1 `{events:[{t,code,active}]}` (no `msg`); no retain |
| `/cmd` | `{prefix}/cmd` | Команды → device (subscribe QoS1, не retained) |
| `/reply` | `{prefix}/reply` | Тонкие и «жирные» ответы ← device (publish QoS1) |
| `/cfg` | `{prefix}/cfg` | **только `debug` build**: чанки base JSON ← device (`retain=false`) |
| `/prg` | `{prefix}/prg` | **только `debug` build**: чанки программы ← device (`retain=false`) |

Отдельных топиков-каталогов (`programs`, `hwMap`, `trigMap`) и legacy `/tele`/`/err` **нет**.

При смене префикса — пустой retain на старых `online`/`meta`/`state`/`telemetry`/`faults` (и `/cfg`/`/prg` в debug). Legacy-слоты старых имён **не** tombstone.

**Offline = нет команд:** клиент шлёт `/cmd` только при `online=true`.

Кадр MQTT ≤ `MQTT_CIPSEND_MAX` (1600) байт вместе с заголовком. Буфер слота `MQTT_FRAME_MAX` (3072).

### Присутствие (`/online`)

- Один retained `true` после birth (после ухода полного `state` из очереди).
- Retained `false` на чистом `disconnect`.
- LWT `false`, если TCP умер. Поздний LWT может на время затереть `true`; пока устройство живо и не переподключилось, само не лечит.
- Keepalive **не** перепубликует `online=true`.

### Рождение сессии

После SUBACK, по одному кадру с ожиданием опустошения TX-очереди:

1. Retained `/meta` `{fw,proto:2,prgList,hwMap,trigMap}` (`Telemetry::MQTT_PROTO_VERSION`).
2. Полный retained `state` (`full:true`).
3. Только после ухода полного снимка из очереди — `online=true`.

Неудачная публикация meta/state рождение не останавливает (fail-soft). Отдельной фазы «три хэша каталога» и drain tele/err **нет**.

Steady: край и период `state`; при смене любого хэша — повторная публикация **целого** retained `/meta`; packs `/faults`; `/telemetry` только по pull.

### `/meta` (хэши каталога)

Retained JSON:

```json
{"fw":"1.2.3","proto":2,"prgList":"99faf373","hwMap":"77157f10","trigMap":"a9c50032"}
```

- `prgList` — 8 hex FNV сырых файлов программ (`config.programsRev()`).
- `hwMap` — FNV байт объекта карты (реле, входы, датчики).
- `trigMap` — FNV байт объекта триггеров (вход и температура).
- Нуль байт ввода FNV → `811c9dc5`. Пустой retain на meta не слать.

Любая смена хэша в живой сессии → один retain meta со всеми тремя полями (не отдельные топики).

### Единый `/reply`

- **Ingress**: parse + место в FIFO → ack `202` или reject. Retained на `/cmd` игнорируется. Если входящий QoS>0 и PUBACK не встал в очередь — команда не исполняется.
- **Финал**: тонкий `{id,code}`; у `status` ещё `seq`. У `seq` поле `seq` есть, только если из очереди уже что-то ушло; иначе его нет, а `statusSeq` равен 0.
- **Каталог** (`prglist` / `hwmap` / `trigmap`): один QoS1 кадр `{id,code:200,prgList|hwMap|trigMap:…}` ≤ `JsonBytes::Mqtt::FAT_REPLY_JSON_MAX` (1500). Не влезло — **422** тонким reply, retain meta не трогает.
- **Кольцо id (16)** только для `run`/`stop`/`set`/`set_time`: резерв на ingress до enqueue. Повтор in-flight → `202`; после финала → сохранённый `code`. Чистится при обрыве сессии. Debug-ops (`cfg`/`prg`/`modem_reboot`) **вне** кольца.
- Shared QoS1 slot (reply / faults / telemetry): one in-flight, PUBACK timeout 5 s, one DUP, then free.

### Очереди
- Inbound FIFO `INBOUND_DEPTH=8`.
- Pending reply `PENDING_REPLY_DEPTH=4`.
- State: новый полный кадр заменяет неотправленный полный или дельту. Pack/fat-reply ничего не заменяют. Telemetry pull не берёт слот, пока в очереди есть командный кадр, и оставляет один слот команде.
- Период не сдвигается краем.

### Доставка `/state` (панель)

- `seq`, `uptime`, `mode`, `time`, `io` (`voltage`, `engine`, `inputs`, `relays`, `temps` с `t`/`ok`), `csq`, `program`, `runtime`. **Faults не в state** — только `/faults`.
- **Период / birth / `cmd=status`**: полный снимок, `full:true`, `retain=true`, QoS0.
- **Край** (`NetTiming::MQTT_EDGE_STATUS_GAP_MS` = 500 мс): частичный JSON `full:false`, `retain=false`.
- Пороги сенсоров на краю: `StateEdge::VOLTAGE_EPS_V` (0,1 В), `StateEdge::TEMP_EPS_C` (0,5 °C). Реле, входы, `engine` — на любое изменение. Также край: программа, режим, термостат, защита АКБ, триггеры.
- CSQ, heap, тик `epoch` и один только `timerRemaining` край не вызывают.
- `seq` с 1 на сессию; +1 при первой постановке кадра в очередь; замена неотправленного кадра сохраняет тот же `seq`.

### `/telemetry` (кольцо)

- Ingest в RAM (`Telemetry::RAM_CAP` ping-pong) → spill на LittleFS (`/tele/s*`) по правилам wear; без sync — только RAM FIFO.
- Пороги записи в кольцо: `Telemetry::VOLTAGE_EPS_V`, `Telemetry::TEMP_EPS_C`, coalesce `Telemetry::COALESCE_MS`; `engine` — на изменение. Реле и входы **только** в `/state`, в кольцо не пишутся.
- Pack на `/telemetry`: `{dropped?,samples:[{t:epoch,v|eng|t1|t2|t3}]}`, QoS1, **no retain**. Только после `cmd=telemetry` (+ опционально `"after":epoch`).
- На команде: watermark `after` + дозированный `discardThrough` (≤1 flash-сегмент на вызов, хвост в `tickPersist`). PUBACK двигает watermark и тоже reclaim’ит по 1 сегменту — без длинной блокировки LittleFS, иначе SIM800 RX умирает (`rx_incomplete`). Encode и так фильтрует `t > after`.
- Retained last-known gauge **нет**; графики только из кольца.

### `/faults`

- `{events:[{t:epoch,code,active}]}` — **no `msg`** (client localizes by code).
- QoS1; `markDelivered` on PUBACK. Out of `/state`.

### Команды (`/cmd`)

Имена `cmd` **byte-exact** (нижний регистр, без алиасов вроде `list`/`programs`/`hwMap`).

```json
{"id":"7f3a0123456789ab","cmd":"run","program":2}
{"id":"7f3a0123456789ab","cmd":"stop"}
{"id":"7f3a0123456789ab","cmd":"prglist"}
{"id":"7f3a0123456789ab","cmd":"status"}
{"id":"7f3a0123456789ab","cmd":"seq"}
{"id":"7f3a0123456789ab","cmd":"hwmap"}
{"id":"7f3a0123456789ab","cmd":"trigmap"}
{"id":"7f3a0123456789ab","cmd":"telemetry","after":1710000000}
{"id":"7f3a0123456789ab","cmd":"set","name":"thermostat","enabled":true}
{"id":"t1","cmd":"set_time","epoch":1710000000}
{"id":"dbg1","cmd":"reboot"}
```

| Поле | Правило |
|------|---------|
| `id` | 1..16, `A-Za-z0-9_-` (телефон: 16 hex) |
| `cmd` | `run` \| `stop` \| `prglist` \| `status` \| `seq` \| `set` \| `set_time` \| `hwmap` \| `trigmap` \| `telemetry` \| `reboot` |
| `telemetry.after` | epoch; опционально; `0` = с начала доступного кольца |
| `set.name` | `thermostat` \| `battery_saver` \| `input` \| `trigger` \| `temp_trigger` \| `wifi_ap` |

| code | Смысл |
|------|--------|
| **202** | Ack: принято в FIFO |
| **200** | Успешный финал |
| **400** | parse / args |
| **404** | `set` на отсутствующий вход или триггер |
| **422** | негодный `run`, rejected (`wifi_ap`, thermostat/battery_saver ON при `!*Allowed`), каталог/reply не влез |
| **500** | авария `run`; команда ещё во входной очереди в момент обрыва сессии |
| **503** | inbound полна / кольцо id исчерпано / status не встал |

- `status` — новый full retained `state`, reply `{id,code:200,seq}` (seq этого кадра).
- `seq` — **ничего не публикует** в `state`. Reply `{id,code:200}` и поле `seq`, только если из очереди уже что-то ушло. Иначе поля `seq` нет.
- `prglist` / `hwmap` / `trigmap` — тело только в fat `/reply`; топики каталогов не публикуются.
- `telemetry` — финал `200`, packs на `/telemetry` пока есть события после `after`.
- `reboot` — после `202` вызывает `core.reboot()` (мгновенный hard-restart ESP). Финального `200` нет — устройство уже перезагружается. Не путать с `modem_reboot`.

### Debug MQTT (`python build.py debug`, `-DAUTOSTART_MQTT_DEBUG`)

В **release** `cfg` / `prg` / `modem_reboot` → `400` (unknown). В конфиге runtime-флага нет.

| cmd | op | Смысл |
|-----|-----|--------|
| `cfg` | `begin` / `put` / `commit` / `abort` | Полная заливка base JSON чанками (SoftAP `/config/save`) |
| `cfg` | `get` | Серия publish на `/cfg` |
| `cfg` | `set` | Точечный ключ (`path` + `value`) → save base |
| `cfg` | `reset` | Заводской base (`Config::reset`) |
| `prg` | `begin` / `put` / `commit` / `abort` | Заливка программы чанками (SoftAP program POST) |
| `prg` | `get` | Серия publish на `/prg` (`program` id) |
| `prg` | `delete` | Удалить программу по id |
| `prg` | `reset` | Заводской набор программ |
| `modem_reboot` | — | SoftAP `POST /modem/reboot` → `requestModemReboot()`; тонкий `202`; MQTT hard-drop + CFUN; финальный `200` не гарантирован |

**Upload (stop-and-wait на каждый `put`, inbound FIFO 8):**

```json
{"id":"u1","cmd":"cfg","op":"begin","bytes":1200,"crc":"a1b2c3d4"}
{"id":"u2","cmd":"cfg","op":"put","i":0,"n":4,"data":"<base64>"}
{"id":"u3","cmd":"cfg","op":"commit"}
{"id":"u4","cmd":"cfg","op":"abort"}
```

- `begin`: ожидаемый raw size ≤ 6144 и IEEE CRC32 hex (8 н.р. символов) всего тела.
- `put`: всегда чанки (`n≥1`); `i` строго 0..n-1 по порядку; `data` = base64 куска. `CMD_JSON_MAX=512`. На SIM800 bench держит **raw≈120 B/чанк**, паузу между `put` и settle после `commit`/`delete` (иначе RX `rx_incomplete`, особенно при активном SoftAP).
- Один upload-слот; во время put остальные debug mutate → `503`.
- `commit`: CRC + SoftAP-путь (cfg → tmp + `applyPostedConfigJsonFile` + `rebootRequired`; prg → tmp + `commitPostedProgramFile`). После flash — короткая прокачка UART RX. Полный hot-apply без reboot не делается — как UI, чистый старт после `reboot`.
- `modem_reboot`: тонкий `202`, затем hard-drop MQTT (без `online=false` CIPSEND) + `CFUN=1,1`; birth после возврата в READY. Финальный `200` не гарантирован.

**Download** (`get`): серия кадров на `/cfg` или `/prg`, TX pacing; CRC32 hex только в `i=0`:

```json
{"t":"cfg","i":0,"n":3,"crc":"a1b2c3d4","data":"<base64>"}
{"t":"cfg","i":1,"n":3,"data":"<base64>"}
```

При ошибке сборки bench повторяет `get`. `cfg set` пример: `{"id":"s1","cmd":"cfg","op":"set","path":"vehicle.start_method","value":"rpm"}`.

### Снимок `state`

Корень full: `full:true`, `seq`, `uptime`, `mode`, `time` (`epoch`,`synced`,`stale`,`tz`), `io` (`voltage`,`engine`,`inputs`,`relays`,`temps` с `t`/`ok`), `csq` (число 0..31 / 99), `program`, `runtime`. Ошибок в JSON **нет**.

`runtime`: `thermostat`, `thermostatAllowed`, `batterySaver`, `batterySaverAllowed`, `inputTriggersById`, `tempTriggersById`.  
`*Allowed` = device `ready` (конфиг функции полон). Решение о возможности включения принимает **только устройство**; клиентские проверки не заменяют gate. `set`…`enabled:true` при `*Allowed==false` → **422**. OFF всегда 200 (если порт есть).

Дельта: `full:false`, `seq` + изменившиеся ключи.

Лимит тела `JsonBytes::Mqtt::STATUS_PAYLOAD_MAX_BYTES` (1024). При oversized birth/period может урезать поля (failsafe в builder); online не блокируется.

### Телефон (контракт приложения)

Подписка: `online`, `meta`, `state`, `telemetry`, `faults`, `reply`. Пишет только в `cmd`. Свой постоянный `clientId` на установку, `cleanSession=false`.

- Пока `online` не `true` — снимок не живой; команд нет.
- При подписке сразу рисует retained `meta`+`state` и параллельно один раз шлёт `seq` (не дожидаясь ответа для первого кадра на экране). Ответ равен `seq` в этом кадре — дельт после него не было, полный `status` не нужен. Не равен — один `status`.
- `full:true` подменяет базу. `full:false` вклеивает ключи только если номер ровно следующий; дыра у уже открытого телефона — тоже один `status`. Уже открытый телефон видит реле сразу и `seq` заново не спрашивает.
- Хэш `prgList` / `hwMap` / `trigMap` из `meta` совпал с кэшем — тело не качает. Иначе один `prglist` / `hwmap` / `trigmap`; тело только из fat `/reply`. Разошлись `hwMap` и `trigMap` — сначала `hwmap`, после финала `trigmap`.
- Графики: `telemetry` с `after` последнего принятого `t`; packs читать с `/telemetry`.
- `run`/`stop`/`set` через `online=false` сами не повторять.

### Транспорт (SIM800)
- Один MQTT-кадр = один атомарный `AT+CIPSEND`.
- RX overflow → reconnect.
- Сторож keepalive: нет MQTT RX `1.5 × keepAliveSec` → Error.
- Ctrl serialize: ack и финал ждут свободную плоскость управления. Это эпоха TCP, любая синхронизация времени включая CCLK-lite, голос или SMS, командный кадр ещё в очереди и ожидание QoS1 PUBACK. Обычный CSQ ответ не держит.

### Время и MQTT CIP
Полный каскад модема не делит IP с MQTT TCP. Слив: `online=false` + DISCONNECT + CIPCLOSE, затем синхронизация, затем переподключение. См. прежние заметки в `gsm.md` / `TimeSync`.

### Не входит
QoS2, TLS на SIM800, очередь сессий команд в прошивке. Тело cfg/prg по MQTT — только в `debug` build (см. выше). Legacy proto 1 (`/tele`, `/err`, отдельные catalog-topics, slim state без сенсоров) — не поддерживается.