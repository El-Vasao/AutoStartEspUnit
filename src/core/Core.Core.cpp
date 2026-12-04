// src/core/Core.Core.cpp
#include "core/Core.h"
#include "common/EspHal.h"
#include "core/internal/CorePrivate.h"

#include "config/Config.h"
#include "config/DefaultConfig.h"
#include "config/VehicleRules.h"
#include "common/Logger.h"
#include "common/Constants.h"
#include "fs/FsManager.h"
#include "web/WebServer.h"
#include "core/FlashCommitCoordinator.h"
#include "core/CoreHardRestart.h"

#include <WiFi.h>
#include "esp_bt.h"

Core core;
CorePrivate g_coreImpl;

namespace {
static void wdtFeedThunk(void* ctx) {
    static_cast<Core*>(ctx)->feedWatchdog();
}

static void cooperateThunk(void* ctx) {
    static_cast<Core*>(ctx)->cooperate();
}

static void requestRebootThunk(void* ctx, uint32_t delayMs) {
    static_cast<Core*>(ctx)->requestReboot(delayMs);
}

static bool startProgramThunk(void* ctx, uint8_t programId) {
    return static_cast<Core*>(ctx)->getProgramExecutor().start(programId);
}

static void stopProgramThunk(void* ctx) {
    static_cast<Core*>(ctx)->getProgramExecutor().stop();
}

static void startOtaUpdateThunk(void* ctx) {
    static_cast<Core*>(ctx)->startOTAUpdate();
}

static void factoryResetThunk(void* ctx) {
    static_cast<Core*>(ctx)->factoryReset();
}

static bool setThermostatThunk(void* ctx, bool en) {
    return static_cast<Core*>(ctx)->setThermostatRuntime(en);
}

static bool setBatterySaverThunk(void* ctx, bool en) {
    return static_cast<Core*>(ctx)->setBatterySaverRuntime(en);
}

static bool setInputRuntimeThunk(void* ctx, uint16_t id, bool en) {
    Core* c = static_cast<Core*>(ctx);
    const int8_t idx = c->getInputs().findIndexById(id);
    if (idx < 0) return false;
    c->getInputs().setRuntimeEnabled((uint8_t)idx, en);
    return true;
}

static bool setInputTriggerThunk(void* ctx, uint16_t id, bool en) {
    Core* c = static_cast<Core*>(ctx);
    const auto& cfg = config.getBase();
    for (uint8_t i = 0; i < cfg.input_triggers_count && i < Limits::MAX_TRIGGERS; i++) {
        if (cfg.input_triggers[i].id == id) {
            c->setTriggerRuntime(i, en);
            return true;
        }
    }
    return false;
}

static bool setTempTriggerThunk(void* ctx, uint16_t id, bool en) {
    Core* c = static_cast<Core*>(ctx);
    const auto& cfg = config.getBase();
    for (uint8_t i = 0; i < cfg.temperature_triggers_count && i < Limits::MAX_TRIGGERS; i++) {
        if (cfg.temperature_triggers[i].id == id) {
            c->setTempTriggerRuntime(i, en);
            return true;
        }
    }
    return false;
}

static bool wakeWifiApThunk(void* ctx, bool en) {
    if (!en) return false;
    return static_cast<Core*>(ctx)->wakeWifiApFromSilent();
}

static void requestModemRebootThunk(void* ctx) {
    static_cast<Core*>(ctx)->getGSM().requestModemReboot();
}

static void otaOnUploadOpenedThunk(void* ctx) {
    static_cast<Core*>(ctx)->onOtaHttpUploadStreamOpenedFromWeb();
}

static bool otaFeedThunk(void* ctx, const uint8_t* data, size_t len) {
    return static_cast<Core*>(ctx)->otaStreamFeed(data, len);
}

static bool otaFinishThunk(void* ctx) {
    return static_cast<Core*>(ctx)->otaStreamFinish();
}

static void otaAbortThunk(void* ctx) {
    static_cast<Core*>(ctx)->otaStreamAbort();
}

static void otaNotifyCompleteThunk(void* ctx, bool ok) {
    static_cast<Core*>(ctx)->notifyOtaHttpUploadComplete(ok);
}

static bool otaIsModeThunk(void* ctx) {
    return static_cast<Core*>(ctx)->getMode() == CoreMode::OTA_UPDATE;
}

static void logHeapTag_(const char* tag) {
    logger.log(LogModule::Core, "heap %s: free=%u maxBlk=%u frag=%u%%\n", tag, (unsigned)espHalFreeHeap(),
               (unsigned)espHalMaxBlock(), (unsigned)0 /* фрагментация кучи неприменима на ESP32 */);
}

static void drainDeferredOtaFromWebUpload_(CorePrivate& impl) {
    if (!impl.pendingDeferredOtaFromWebUpload) return;
    impl.pendingDeferredOtaFromWebUpload = false;
    const CoreMode cur = impl.modeManager.getCurrentMode();
    if (cur != CoreMode::NORMAL && cur != CoreMode::SETUP_AP && cur != CoreMode::EMERGENCY_AP) {
        // Загрузка уже пошла, а режим её не принимает: сессия Failed и ответ ошибкой, без тихого сброса.
        logger.log(LogModule::Core, "OTA upload refused in mode %u\n", (unsigned)cur);
        impl.otaHandler.streamAbort();
        impl.otaHandler.notifyHttpUploadComplete(false);
        return;
    }
    impl.otaReturnMode = cur;
    logHeapTag_("before deferred OTA switch");
    // Автомат потока уже запущен в onOtaHttpUploadStreamOpenedFromWeb — не сбрасывать его.
    impl.modeManager.switchMode(CoreMode::OTA_UPDATE);
    logHeapTag_("after deferred OTA switch");
}

} // namespace

