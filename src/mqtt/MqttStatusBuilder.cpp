#include "mqtt/MqttStatusBuilder.h"

#include "common/ChannelSilk.h"
#include "common/Constants.h"
#include "common/JsonEscape.h"
#include "common/Pins.h"

#include <math.h>
#include <string.h>

namespace {

inline void comma(Print& p, bool* c) {
    if (*c) p.print(',');
    *c = true;
}

inline bool floatChanged(float a, float b, float eps) {
    return fabsf(a - b) >= eps;
}

inline bool lastErrChanged(const StatusSnapshot& cur, const StatusSnapshot& prev) {
    if (cur.lastErrCount != prev.lastErrCount) return true;
    for (uint8_t i = 0; i < cur.lastErrCount && i < ErrorHistory::CAPACITY; i++) {
        if (cur.lastErr[i].code != prev.lastErr[i].code) return true;
        if (cur.lastErr[i].active != prev.lastErr[i].active) return true;
        if (cur.lastErr[i].uptimeSec != prev.lastErr[i].uptimeSec) return true;
    }
    return false;
}


/// Пишет только значение массива `last_err` (ключ печатает вызывающий). Если пусто — ничего не делает.
inline void printLastErrArrayValue(Print& p, const StatusSnapshot& s) {
    p.print('[');
    for (uint8_t i = 0; i < s.lastErrCount && i < ErrorHistory::CAPACITY; i++) {
        if (i) p.print(',');
        p.print("{\"code\":");
        p.print((unsigned)s.lastErr[i].code);
        p.print(",\"msg\":\"");
        json_escape::writeEscaped(p, s.lastErr[i].msg);
        p.print("\",\"active\":");
        p.print(s.lastErr[i].active ? "true" : "false");
        p.print('}');
    }
    p.print(']');
}

inline void printTempSensorObject(Print& p, const StatusSnapshot::TempSensor& ts) {
    p.print('{');
    bool sc = false;
    comma(p, &sc);
    p.print("\"ok\":");
    p.print(ts.valid ? "true" : "false");
    comma(p, &sc);
    p.print("\"t\":");
    if (ts.valid)
        p.print(ts.t);
    else
        p.print("null");
    p.print('}');
}

inline void printTimeObject(Print& p, const StatusSnapshot& s) {
    p.print('{');
    bool c = false;
    comma(p, &c);
    p.print("\"epoch\":");
    p.print(static_cast<unsigned long>(s.epochUtc));
    comma(p, &c);
    p.print("\"synced\":");
    p.print(s.timeSynced ? "true" : "false");
    comma(p, &c);
    p.print("\"stale\":");
    p.print(s.timeStale ? "true" : "false");
    comma(p, &c);
    p.print("\"tz\":");
    p.print(static_cast<long>(s.tzOffsetHours));
    p.print('}');
}

inline bool csqChanged(const StatusSnapshot& cur, const StatusSnapshot& prev) {
    return cur.csqRssi != prev.csqRssi;
}

inline bool timeMetaChanged(const StatusSnapshot& cur, const StatusSnapshot& prev) {
    if (cur.timeSynced != prev.timeSynced) return true;
    if (cur.timeStale != prev.timeStale) return true;
    if (cur.tzOffsetHours != prev.tzOffsetHours) return true;
    return false;
}

bool voltageChanged(const StatusSnapshot& cur, const StatusSnapshot& prev, float eps) {
    if (cur.voltageValid != prev.voltageValid) return true;
    if (!cur.voltageValid) return false;
    return floatChanged(cur.voltage, prev.voltage, eps);
}

bool tempSensorChanged(const StatusSnapshot::TempSensor& cur, const StatusSnapshot::TempSensor& prev,
                       float eps) {
    if (cur.id != prev.id) return true;
    if (!cur.id) return false;
    if (cur.valid != prev.valid) return true;
    if (!cur.valid) return false;
    return floatChanged(cur.t, prev.t, eps);
}

bool anyTempChanged(const StatusSnapshot& cur, const StatusSnapshot& prev, float eps) {
    for (int i = 0; i < HardwareLimits::SENSORS; i++) {
        if (tempSensorChanged(cur.tempSensors[i], prev.tempSensors[i], eps)) return true;
    }
    return false;
}

bool anyInputChanged(const StatusSnapshot& cur, const StatusSnapshot& prev) {
    for (int i = 0; i < HardwareLimits::INPUTS; i++) {
        if (cur.inputState[i] != prev.inputState[i]) return true;
    }
    return false;
}

bool anyRelayChanged(const StatusSnapshot& cur, const StatusSnapshot& prev) {
    for (int i = 0; i < HardwareLimits::RELAYS; i++) {
        if (cur.relayState[i] != prev.relayState[i]) return true;
    }
    return false;
}

bool anyTriggerChanged(const StatusSnapshot& cur, const StatusSnapshot& prev, const BaseConfig& cfg) {
    for (uint8_t i = 0; i < cfg.input_triggers_count && i < Limits::MAX_TRIGGERS; i++) {
        if (!cfg.input_triggers[i].id) continue;
        if (cur.inputTriggerRuntime[i] != prev.inputTriggerRuntime[i]) return true;
    }
    for (uint8_t i = 0; i < cfg.temperature_triggers_count && i < Limits::MAX_TRIGGERS; i++) {
        if (!cfg.temperature_triggers[i].id) continue;
        if (cur.tempTriggerRuntime[i] != prev.tempTriggerRuntime[i]) return true;
    }
    return false;
}

bool programIdsChanged(const StatusSnapshot& cur, const StatusSnapshot& prev) {
    if (cur.programRunning != prev.programRunning) return true;
    if (cur.currentProgramId != prev.currentProgramId) return true;
    if (cur.lastProgramId != prev.lastProgramId) return true;
    return false;
}

bool timerRemainingChanged(const StatusSnapshot& cur, const StatusSnapshot& prev) {
    if (cur.programRunning != prev.programRunning) return true;
    const uint32_t a = cur.timerRemainingSec;
    const uint32_t b = prev.timerRemainingSec;
    const uint32_t d = (a > b) ? (a - b) : (b - a);
    return d >= JsonBytes::Mqtt::STATUS_TIMER_EPS_SEC;
}

void printInputsByIdFull(Print& p, const StatusSnapshot& s) {
    p.print('{');
    bool ik = false;
    for (int i = 0; i < HardwareLimits::INPUTS; i++) {
        comma(p, &ik);
        ChannelSilk::printJsonKey(p, ChannelSilk::numberFromSlot(static_cast<uint8_t>(i), ChannelSilk::Kind::Input),
                                  ChannelSilk::Kind::Input);
        p.print(s.inputState[i] ? "true" : "false");
    }
    p.print('}');
}

void printRelaysByIdFull(Print& p, const StatusSnapshot& s) {
    p.print('{');
    bool rk = false;
    for (int i = 0; i < HardwareLimits::RELAYS; i++) {
        comma(p, &rk);
        ChannelSilk::printJsonKey(p, ChannelSilk::numberFromSlot(static_cast<uint8_t>(i), ChannelSilk::Kind::Relay),
                                  ChannelSilk::Kind::Relay);
        p.print(s.relayState[i] ? "true" : "false");
    }
    p.print('}');
}

void printTempSensorsByIdFull(Print& p, const StatusSnapshot& s) {
    p.print('{');
    bool sk = false;
    for (int i = 0; i < HardwareLimits::SENSORS; i++) {
        if (!s.tempSensors[i].id) continue;
        comma(p, &sk);
        ChannelSilk::printJsonKey(p, s.tempSensors[i].id, ChannelSilk::Kind::Sensor);
        printTempSensorObject(p, s.tempSensors[i]);
    }
    p.print('}');
}

void printInputTriggersFull(Print& p, const StatusSnapshot& s, const BaseConfig& cfg) {
    p.print('{');
    bool ik = false;
    for (uint8_t i = 0; i < cfg.input_triggers_count; i++) {
        const uint16_t id = cfg.input_triggers[i].id;
        if (!id) continue;
        comma(p, &ik);
        char keybuf[16];
        snprintf(keybuf, sizeof keybuf, "\"%u\":", (unsigned)id);
        p.print(keybuf);
        p.print((i < Limits::MAX_TRIGGERS) && s.inputTriggerRuntime[i] ? "true" : "false");
    }
    p.print('}');
}

void printTempTriggersFull(Print& p, const StatusSnapshot& s, const BaseConfig& cfg) {
    p.print('{');
    bool tk = false;
    for (uint8_t i = 0; i < cfg.temperature_triggers_count; i++) {
        const uint16_t id = cfg.temperature_triggers[i].id;
        if (!id) continue;
        comma(p, &tk);
        char keybuf[16];
        snprintf(keybuf, sizeof keybuf, "\"%u\":", (unsigned)id);
        p.print(keybuf);
        p.print((i < Limits::MAX_TRIGGERS) && s.tempTriggerRuntime[i] ? "true" : "false");
    }
    p.print('}');
}

} // namespace

