/**
 * @file GsmController.Fsm.ReadyError.cpp
 */
#include "gsm/GsmController.h"

#include "config/Config.h"
#include "core/Core.h"
#include "core/ErrorManager.h"
#include "common/Logger.h"

void GsmController::handleReady() {
    serviceVoice_(millis());
    if (modemServiceEpochBusy()) {
        return;
    }

    if (_userRebootRequested) {
        // Управляемая перезагрузка из UI/MQTT: сначала стоп TCP (иначе CIPSEND online=false
        // после CFUN залипает и INIT/MQTT не поднимаются), затем SAPBR↓, CFUN=1,1.
        const uint32_t now = millis();
        if (_rebootStep == 0) {
            _mqttHardDropPending = true;
            if (_rebootBusWaitSinceMs == 0) _rebootBusWaitSinceMs = now;
            if (_stack.tcp.isConnected() || _stack.tcp.isConnecting() || _stack.tcp.isBusBusy()) {
                _stack.tcp.stop("modem_reboot");
                if ((int32_t)(now - _rebootBusWaitSinceMs) < (int32_t)Gsm::BUS_WAIT_TIMEOUT_MS) {
                    return;
                }
                logger.log(LogModule::GsmController, "modem_reboot READY bus timeout — reset\n");
                _stack.tcp.reset();
                _stack.at.reset();
            }
            _rebootBusWaitSinceMs = 0;
            _rebootStep = 1;
            logger.log(LogModule::GsmController, "user requested modem reboot\n");
            if (!sendAt("AT+SAPBR=0,1", "SAPBR", AwaitKind::OK, Gsm::SAPBR_DEACT_TIMEOUT_MS)) {
                _rebootStep = 0; // повтор на следующем тике
            }
            return;
        }
        if (_rebootStep == 1) {
            if (_awaitOk || _awaitError || awaitTimedOut(millis())) {
                resetAwait();
                forceModemCfunReset_("modem_reboot_ready");
                _userRebootRequested = false;
                _rebootStep = 0;
                _rebootBusWaitSinceMs = 0;
                // После перезагрузки снова начать подъём.
                changeState(GsmState::INIT);
                return;
            }
            return;
        }
    }

    // Восстановление стека TCP исчерпано — опрос/reattach bearer (сначала статус в GPRS_ATTACH).
    if (_stack.tcp.consumeNeedsBearerReattach()) {
        logger.log(LogModule::GsmController, "TCP stack recovery exhausted, reconnect requested\n");
        _reattachRequested = true;
    }

    // APN* в конфиге сменился при ещё открытом bearer — переписать Contype/APN через reattach.
    if (!_reattachRequested && _apnAppliedValid && !apnMatchesApplied_()) {
        logger.log(LogModule::GsmController, "APN config changed, reconnect requested\n");
        _reattachRequested = true;
    }

    // Устойчивость: PDP DEACT — обрыв bearer, CLOSED — обрыв на уровне TCP.
    // Оба идут тем же путём паузы, что и requestReattach (без немедленного GPRS_ATTACH).
    if (_pdpDeactSeen) {
        _pdpDeactSeen = false;
        logger.log(LogModule::GsmController, "PDP DEACT seen (URC), reconnect requested\n");
        _reattachRequested = true;
    }
    if (_closedSeen) {
        _closedSeen = false;
        const uint32_t now = millis();
        if (_tcpClosedFirstMs == 0 || (now - _tcpClosedFirstMs) > Gsm::TCP_CLOSED_REATTACH_WINDOW_MS) {
            _tcpClosedFirstMs = now;
            _tcpClosedStreak = 1;
        } else if (_tcpClosedStreak < 255) {
            _tcpClosedStreak++;
        }
        logger.log(LogModule::GsmController, "TCP CLOSED (URC) series=%u\n", (unsigned)_tcpClosedStreak);
        if (_tcpClosedStreak >= Gsm::TCP_CLOSED_REATTACH_THRESHOLD) {
            logger.log(LogModule::GsmController, "TCP CLOSED threshold reached, reconnect requested\n");
            _reattachRequested = true;
        }
        // Иначе: MQTT/TCP переподключаются без дёрганья SAPBR.
    }

    // Диагностика: не трогать CSQ/COPS, пока сокет TCP поднят или подключается (общая нарезка UART).
    // Каскад времени: CCLK — только AT (допустим с MQTT CIP); уступить CIPSEND мягким промахом лёгкого пути.
    // Тяжёлые CIPGSMLOC/CNTP: отложить reattach до Idle (не рвать READY посреди каскада).
    const uint32_t now = millis();
    if (_timeStep != TimeStep::Idle) {
        if (_timeCclkOnly && _stack.tcp.isTcpEpochBusy()) {
            timeSoftMissCclkLite_("tcp_epoch");
        } else if (!_stack.tcp.isTcpEpochBusy()) {
            serviceTimeSync(now);
            return;
        }
    }

    if (_reattachRequested) {
        if (timeHeavySyncBusy()) {
            // Закончить CIPSHUT/CIPGSMLOC/CNTP до ухода из READY.
            return;
        }
        if (_timeCclkOnly) {
            timeSoftMissCclkLite_("reattach");
        }
        if (_reattachCooldownUntilMs == 0 || (int32_t)(now - _reattachCooldownUntilMs) >= 0) {
            leaveReadyForReattach_("ready");
            return;
        }
        // Пауза: оставаться в READY, запрос висит, ниже — редкая диагностика.
    }

    if (!_stack.tcp.isTcpEpochBusy() && !tcpSocketActive()) {
        if (now - _lastDiagMs >= Gsm::READY_SIGNAL_INTERVAL_MS) {
            _lastDiagMs = now;
            updateSignalQuality();
        }
        if (now - _lastOperatorMs >= Gsm::READY_OPERATOR_INTERVAL_MS) {
            _lastOperatorMs = now;
            readOperator();
        }
    }
}