Core::Core()
    : _impl(&g_coreImpl) {
    _modeHandlers[static_cast<size_t>(CoreMode::BOOT)] = &Core::handleBoot;
    _modeHandlers[static_cast<size_t>(CoreMode::EMERGENCY_AP)] = &Core::handleEmergencyAP;
    _modeHandlers[static_cast<size_t>(CoreMode::SETUP_AP)] = &Core::handleSetupAP;
    _modeHandlers[static_cast<size_t>(CoreMode::NORMAL)] = &Core::handleNormal;
    _modeHandlers[static_cast<size_t>(CoreMode::NORMAL_SILENT)] = &Core::handleNormalSilent;
    _modeHandlers[static_cast<size_t>(CoreMode::OTA_UPDATE)] = &Core::handleOTAUpdate;
}

bool Core::begin() {
    CorePrivate& impl = *_impl;
    impl.pendingHardRestart = false;
    impl.pendingDeferredOtaFromWebUpload = false;
    impl.bootStage = CorePrivate::BootStage::InitWiFiOff;
    impl.bootTargetMode = CoreMode::BOOT;
    impl.bootConfigLoaded = false;

    logger.log(LogModule::Core, "start\n");
    logger.log(LogModule::Core, "reset reason: %s\n", getResetReason());

    // На этом изделии BLE не используется: отпустить контроллер и хост, чтобы радио не стартовало в эту загрузку.
    {
        const esp_err_t btErr = esp_bt_mem_release(ESP_BT_MODE_BLE);
        logger.log(LogModule::Core, "freeing BT memory: %s\n", esp_err_to_name(btErr));
    }

    if (!espHalChipIdValid()) return false;

    espHalWdtEnable();
    impl.lastWdtFeed = millis();

    config.setWdtPort(WdtPort{this, wdtFeedThunk, cooperateThunk});

    impl.ports.wdt = WdtPort{this, wdtFeedThunk, cooperateThunk};
    impl.ports.control = AppControlPort{
        this,
        requestRebootThunk,
        startProgramThunk,
        stopProgramThunk,
        startOtaUpdateThunk,
        factoryResetThunk,
        setThermostatThunk,
        setBatterySaverThunk,
        setInputRuntimeThunk,
        setInputTriggerThunk,
        setTempTriggerThunk,
        wakeWifiApThunk,
        requestModemRebootThunk,
    };
    impl.ports.ota = OtaStreamPort{
        this,
        otaOnUploadOpenedThunk,
        otaFeedThunk,
        otaFinishThunk,
        otaAbortThunk,
        otaNotifyCompleteThunk,
        otaIsModeThunk,
    };
    impl.mqtt.setAppPorts(&impl.ports);
    webServer.setAppPorts(&impl.ports);
    logger.log(LogModule::Core, "begin() completed\n");
    impl.modeManager.init(webServer, impl.gsm, impl.mqtt, config, impl.otaHandler);
    impl.modeManager.switchMode(CoreMode::BOOT);
    return true;
}

void Core::updateEngineRunning() {
    CorePrivate& impl = *_impl;
    const auto& vcfg = config.getBase().vehicle;

    bool useInput = (strcmp(vcfg.engine_detection_source, "input") == 0);
    if (useInput) {
        const int8_t idx = impl.inputs.findIndexById(vcfg.engine_input_id);
        impl.engineRunning = (idx >= 0) ? impl.inputs.getState((uint8_t)idx) : false;
        return;
    }

    if (!impl.sensors.isVoltageValid()) return;
    float v = impl.sensors.getVoltage();
    // Гистерезис: выше «заведён» — работает, не выше «заглушен» — стоит, полоса — без изменений.
    vehicle_rules::applyEngineRunningHysteresis(impl.engineRunning, v,
                                                vcfg.engine_running_voltage_threshold,
                                                vcfg.engine_stopped_voltage_threshold);
}