bool mqttStatusHasSignificantChanges(const StatusSnapshot& cur, const StatusSnapshot& prev,
                                     const BaseConfig& cfg) {
    if (strcmp(cur.modeName, prev.modeName) != 0) return true;
    if (timeMetaChanged(cur, prev)) return true;
    if (anyInputChanged(cur, prev)) return true;
    if (anyRelayChanged(cur, prev)) return true;
    if (cur.engineRunning != prev.engineRunning) return true;
    if (voltageChanged(cur, prev, StateEdge::VOLTAGE_EPS_V)) return true;
    if (anyTempChanged(cur, prev, StateEdge::TEMP_EPS_C)) return true;
    if (csqChanged(cur, prev)) return true;
    if (programIdsChanged(cur, prev)) return true;
    if (timerRemainingChanged(cur, prev)) return true;
    if (cur.thermostatRuntime != prev.thermostatRuntime) return true;
    if (cur.thermostatAllowed != prev.thermostatAllowed) return true;
    if (cur.batterySaverRuntime != prev.batterySaverRuntime) return true;
    if (cur.batterySaverAllowed != prev.batterySaverAllowed) return true;
    if (anyTriggerChanged(cur, prev, cfg)) return true;
    return false;
}

bool mqttStatusHasEdgeChanges(const StatusSnapshot& cur, const StatusSnapshot& prev,
                              const BaseConfig& cfg) {
    if (strcmp(cur.modeName, prev.modeName) != 0) return true;
    if (anyInputChanged(cur, prev)) return true;
    if (anyRelayChanged(cur, prev)) return true;
    if (cur.engineRunning != prev.engineRunning) return true;
    if (voltageChanged(cur, prev, StateEdge::VOLTAGE_EPS_V)) return true;
    if (anyTempChanged(cur, prev, StateEdge::TEMP_EPS_C)) return true;
    if (programIdsChanged(cur, prev)) return true;
    if (cur.thermostatRuntime != prev.thermostatRuntime) return true;
    if (cur.thermostatAllowed != prev.thermostatAllowed) return true;
    if (cur.batterySaverRuntime != prev.batterySaverRuntime) return true;
    if (cur.batterySaverAllowed != prev.batterySaverAllowed) return true;
    if (anyTriggerChanged(cur, prev, cfg)) return true;
    return false;
}