void GsmController::handleError() {
    const uint32_t now = millis();

    // UI / SoftAP / debug MQTT reboot — не ждать конца L1–L4.
    if (_userRebootRequested) {
        serviceForcedModemReboot_();
        return;
    }

    // Пауза: ничего не делать до разрешённого времени.
    if (_cooldownUntilMs != 0 && (int32_t)(now - _cooldownUntilMs) < 0) {
        return;
    }

    // Если перезапуск запланирован и пауза прошла — выполнить сейчас.
    if (_restartPending) {
        _restartPending = false;
        _errorRecoveryCmdPending = false;
        _errorRecoveryBusSinceMs = 0;
        begin();
        return;
    }

    // Полные циклы L1–L4 исчерпаны: липкий сбой, редкие повторы до перезагрузки модема из UI / READY.
    if (_errorRecoveryCycles >= Gsm::ERROR_RECOVERY_MAX_CYCLES) {
        if (core.getErrorManager().get() != ErrorCode::GSM_NO_RESPONSE) {
            core.getErrorManager().set(ErrorCode::GSM_NO_RESPONSE);
        }
        logger.log(LogModule::GsmController, "recovery exhausted (cycles=%u) — wait %us or reboot from UI\n",
                   (unsigned)_errorRecoveryCycles,
                   (unsigned)(Gsm::ERROR_RECOVERY_EXHAUSTED_MS / 1000UL));
        _cooldownUntilMs = now + Gsm::ERROR_RECOVERY_EXHAUSTED_MS;
        _errorRecoveryCycles = 0; // ещё один медленный круг после долгого ожидания
        _recoveryLevel = 1;
        _restartPending = true;
        return;
    }

    // Окно времени подъёма: усилить восстановление, если застряли слишком долго.
    const uint32_t bringupAge = (now - _bringupStartMs);
    if (bringupAge > Gsm::BRINGUP_ESCALATE_MS && _recoveryLevel < 2) {
        _recoveryLevel = 2;
        ev(21, _recoveryLevel);
    }

    if (_recoveryLevel == 0) {
        _recoveryLevel = 1;
        ev(21, _recoveryLevel);
    }

    // L1: дешёвый перезапуск FSM.
    if (_recoveryLevel == 1) {
        logger.log(LogModule::GsmController, "recovery (level 1): FSM restart\n");
        _cooldownUntilMs = now + Gsm::ERROR_RECOVERY_DELAY_MS;
        _recoveryLevel = 2;
        _restartPending = true;
        return;
    }

    // L2: сброс стека TCP/IP (CIPSHUT), ждать свободную шину, затем запланировать перезапуск.
    if (_recoveryLevel == 2) {
        if (!_errorRecoveryCmdPending) {
            logger.log(LogModule::GsmController, "recovery (level 2): CIPSHUT\n");
            abortSmsTextModeEsc_();
            _stack.tcp.stop("recover");
            if (!_stack.at.enqueueHigh(
                    { "AT+CIPSHUT", Sim800Tcp::CIPSHUT_TIMEOUT_MS, atExpectMask(AtSession::Expect::Ok), nullptr, "CIPSHUT" })) {
                return; // повтор постановки в очередь на следующем тике
            }
            _errorRecoveryCmdPending = true;
            _errorRecoveryBusSinceMs = now;
            ev(22);
            return;
        }
        if (_stack.tcp.isBusBusy() || _stack.at.isBusy() || _stack.at.hasResult()) {
            if (_errorRecoveryBusSinceMs != 0 &&
                (int32_t)(now - _errorRecoveryBusSinceMs) >= (int32_t)Gsm::BUS_WAIT_TIMEOUT_MS) {
                logger.log(LogModule::GsmController, "recovery L2 bus timeout — reset, escalate to CFUN\n");
                _stack.tcp.reset();
                _stack.at.reset();
                _errorRecoveryCmdPending = false;
                _errorRecoveryBusSinceMs = 0;
                _recoveryLevel = 4;
                // fall through to L4 below
            } else {
                return;
            }
        } else {
            _errorRecoveryCmdPending = false;
            _errorRecoveryBusSinceMs = 0;
            _cooldownUntilMs = now + Gsm::ERROR_RECOVERY_COOLDOWN_MS;
            _recoveryLevel = 3;
            _restartPending = true;
            return;
        }
    }

    // L3: сброс bearer (закрытие SAPBR), ждать результат, затем запланировать перезапуск.
    if (_recoveryLevel == 3) {
        if (!_errorRecoveryCmdPending) {
            logger.log(LogModule::GsmController, "recovery (level 3): SAPBR reset\n");
            if (!_stack.at.enqueueHigh(
                    { "AT+SAPBR=0,1", Gsm::SAPBR_DEACT_TIMEOUT_MS, atExpectMask(AtSession::Expect::Ok), nullptr, "SAPBR0" })) {
                return;
            }
            beginAwait(AwaitKind::OK, Gsm::SAPBR_DEACT_TIMEOUT_MS);
            _errorRecoveryCmdPending = true;
            ev(23);
            return;
        }
        if (!(_awaitOk || _awaitError || awaitTimedOut(now))) {
            return;
        }
        resetAwait();
        _errorRecoveryCmdPending = false;
        _cooldownUntilMs = now + Gsm::ERROR_RECOVERY_COOLDOWN_MS;
        _recoveryLevel = 4;
        _restartPending = true;
        return;
    }

    // L4: сброс CFUN, затем перезапуск — считается одним полным циклом восстановления.
    logger.log(LogModule::GsmController, "recovery (level 4): CFUN reset (cycle %u/%u)\n",
               (unsigned)(_errorRecoveryCycles + 1), (unsigned)Gsm::ERROR_RECOVERY_MAX_CYCLES);
    const bool hadHardDrop = _mqttHardDropPending;
    forceModemCfunReset_("recovery_L4");
    // enqueue не удался — soft-reboot не отмечен (если не был раньше) → повторить L4.
    if (!hadHardDrop && !_mqttHardDropPending) {
        return;
    }
    if (_errorRecoveryCycles < 255) _errorRecoveryCycles++;
    _cooldownUntilMs = now + Gsm::POST_CFUN_QUIET_MS;
    _recoveryLevel = 1;
    _restartPending = true;
    _errorRecoveryBusSinceMs = 0;
    ev(24);
}