void Core::serviceCellularLink() {
    CorePrivate& impl = *_impl;
    impl.cellular.service();
}

void Core::suspendCellularLink() {
    CorePrivate& impl = *_impl;
    impl.cellular.suspend();
}

bool Core::otaStreamFeed(const uint8_t* data, size_t len) {
    return _impl->otaHandler.enqueueHttpBytes(data, len);
}

bool Core::otaStreamFinish() {
    return _impl->otaHandler.markHttpFinal();
}

void Core::otaStreamAbort() {
    _impl->otaHandler.streamAbort();
}

void Core::update() {
    CorePrivate& impl = *_impl;
    feedWatchdog();
    logger.flushDeferred();
    if (impl.pendingHardRestart) {
        coreHardRestartNow();
    }
    updateUptime();

    const uint32_t now = millis();

    if (getMode() == CoreMode::BOOT) {
        performPeriodicTasks(now);

        if (impl.programExecutor.isRunning()) {
            if (flashCommit.isPending()) {
                static uint32_t lastDeferredBusyLog = 0;
                if (now - lastDeferredBusyLog >= Timing::DEFERRED_FLASH_BUSY_LOG_MS) {
                    lastDeferredBusyLog = now;
                    logger.log(LogModule::Core, "deferred flash write paused: program running\n");
                }
            }
        }

        cooperate();

        if (impl.rebootRequested && (int32_t)(now - impl.rebootAtMs) >= 0) {
            impl.rebootRequested = false;
            reboot();
            return;
        }

        handleBoot();

        if (getMode() != CoreMode::BOOT) {
            webServer.update();
            drainDeferredOtaFromWebUpload_(impl);
            size_t modeIndex = static_cast<size_t>(impl.modeManager.getCurrentMode());
            if (modeIndex < sizeof(_modeHandlers) / sizeof(_modeHandlers[0]) && _modeHandlers[modeIndex]) {
                (this->*_modeHandlers[modeIndex])();
            }
        }
        return;
    }

    performPeriodicTasks(now);
    webServer.update();
    drainDeferredOtaFromWebUpload_(impl);

    if (getMode() == CoreMode::OTA_UPDATE) {
        // Не фиксировать flash конфига и программ, пока поток Update/OTA владеет ФС.
    } else if (impl.programExecutor.isRunning()) {
        if (flashCommit.isPending()) {
            static uint32_t lastDeferredBusyLog = 0;
            if (now - lastDeferredBusyLog >= Timing::DEFERRED_FLASH_BUSY_LOG_MS) {
                lastDeferredBusyLog = now;
                logger.log(LogModule::Core, "deferred flash write paused: program running\n");
            }
        }
    } else {
        flashCommit.tick(*this);
    }
    cooperate();

    if (impl.rebootRequested && (int32_t)(now - impl.rebootAtMs) >= 0) {
        impl.rebootRequested = false;
        reboot();
        return;
    }

    size_t modeIndex = static_cast<size_t>(impl.modeManager.getCurrentMode());
    if (modeIndex < sizeof(_modeHandlers) / sizeof(_modeHandlers[0]) && _modeHandlers[modeIndex]) {
        (this->*_modeHandlers[modeIndex])();
    }

    static uint32_t lastStatusBroadcast = 0;
    if (now - lastStatusBroadcast >= Timing::SSE_STATUS_INTERVAL_MS) {
        lastStatusBroadcast = now;
        sseBroadcastStatus();
    }
}

void Core::reboot() {
    logger.log(LogModule::Core, "reboot...\n");
    getMQTT().prepareRebootSpill();
    // Не yield()/delay() здесь: ранний reboot после укороченного begin() ломает __yield().
    coreHardRestartNow();
}

void Core::requestReboot(uint32_t delayMs) {
    CorePrivate& impl = *_impl;
    impl.rebootRequested = true;
    impl.rebootAtMs = millis() + delayMs;
}

RelayController& Core::getRelay() { return _impl->relay; }
SensorsController& Core::getSensors() { return _impl->sensors; }
DigitalInputs& Core::getInputs() { return _impl->inputs; }
ProgramExecutor& Core::getProgramExecutor() { return _impl->programExecutor; }
GsmController& Core::getGSM() { return _impl->gsm; }
MqttClient& Core::getMQTT() { return _impl->mqtt; }
ErrorManager& Core::getErrorManager() { return _impl->errorManager; }