void emitMqttStatusJson(const StatusSnapshot& s, const BaseConfig& cfg, Print& p) {
    bool c = false;
    p.print('{');

    comma(p, &c);
    p.print("\"full\":true");

    comma(p, &c);
    p.print("\"seq\":");
    p.print(static_cast<unsigned long>(s.seq));

    comma(p, &c);
    p.print("\"uptime\":");
    p.print(static_cast<unsigned long>(s.uptimeSec));

    comma(p, &c);
    p.print("\"mode\":\"");
    p.print(s.modeName ? s.modeName : "");
    p.print('"');

    comma(p, &c);
    p.print("\"time\":");
    printTimeObject(p, s);

    comma(p, &c);
    p.print("\"io\":{");
    {
        bool h = false;
        comma(p, &h);
        p.print("\"voltage\":");
        if (s.voltageValid)
            p.print(s.voltage);
        else
            p.print("null");
        comma(p, &h);
        p.print("\"engine\":");
        p.print(s.engineRunning ? "true" : "false");
        comma(p, &h);
        p.print("\"inputs\":");
        printInputsByIdFull(p, s);
        comma(p, &h);
        p.print("\"relays\":");
        printRelaysByIdFull(p, s);
        comma(p, &h);
        p.print("\"temps\":");
        printTempSensorsByIdFull(p, s);
    }
    p.print('}');

    comma(p, &c);
    p.print("\"csq\":");
    p.print(static_cast<long>(s.csqRssi));

    comma(p, &c);
    p.print("\"program\":{");
    {
        bool pr = false;
        comma(p, &pr);
        p.print("\"running\":");
        p.print(s.programRunning ? "true" : "false");
        comma(p, &pr);
        p.print("\"current\":");
        if (s.programRunning) {
            p.print(s.currentProgramId);
        } else {
            p.print("null");
        }
        comma(p, &pr);
        p.print("\"last\":");
        p.print(s.lastProgramId);
        comma(p, &pr);
        p.print("\"timerRemaining\":");
        p.print(static_cast<unsigned long>(s.timerRemainingSec));
    }
    p.print('}');

    comma(p, &c);
    p.print("\"runtime\":{");
    {
        bool rr = false;
        comma(p, &rr);
        p.print("\"thermostat\":");
        p.print(s.thermostatRuntime ? "true" : "false");
        comma(p, &rr);
        p.print("\"thermostatAllowed\":");
        p.print(s.thermostatAllowed ? "true" : "false");
        comma(p, &rr);
        p.print("\"batterySaver\":");
        p.print(s.batterySaverRuntime ? "true" : "false");
        comma(p, &rr);
        p.print("\"batterySaverAllowed\":");
        p.print(s.batterySaverAllowed ? "true" : "false");
        comma(p, &rr);
        p.print("\"inputTriggersById\":");
        printInputTriggersFull(p, s, cfg);
        comma(p, &rr);
        p.print("\"tempTriggersById\":");
        printTempTriggersFull(p, s, cfg);
    }
    p.print('}');

    p.print('}');
}

