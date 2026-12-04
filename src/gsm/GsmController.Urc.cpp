/**
 * @file GsmController.Urc.cpp
 * @brief URC/await слой GsmController: парсинг строк модема, ожидание OK/ERROR/+CREG/IP.
 *
 * Назначение:
 * - Разделить обработку входящих строк с приоритетом URC и «ожидания» (await) от FSM.
 * - Дать FSM простые флаги `_awaitOk/_awaitError/_awaitGotIp/...` без тяжёлых строковых операций.
 *
 * Память:
 * - Только фиксированные буферы и простые парсеры (`strtol`, `strstr`), без `String`.
 *
 * Запрещено:
 * - Добавлять сюда зависимость от web/mqtt и т.п. Это чисто GSM слой.
 */
#include "gsm/GsmController.h"

#include "gsm/GsmAtParse.h"
#include "core/Core.h"
#include "common/Logger.h"
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

void GsmController::resetAwait() {
    _await = AwaitKind::NONE;
    _awaitDeadlineMs = 0;
    _awaitOk = false;
    _awaitError = false;
    _awaitGotCreg = false;
    _awaitGotIp = false;
    _awaitCmdId = 0;
}

void GsmController::beginAwait(AwaitKind kind, uint32_t timeoutMs) {
    resetAwait();
    _await = kind;
    _awaitDeadlineMs = millis() + timeoutMs;
    _awaitCmdId = _cmdId;
}

bool GsmController::awaitTimedOut(uint32_t now) const {
    if (_await == AwaitKind::NONE) return false;
    return (int32_t)(now - _awaitDeadlineMs) >= 0;
}

static bool parseCopsQuotedOperator_(const char* line, char* out, size_t outCap) {
    if (!line || !out || outCap == 0) return false;
    const char* p = strstr(line, "+COPS:");
    if (!p) return false;
    const char* q = strchr(p, '"');
    if (!q) return false;
    q++;
    const char* r = strchr(q, '"');
    if (!r || r <= q) return false;
    size_t n = (size_t)(r - q);
    if (n >= outCap) n = outCap - 1;
    memcpy(out, q, n);
    out[n] = '\0';
    return out[0] != '\0';
}

void GsmController::onRxLine(const char* line) {
    if (!line || !line[0]) return;
    handleUrc(line);
    handleAwaitLine(line);
}

void GsmController::handleUrc(const char* line) {
    if (!line || !line[0]) return;
    if (strncmp(line, "+CSQ:", 5) == 0) {
        int rssi = -1;
        int ber = -1;
        if (sscanf(line, "+CSQ: %d,%d", &rssi, &ber) == 2) {
            _signalBer = (int16_t)ber;
            if (rssi >= 0 && rssi <= 31) {
                const int16_t prev = _signal;
                const int16_t delta =
                    (prev >= 0 && prev <= 31)
                        ? (int16_t)((rssi > prev) ? (rssi - prev) : (prev - rssi))
                        : Gsm::URC_RSSI_LOG_DELTA;
                if (delta >= Gsm::URC_RSSI_LOG_DELTA) {
                    const int dbm = -113 + 2 * rssi;
                    logger.log(LogModule::GsmController, "CSQ: rssi=%d (%d dBm) ber=%d\n", rssi, dbm, ber);
                }
                _signal = (int16_t)rssi;
            } else if (rssi >= 0) {
                _signal = (int16_t)rssi;
            }
        }
        return;
    }
    if (strncmp(line, "+COPS:", 6) == 0) {
        char tmp[TextBytes::Gsm::OPERATOR];
        if (parseCopsQuotedOperator_(line, tmp, sizeof(tmp)) && strcmp(tmp, _operator) != 0) {
            strlcpy(_operator, tmp, sizeof(_operator));
            logger.log(LogModule::GsmController, "operator: %s\n", _operator);
        }
        return;
    }
    if (strncmp(line, "+CNTP:", 6) == 0) {
        // SIMCom: 1=ok, 61=сеть, 62=DNS, 63=соединение, 64=ответ, 65=таймаут
        int code = -1;
        if (sscanf(line, "+CNTP: %d", &code) == 1) {
            if (code == 1) {
                _ntpUrcOk = true;
            } else {
                _ntpUrcFail = true;
            }
            const char* why = "?";
            switch (code) {
                case 1: why = "ok"; break;
                case 61: why = "network"; break;
                case 62: why = "dns"; break;
                case 63: why = "connect"; break;
                case 64: why = "response"; break;
                case 65: why = "timeout"; break;
                default: break;
            }
            logger.log(LogModule::GsmController, "CNTP URC code=%d (%s)\n", code, why);
        }
        return;
    }
    if (strncmp(line, "+CIPGSMLOC:", 11) == 0) {
        strlcpy(_cipgsmlocSnap, line, sizeof(_cipgsmlocSnap));
        int code = -1;
        if (sscanf(line, "+CIPGSMLOC: %d", &code) == 1) {
            logger.log(LogModule::GsmController, "CIPGSMLOC code=%d\n", code);
        } else {
            logger.log(LogModule::GsmController, "CIPGSMLOC %s\n", line);
        }
        return;
    }
    if (strncmp(line, "+CCLK:", 6) == 0) {
        strlcpy(_cclkSnap, line, sizeof(_cclkSnap));
        return;
    }
    if (strcmp(line, "RDY") == 0) {
        // Модем перезапустился сам — TCP-сессия мертва; не оставлять orphan CIPSEND/CIPCLOSE.
        ev(10);
        _stack.tcp.stop("modem_rdy");
        _stack.tcp.reset();
        gsmNoteModemSoftReboot(false);
        return;
    }
    if (strcmp(line, "Call Ready") == 0 || strcmp(line, "SMS Ready") == 0) {
        ev(10);
        return;
    }
    // Заметка: пересылка URC модема MQTT (+SM*) убрана — переход на TCP-транспорт с приоритетом URC.
    int8_t v = -1;
    if (gsm_at::parseCregStat(line, v)) {
        _cregStat = v;
        return;
    }
    if (gsm_at::parseCgattStat(line, v)) {
        _cgattStat = v;
        return;
    }
    if (strstr(line, "PDP DEACT") != nullptr) {
        _pdpDeactSeen = true;
        ev(11);
        return;
    }
    if (strcmp(line, "CLOSED") == 0) {
        _closedSeen = true;
        ev(12);
        return;
    }

    voiceHandleUrc_(line);
}

static bool isWordError_(const char* line) {
    if (!line) return false;
    return (strcmp(line, "NO CARRIER") == 0) ||
           (strcmp(line, "NO ANSWER") == 0) ||
           (strcmp(line, "BUSY") == 0);
}

void GsmController::handleAwaitLine(const char* line) {
    if (_await == AwaitKind::NONE) return;
    if (_awaitCmdId != _cmdId) return;
    if (!line || !line[0]) return;

    if (strcmp(line, "OK") == 0) {
        _awaitOk = true;
        return;
    }

    if (strcmp(line, "ERROR") == 0 || strstr(line, "+CME ERROR") != nullptr ||
        strstr(line, "+CMS ERROR") != nullptr || isWordError_(line)) {
        _awaitError = true;
        return;
    }

    if (_await == AwaitKind::CREG) {
        int8_t st = -1;
        if (gsm_at::parseCregStat(line, st)) {
            _cregStat = st;
            _awaitGotCreg = true;
            return;
        }
    }

    if (_await == AwaitKind::IP) {
        if (gsm_at::isIpv4Line(line) || gsm_at::sapbrLineHasUsableBearer(line)) {
            _awaitGotIp = true;
            return;
        }
    }
}
