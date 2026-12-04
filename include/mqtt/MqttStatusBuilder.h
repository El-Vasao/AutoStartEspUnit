#pragma once

#include <Arduino.h>

#include "app/StatusSnapshot.h"
#include "config/ConfigTypes.h"
#include "core/ErrorManager.h"

/// MQTT `/state` JSON (см. docs/modules/mqtt.md).
/// Full: `"full":true`, `seq`, `uptime`, `mode`, `time`, `io` (voltage/engine/inputs/relays/temps),
/// `csq`, `program`, `runtime`. Faults live on `/faults`.
void emitMqttStatusJson(const StatusSnapshot& s, const BaseConfig& cfg, Print& p);

/// Partial `/state` for client merge: `"full":false`, always `seq`, then changed keys.
void emitMqttStatusDeltaJson(const StatusSnapshot& cur, const StatusSnapshot& prev, const BaseConfig& cfg,
                             Print& p);

/// Significant panel changes (not uptime/epoch tick alone).
bool mqttStatusHasSignificantChanges(const StatusSnapshot& cur, const StatusSnapshot& prev,
                                     const BaseConfig& cfg);

/// Discrete edges for delta publish (relays/inputs/program/runtime/mode/sensors per StateEdge).
bool mqttStatusHasEdgeChanges(const StatusSnapshot& cur, const StatusSnapshot& prev,
                              const BaseConfig& cfg);

/// Retained `/meta` body: `{"fw":"...","proto":N,"prgList":"...","hwMap":"...","trigMap":"..."}`.
void emitMqttMetaJson(const char* fwVersion, uint8_t proto, uint32_t prgListFnv, uint32_t hwMapFnv,
                      uint32_t trigMapFnv, Print& p);

/// `/faults` pack: `{"events":[{"t":epoch,"code":N,"active":bool},...]}` — no `msg`.
void emitMqttErrPackJson(const ErrorSnapshotEntry* events, uint8_t n, const int32_t* epochs, Print& p);