static void printHashHex8(Print& p, uint32_t h) {
    char buf[9];
    snprintf(buf, sizeof buf, "%08x", (unsigned)h);
    p.print(buf);
}

void emitMqttMetaJson(const char* fwVersion, uint8_t proto, uint32_t prgListFnv, uint32_t hwMapFnv,
                      uint32_t trigMapFnv, Print& p) {
    p.print("{\"fw\":\"");
    json_escape::writeEscaped(p, fwVersion ? fwVersion : "");
    p.print("\",\"proto\":");
    p.print(static_cast<unsigned>(proto));
    p.print(",\"prgList\":\"");
    printHashHex8(p, prgListFnv);
    p.print("\",\"hwMap\":\"");
    printHashHex8(p, hwMapFnv);
    p.print("\",\"trigMap\":\"");
    printHashHex8(p, trigMapFnv);
    p.print("\"}");
}

void emitMqttErrPackJson(const ErrorSnapshotEntry* events, uint8_t n, const int32_t* epochs, Print& p) {
    p.print("{\"events\":[");
    if (events && epochs) {
        for (uint8_t i = 0; i < n && i < ErrorHistory::CAPACITY; i++) {
            if (i) p.print(',');
            p.print("{\"t\":");
            p.print(static_cast<long>(epochs[i]));
            p.print(",\"code\":");
            p.print(static_cast<unsigned>(events[i].code));
            p.print(",\"active\":");
            p.print(events[i].active ? "true" : "false");
            p.print('}');
        }
    }
    p.print("]}");
}

void emitMqttStatusDeltaJson(const StatusSnapshot& cur, const StatusSnapshot& prev, const BaseConfig& cfg,
                             Print& p) {
    bool c = false;
    p.print('{');

    comma(p, &c);
    p.print("\"full\":false");

    comma(p, &c);
    p.print("\"seq\":");
    p.print(static_cast<unsigned long>(cur.seq));

    if (cur.uptimeSec != prev.uptimeSec) {
        comma(p, &c);
        p.print("\"uptime\":");
        p.print(static_cast<unsigned long>(cur.uptimeSec));
    }

    if (strcmp(cur.modeName, prev.modeName) != 0) {
        comma(p, &c);
        p.print("\"mode\":\"");
        p.print(cur.modeName ? cur.modeName : "");
        p.print('"');
    }

    if (timeMetaChanged(cur, prev)) {
        comma(p, &c);
        p.print("\"time\":");
        printTimeObject(p, cur);
    }

    const bool hwIn = anyInputChanged(cur, prev);
    const bool hwRel = anyRelayChanged(cur, prev);
    const bool hwEng = cur.engineRunning != prev.engineRunning;
    const bool hwV = voltageChanged(cur, prev, StateEdge::VOLTAGE_EPS_V);
    const bool hwTemp = anyTempChanged(cur, prev, StateEdge::TEMP_EPS_C);
    if (hwIn || hwRel || hwEng || hwV || hwTemp) {
        comma(p, &c);
        p.print("\"io\":{");
        bool h = false;
        if (hwV) {
            comma(p, &h);
            p.print("\"voltage\":");
            if (cur.voltageValid)
                p.print(cur.voltage);
            else
                p.print("null");
        }
        if (hwEng) {
            comma(p, &h);
            p.print("\"engine\":");
            p.print(cur.engineRunning ? "true" : "false");
        }
        if (hwIn) {
            comma(p, &h);
            p.print("\"inputs\":{");
            bool ik = false;
            for (int i = 0; i < HardwareLimits::INPUTS; i++) {
                if (cur.inputState[i] == prev.inputState[i]) continue;
                comma(p, &ik);
                ChannelSilk::printJsonKey(p, ChannelSilk::numberFromSlot(static_cast<uint8_t>(i), ChannelSilk::Kind::Input),
                                          ChannelSilk::Kind::Input);
                p.print(cur.inputState[i] ? "true" : "false");
            }
            p.print('}');
        }
        if (hwRel) {
            comma(p, &h);
            p.print("\"relays\":{");
            bool rk = false;
            for (int i = 0; i < HardwareLimits::RELAYS; i++) {
                if (cur.relayState[i] == prev.relayState[i]) continue;
                comma(p, &rk);
                ChannelSilk::printJsonKey(p, ChannelSilk::numberFromSlot(static_cast<uint8_t>(i), ChannelSilk::Kind::Relay),
                                          ChannelSilk::Kind::Relay);
                p.print(cur.relayState[i] ? "true" : "false");
            }
            p.print('}');
        }
        if (hwTemp) {
            comma(p, &h);
            p.print("\"temps\":{");
            bool sk = false;
            for (int i = 0; i < HardwareLimits::SENSORS; i++) {
                if (!cur.tempSensors[i].id) continue;
                if (!tempSensorChanged(cur.tempSensors[i], prev.tempSensors[i], StateEdge::TEMP_EPS_C)) continue;
                comma(p, &sk);
                ChannelSilk::printJsonKey(p, cur.tempSensors[i].id, ChannelSilk::Kind::Sensor);
                printTempSensorObject(p, cur.tempSensors[i]);
            }
            p.print('}');
        }
        p.print('}');
    }

    if (csqChanged(cur, prev)) {
        comma(p, &c);
        p.print("\"csq\":");
        p.print(static_cast<long>(cur.csqRssi));
    }

    const bool progIds = programIdsChanged(cur, prev);
    const bool progTimer = timerRemainingChanged(cur, prev);
    if (progIds || progTimer) {
        comma(p, &c);
        p.print("\"program\":{");
        bool pr = false;
        if (cur.programRunning != prev.programRunning) {
            comma(p, &pr);
            p.print("\"running\":");
            p.print(cur.programRunning ? "true" : "false");
        }
        if (progIds) {
            if (cur.programRunning) {
                comma(p, &pr);
                p.print("\"current\":");
                p.print(cur.currentProgramId);
            } else if (prev.programRunning) {
                comma(p, &pr);
                p.print("\"current\":null");
            }
            if (cur.lastProgramId != prev.lastProgramId) {
                comma(p, &pr);
                p.print("\"last\":");
                p.print(cur.lastProgramId);
            }
        }
        if (progTimer) {
            comma(p, &pr);
            p.print("\"timerRemaining\":");
            p.print(static_cast<unsigned long>(cur.timerRemainingSec));
        }
        p.print('}');
    }

    const bool rtThermo = cur.thermostatRuntime != prev.thermostatRuntime;
    const bool rtThermoAllowed = cur.thermostatAllowed != prev.thermostatAllowed;
    const bool rtBatt = cur.batterySaverRuntime != prev.batterySaverRuntime;
    const bool rtBattAllowed = cur.batterySaverAllowed != prev.batterySaverAllowed;
    const bool rtTrig = anyTriggerChanged(cur, prev, cfg);
    if (rtThermo || rtThermoAllowed || rtBatt || rtBattAllowed || rtTrig) {
        comma(p, &c);
        p.print("\"runtime\":{");
        bool rr = false;
        if (rtThermo) {
            comma(p, &rr);
            p.print("\"thermostat\":");
            p.print(cur.thermostatRuntime ? "true" : "false");
        }
        if (rtThermoAllowed) {
            comma(p, &rr);
            p.print("\"thermostatAllowed\":");
            p.print(cur.thermostatAllowed ? "true" : "false");
        }
        if (rtBatt) {
            comma(p, &rr);
            p.print("\"batterySaver\":");
            p.print(cur.batterySaverRuntime ? "true" : "false");
        }
        if (rtBattAllowed) {
            comma(p, &rr);
            p.print("\"batterySaverAllowed\":");
            p.print(cur.batterySaverAllowed ? "true" : "false");
        }
        if (rtTrig) {
            bool anyIn = false;
            for (uint8_t i = 0; i < cfg.input_triggers_count && i < Limits::MAX_TRIGGERS; i++) {
                if (!cfg.input_triggers[i].id) continue;
                if (cur.inputTriggerRuntime[i] != prev.inputTriggerRuntime[i]) {
                    anyIn = true;
                    break;
                }
            }
            if (anyIn) {
                comma(p, &rr);
                p.print("\"inputTriggersById\":{");
                bool ik = false;
                for (uint8_t i = 0; i < cfg.input_triggers_count && i < Limits::MAX_TRIGGERS; i++) {
                    const uint16_t id = cfg.input_triggers[i].id;
                    if (!id) continue;
                    if (cur.inputTriggerRuntime[i] == prev.inputTriggerRuntime[i]) continue;
                    comma(p, &ik);
                    char keybuf[16];
                    snprintf(keybuf, sizeof keybuf, "\"%u\":", (unsigned)id);
                    p.print(keybuf);
                    p.print(cur.inputTriggerRuntime[i] ? "true" : "false");
                }
                p.print('}');
            }

            bool anyTempTrig = false;
            for (uint8_t i = 0; i < cfg.temperature_triggers_count && i < Limits::MAX_TRIGGERS; i++) {
                if (!cfg.temperature_triggers[i].id) continue;
                if (cur.tempTriggerRuntime[i] != prev.tempTriggerRuntime[i]) {
                    anyTempTrig = true;
                    break;
                }
            }
            if (anyTempTrig) {
                comma(p, &rr);
                p.print("\"tempTriggersById\":{");
                bool tk = false;
                for (uint8_t i = 0; i < cfg.temperature_triggers_count && i < Limits::MAX_TRIGGERS; i++) {
                    const uint16_t id = cfg.temperature_triggers[i].id;
                    if (!id) continue;
                    if (cur.tempTriggerRuntime[i] == prev.tempTriggerRuntime[i]) continue;
                    comma(p, &tk);
                    char keybuf[16];
                    snprintf(keybuf, sizeof keybuf, "\"%u\":", (unsigned)id);
                    p.print(keybuf);
                    p.print(cur.tempTriggerRuntime[i] ? "true" : "false");
                }
                p.print('}');
            }
        }
        p.print('}');
    }

    p.print('}');
}
