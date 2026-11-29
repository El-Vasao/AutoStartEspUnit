#include <unity.h>

#include <string.h>
#include <string>

#include "Arduino.h"
#include "LogSink.h"
#include "config/Config.h"
#include "core/Core.h"
#include "core/ErrorManager.h"
#include "gsm/GsmController.h"
#include "gsm/GsmInitPhase.h"

// Восстанавливает GSM-настройки даже при падении ассерта внутри теста.
struct GsmConfigGuard {
    std::string apn;
    std::string user;
    std::string pass;
    GsmConfigGuard()
        : apn(config.testBase().gsm.apn),
          user(config.testBase().gsm.apn_user),
          pass(config.testBase().gsm.apn_pass) {}
    ~GsmConfigGuard() {
        strlcpy(config.testBase().gsm.apn, apn.c_str(), sizeof(config.testBase().gsm.apn));
        strlcpy(config.testBase().gsm.apn_user, user.c_str(), sizeof(config.testBase().gsm.apn_user));
        strlcpy(config.testBase().gsm.apn_pass, pass.c_str(), sizeof(config.testBase().gsm.apn_pass));
    }
};

struct GsmFsmTestAccess {
    static void init(GsmController& gsm) { gsm.handleInit(); }
    static void reg(GsmController& gsm) { gsm.handleRegistering(); }
    static void gprs(GsmController& gsm) { gsm.handleGprsSetup(); }
    static void attach(GsmController& gsm) { gsm.handleGprsAttach(); }
    static void getIp(GsmController& gsm) { gsm.handleGprsGetIp(); }
    static void rx(GsmController& gsm, const char* line) { gsm.onRxLine(line); }
    static void urc(GsmController& gsm, const char* line) { gsm.handleUrc(line); }
    static void awaitLine(GsmController& gsm, const char* line) { gsm.handleAwaitLine(line); }
    static void update(GsmController& gsm) { gsm.update(); }
    static void setState(GsmController& gsm, GsmState state) {
        gsm._state = state;
        gsm._stateStartTime = millis();
        gsm._lastCommandTime = 0;
        gsm._retryCount = 0;
        gsm.resetAwait();
    }
    static bool enqueueAt(GsmController& gsm, const char* cmd, uint8_t mask, uint32_t timeoutMs = 100) {
        AtSession::Request r{};
        r.cmd = cmd;
        r.timeoutMs = timeoutMs;
        r.expectMask = mask;
        return gsm._stack.at.enqueue(r);
    }
    static void atLine(GsmController& gsm, const char* line) { gsm._stack.at.onLine(line); }
    static void atByte(GsmController& gsm, char c) { gsm._stack.at.onByte(c); }
    static void setVoicePhase(GsmController& gsm, GsmController::VoicePhase phase) {
        gsm._voicePhase = phase;
    }
    static bool voicePromptSeen(const GsmController& gsm) { return gsm._voicePromptSeen; }
    static uint32_t stallFingerprint(const GsmController& gsm) { return gsm.gsmStallFingerprint(); }
    static void logStall(GsmController& gsm, uint32_t now) { gsm.gsmMaybeLogStallWatchdog(now); }
    static void absorb(GsmController& gsm, const AtSession::Result& r) {
        gsm.gsmAbsorbAtSessionResult(r);
    }

    using AwaitKind = GsmController::AwaitKind;
    static void beginAwait(GsmController& gsm, AwaitKind kind, uint32_t timeoutMs) {
        gsm.beginAwait(kind, timeoutMs);
    }
    static void resetAwait(GsmController& gsm) { gsm.resetAwait(); }
    static bool awaitTimedOut(const GsmController& gsm, uint32_t now) {
        return gsm.awaitTimedOut(now);
    }
    static AwaitKind awaitKind(const GsmController& gsm) { return gsm._await; }
    static bool awaitOk(const GsmController& gsm) { return gsm._awaitOk; }
    static bool awaitError(const GsmController& gsm) { return gsm._awaitError; }
    static bool awaitGotCreg(const GsmController& gsm) { return gsm._awaitGotCreg; }
    static bool awaitGotIp(const GsmController& gsm) { return gsm._awaitGotIp; }
    static uint16_t cmdId(const GsmController& gsm) { return gsm._cmdId; }
    static void bumpCmdId(GsmController& gsm) { gsm._cmdId++; }
    static int16_t signal(const GsmController& gsm) { return gsm._signal; }
    static void setSignal(GsmController& gsm, int16_t v) { gsm._signal = v; }
    static int16_t signalBer(const GsmController& gsm) { return gsm._signalBer; }
    static void setSignalBer(GsmController& gsm, int16_t v) { gsm._signalBer = v; }
    static const char* operatorName(const GsmController& gsm) { return gsm._operator; }
    static bool ntpOk(const GsmController& gsm) { return gsm._ntpUrcOk; }
    static bool ntpFail(const GsmController& gsm) { return gsm._ntpUrcFail; }
    static int8_t cregStat(const GsmController& gsm) { return gsm._cregStat; }
    static void setCregStat(GsmController& gsm, int8_t v) { gsm._cregStat = v; }
    static int8_t cgattStat(const GsmController& gsm) { return gsm._cgattStat; }
    static void setAwaitOk(GsmController& gsm, bool v) { gsm._awaitOk = v; }
    static void setAwaitError(GsmController& gsm, bool v) { gsm._awaitError = v; }
    static void setAwaitGotCreg(GsmController& gsm, bool v) { gsm._awaitGotCreg = v; }
    static void setLastCommandTime(GsmController& gsm, uint32_t v) { gsm._lastCommandTime = v; }
    static void setStateStartTime(GsmController& gsm, uint32_t v) { gsm._stateStartTime = v; }
    static uint8_t retryCount(const GsmController& gsm) { return gsm._retryCount; }
    static void setRetryCount(GsmController& gsm, uint8_t v) { gsm._retryCount = v; }
    static void setAttachProbeStep(GsmController& gsm, uint8_t v) { gsm._attachProbeStep = v; }
    static uint8_t attachProbeStep(const GsmController& gsm) { return gsm._attachProbeStep; }
    static bool apnMatchesApplied(const GsmController& gsm) { return gsm.apnMatchesApplied_(); }
    static void clearAppliedApn(GsmController& gsm) { gsm.clearAppliedApn_(); }
    static void setReattachRequested(GsmController& gsm, bool v) { gsm._reattachRequested = v; }
    static bool reattachRequested(const GsmController& gsm) { return gsm._reattachRequested; }
    static void setReattachCooldown(GsmController& gsm, uint32_t v) { gsm._reattachCooldownUntilMs = v; }
    static void setReattachBackoffStep(GsmController& gsm, uint8_t v) { gsm._reattachBackoffStep = v; }
    static void setPdpDeactSeen(GsmController& gsm, bool v) { gsm._pdpDeactSeen = v; }
    static bool pdpDeactSeen(const GsmController& gsm) { return gsm._pdpDeactSeen; }
    static void setClosedSeen(GsmController& gsm, bool v) { gsm._closedSeen = v; }
    static void setApnAppliedValid(GsmController& gsm, bool v) { gsm._apnAppliedValid = v; }
    static void setLastDiagMs(GsmController& gsm, uint32_t v) { gsm._lastDiagMs = v; }
    static void setLastOperatorMs(GsmController& gsm, uint32_t v) { gsm._lastOperatorMs = v; }
    static void setUserRebootRequested(GsmController& gsm, bool v) { gsm._userRebootRequested = v; }
    static bool userRebootRequested(const GsmController& gsm) { return gsm._userRebootRequested; }
    static uint8_t rebootStep(const GsmController& gsm) { return gsm._rebootStep; }
    static void setRebootStep(GsmController& gsm, uint8_t v) { gsm._rebootStep = v; }
    static bool mqttHardDropPending(const GsmController& gsm) { return gsm._mqttHardDropPending; }
    static void setRecoveryLevel(GsmController& gsm, uint8_t v) { gsm._recoveryLevel = v; }
    static uint8_t recoveryLevel(const GsmController& gsm) { return gsm._recoveryLevel; }
    static void setCooldownUntil(GsmController& gsm, uint32_t v) { gsm._cooldownUntilMs = v; }
    static uint32_t cooldownUntil(const GsmController& gsm) { return gsm._cooldownUntilMs; }
    static void setRestartPending(GsmController& gsm, bool v) { gsm._restartPending = v; }
    static bool restartPending(const GsmController& gsm) { return gsm._restartPending; }
    static void setErrorRecoveryCycles(GsmController& gsm, uint8_t v) { gsm._errorRecoveryCycles = v; }
    static uint8_t errorRecoveryCycles(const GsmController& gsm) { return gsm._errorRecoveryCycles; }
    static void setBringupStartMs(GsmController& gsm, uint32_t v) { gsm._bringupStartMs = v; }
    static void setErrorRecoveryCmdPending(GsmController& gsm, bool v) {
        gsm._errorRecoveryCmdPending = v;
    }
    static bool errorRecoveryCmdPending(const GsmController& gsm) {
        return gsm._errorRecoveryCmdPending;
    }
    static void serviceTime(GsmController& gsm, uint32_t now) { gsm.serviceTimeSync(now); }
    static void timeFailStep(GsmController& gsm, const char* why) { gsm.timeFailStep_(why); }
    static void setTimeStep(GsmController& gsm, GsmController::TimeStep step) { gsm._timeStep = step; }
    static GsmController::TimeStep timeStep(const GsmController& gsm) { return gsm._timeStep; }
    static void setTimeCmdSent(GsmController& gsm, bool v) { gsm._timeCmdSent = v; }
    static bool timeCmdSent(const GsmController& gsm) { return gsm._timeCmdSent; }
    static void setTimeDeadline(GsmController& gsm, uint32_t v) { gsm._timeDeadlineMs = v; }
    static void setCclkSnap(GsmController& gsm, const char* s) {
        strlcpy(gsm._cclkSnap, s ? s : "", sizeof(gsm._cclkSnap));
    }
    static void setCipgsmlocSnap(GsmController& gsm, const char* s) {
        strlcpy(gsm._cipgsmlocSnap, s ? s : "", sizeof(gsm._cipgsmlocSnap));
    }
    static void setTimeCclkOnly(GsmController& gsm, bool v) { gsm._timeCclkOnly = v; }
    static bool timeCclkOnly(const GsmController& gsm) { return gsm._timeCclkOnly; }
    static void clearResponse(GsmController& gsm) { gsm.clearResponse(); }
    static void logRxSnippet(GsmController& gsm, const char* tag) { gsm.logRxSnippet(tag); }
    static void flushInput(GsmController& gsm) { gsm.flushInput(); }
    static void armInit(GsmController& gsm) {
        gsm._state = GsmState::INIT;
        gsm._initPhase = GsmInitPhase::HypSendAt;
        gsm._lastCommandTime = 0;
        gsm._baudSearchActive = false;
        gsm._verifiedModemContactSinceStop = false;
        gsm._firstAtFallbackStartMs = 0;
        gsm._hypNextAttemptMs = 0;
        gsm._waitFirstUntilMs = 0;
        gsm._postLockQuietUntilMs = 0;
        gsm.resetAwait();
    }
    static void setInitPhase(GsmController& gsm, GsmInitPhase phase) { gsm._initPhase = phase; }
    static GsmInitPhase initPhase(const GsmController& gsm) { return gsm._initPhase; }
    static void setFirstAtFallback(GsmController& gsm, uint32_t v) {
        gsm._firstAtFallbackStartMs = v;
    }
    static void setDidPreBaudSearchCfun(GsmController& gsm, bool v) {
        gsm._didPreBaudSearchCfun = v;
    }
    static void setBaudSearchActive(GsmController& gsm, bool v) { gsm._baudSearchActive = v; }
    static void setBaudSearchBaudIdx(GsmController& gsm, uint8_t v) {
        gsm._baudSearchBaudIdx = v;
    }
    static uint8_t baudSearchBaudIdx(const GsmController& gsm) {
        return gsm._baudSearchBaudIdx;
    }
    static void setBaudSearchDeadline(GsmController& gsm, uint32_t v) {
        gsm._baudSearchDeadlineMs = v;
    }
    static void setBaudCooldownUntil(GsmController& gsm, uint32_t v) {
        gsm._baudCooldownUntilMs = v;
    }
    static void setDidIprNvProbe(GsmController& gsm, bool v) {
        gsm._didIprNvProbeThisCycle = v;
    }
    static GsmState postResumeTarget(const GsmController& gsm) { return gsm._postResumeTarget; }
    static void snapshotAppliedApn(GsmController& gsm) { gsm.snapshotAppliedApn_(); }
    static void appendText(GsmController& gsm, const char* s) {
        if (!s) return;
        for (const char* p = s; *p; ++p) gsm.appendResponseChar(*p);
    }
    static void acceptOkText(GsmController& gsm, const char* prefix, const char* text) {
        appendText(gsm, text);
        appendText(gsm, "OK");
        acceptOk(gsm, prefix);
    }
    static void appendResponse(GsmController& gsm, char c) { gsm.appendResponseChar(c); }
    static bool responseContains(const GsmController& gsm, const char* needle) {
        return gsm.responseContains(needle);
    }
    static bool cgmiOk(const GsmController& gsm) { return gsm.gsmCgmiResponseManufacturerOk(); }
    static bool parseIpr(const GsmController& gsm, uint32_t& baud) {
        return gsm.gsmParseStoredIprBaud(baud);
    }
    static void clearBringupErrors(GsmController& gsm) { gsm.clearGsmBringupErrors_(); }
    static ErrorCode classifyBearerFail(const GsmController& gsm) { return gsm.classifyBearerFail_(); }
    static void clearReattachBackoff(GsmController& gsm) { gsm.clearReattachBackoff(); }
    static void pollModemRx(GsmController& gsm) { gsm.pollModemRx(); }
    static void leaveReady(GsmController& gsm, const char* why) { gsm.leaveReadyForReattach_(why); }
    static void stop(GsmController& gsm) { gsm.stop(); }
    static void resetSessionAfterStop(GsmController& gsm) { gsm.gsmResetSessionAfterStop(); }
    static void noteModemSoftReboot(GsmController& gsm, bool cfunDone) {
        gsm.gsmNoteModemSoftReboot(cfunDone);
    }
    static void openUart(GsmController& gsm, uint32_t baud) { gsm.gsmOpenUart(baud); }
    static uint32_t baud(const GsmController& gsm) { return gsm._baud; }
    static void changeState(GsmController& gsm, GsmState state) { gsm.changeState(state); }
    static bool sendAt(GsmController& gsm, const char* cmd, const char* tag,
                       AwaitKind kind, uint32_t timeoutMs) {
        return gsm.sendAt(cmd, tag, kind, timeoutMs);
    }
    static uint32_t reattachCooldown(const GsmController& gsm) {
        return gsm._reattachCooldownUntilMs;
    }
    static uint8_t reattachBackoffStep(const GsmController& gsm) {
        return gsm._reattachBackoffStep;
    }
    static bool pdpDeact(const GsmController& gsm) { return gsm._pdpDeactSeen; }
    static bool closedSeen(const GsmController& gsm) { return gsm._closedSeen; }
    static const char* cclkSnap(const GsmController& gsm) { return gsm._cclkSnap; }
    static const char* cipgsmlocSnap(const GsmController& gsm) { return gsm._cipgsmlocSnap; }
    static uint8_t eventHead(const GsmController& gsm) { return gsm._evHead; }

    static void flushTx(GsmController& gsm) { gsm._stack.at.tick(millis()); }

    static void acceptOk(GsmController& gsm, const char* prefix = nullptr) {
        gsm._stack.at.tick(millis());
        if (prefix) {
            gsm._stack.at.onLine(prefix);
            gsm.onRxLine(prefix);
        }
        if (!gsm._stack.at.hasResult()) gsm._stack.at.onLine("OK");
        if (gsm._stack.at.hasResult()) {
            const AtSession::Result r = gsm._stack.at.takeResult();
            (void)gsm._stack.tcp.consumeAtResult(r);
        }
        gsm.onRxLine("OK");
    }

    static void dropTimedOutAt(GsmController& gsm) {
        gsm._stack.at.tick(millis());
        if (gsm._stack.at.hasResult()) {
            const AtSession::Result r = gsm._stack.at.takeResult();
            (void)gsm._stack.tcp.consumeAtResult(r);
        }
    }
    static GsmState state(const GsmController& gsm) { return gsm._state; }
    static GsmInitPhase phase(const GsmController& gsm) { return gsm._initPhase; }

    static void armRegistering(GsmController& gsm) {
        gsm._state = GsmState::REGISTERING;
        gsm._cregStat = 0;
        gsm._lastCommandTime = 0;
        gsm._retryCount = 0;
        gsm._stateStartTime = millis();
        gsm.resetAwait();
    }

    static void armGprs(GsmController& gsm) {
        gsm._state = GsmState::GPRS_SETUP;
        gsm._lastCommandTime = 0;
        gsm._gprsCfgStep = 0;
        gsm._retryCount = 0;
        gsm.resetAwait();
    }

    static void armAttach(GsmController& gsm) {
        gsm._state = GsmState::GPRS_ATTACH;
        gsm._lastCommandTime = 0;
        gsm._attachProbeStep = 0;
        gsm._retryCount = 0;
        gsm.resetAwait();
    }

    static void armGetIp(GsmController& gsm) {
        gsm._state = GsmState::GPRS_GETIP;
        gsm._lastCommandTime = 1;
        gsm._retryCount = 0;
        gsm.resetAwait();
    }

    static void armSilentBaud(GsmController& gsm) {
        gsm._state = GsmState::INIT;
        gsm._waitFirstUntilMs = 0;
        gsm._postLockQuietUntilMs = 0;
        gsm._baudSearchActive = true;
        gsm._baudSearchRound = 1;
        gsm._baudSearchBaudIdx = Gsm::UART_BAUD_CANDIDATE_COUNT - 1;
        gsm._initPhase = GsmInitPhase::BsAwaitAt;
        gsm._verifiedModemContactSinceStop = false;
        gsm.beginAwait(GsmController::AwaitKind::OK, 1);
        test_clock::advance(2);
    }
};

void setUp() {
    test_clock::set(100000);
    test_log::clear();
    Serial.clearTx();
    core.getErrorManager().clear();
}

void tearDown() {}

static void test_creg_home_moves_to_gprs_setup() {
    GsmController gsm;
    GsmFsmTestAccess::armRegistering(gsm);
    GsmFsmTestAccess::reg(gsm);
    GsmFsmTestAccess::flushTx(gsm);
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+CREG?"));

    GsmFsmTestAccess::acceptOk(gsm, "+CREG: 0,1");
    GsmFsmTestAccess::reg(gsm);
    TEST_ASSERT_EQUAL_INT((int)GsmState::GPRS_SETUP, (int)GsmFsmTestAccess::state(gsm));
    TEST_ASSERT_FALSE(core.getErrorManager().isActive(ErrorCode::GSM_REG_FAIL));
}

static void test_gprs_apn_then_warm_bearer_reaches_ready() {
    GsmController gsm;
    GsmFsmTestAccess::armGprs(gsm);

    GsmFsmTestAccess::gprs(gsm);
    GsmFsmTestAccess::flushTx(gsm);
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+SAPBR=3,1,\"Contype\",\"GPRS\""));
    GsmFsmTestAccess::acceptOk(gsm);
    GsmFsmTestAccess::gprs(gsm);
    GsmFsmTestAccess::flushTx(gsm);
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+SAPBR=3,1,\"APN\",\"internet\""));
    GsmFsmTestAccess::acceptOk(gsm);
    GsmFsmTestAccess::gprs(gsm);
    TEST_ASSERT_EQUAL_INT((int)GsmState::GPRS_ATTACH, (int)GsmFsmTestAccess::state(gsm));

    Serial.clearTx();
    GsmFsmTestAccess::attach(gsm);
    GsmFsmTestAccess::flushTx(gsm);
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+SAPBR=2,1"));
    GsmFsmTestAccess::acceptOk(gsm, "+SAPBR: 1,1,\"10.1.2.3\"");
    GsmFsmTestAccess::attach(gsm);
    GsmFsmTestAccess::flushTx(gsm);
    TEST_ASSERT_EQUAL_INT((int)GsmState::READY, (int)GsmFsmTestAccess::state(gsm));
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+CSQ"));
}

static void test_silent_modem_baud_search_stops_at_round_limit() {
    GsmController gsm;
    GsmFsmTestAccess::armSilentBaud(gsm);

    bool stopped = false;
    for (int i = 0; i < 80 && !stopped; i++) {
        GsmFsmTestAccess::init(gsm);
        if (GsmFsmTestAccess::state(gsm) == GsmState::ERROR) {
            stopped = true;
            break;
        }
        GsmFsmTestAccess::flushTx(gsm);
        const GsmInitPhase phase = GsmFsmTestAccess::phase(gsm);
        if (phase == GsmInitPhase::BsCooldown) {
            test_clock::advance(Gsm::BAUD_SEARCH_ROUND_COOLDOWN_MS);
        } else if (phase == GsmInitPhase::BsSettle) {
            test_clock::advance(Gsm::UART_SETTLE_MS + Gsm::BAUD_SEARCH_SETTLE_PER_BAUD_MS);
        } else if (phase == GsmInitPhase::BsAwaitAt) {
            test_clock::advance(Gsm::AT_OK_TIMEOUT_MS + 1);
            GsmFsmTestAccess::dropTimedOutAt(gsm);
        }
    }

    TEST_ASSERT_TRUE(stopped);
    TEST_ASSERT_EQUAL_INT((int)GsmState::ERROR, (int)GsmFsmTestAccess::state(gsm));
    TEST_ASSERT_TRUE(core.getErrorManager().isActive(ErrorCode::GSM_NO_RESPONSE));
    TEST_ASSERT_TRUE(test_log::contains("baud search: round limit exceeded"));
}

static void test_urc_csq_signal_and_ber() {
    GsmController gsm;

    GsmFsmTestAccess::rx(gsm, "+CSQ: 15,3");
    TEST_ASSERT_EQUAL_INT16(15, GsmFsmTestAccess::signal(gsm));
    TEST_ASSERT_EQUAL_INT16(3, GsmFsmTestAccess::signalBer(gsm));
    TEST_ASSERT_TRUE(test_log::contains("CSQ: rssi=15"));

    test_log::clear();
    GsmFsmTestAccess::rx(gsm, "+CSQ: 16,2");
    TEST_ASSERT_EQUAL_INT16(16, GsmFsmTestAccess::signal(gsm));
    TEST_ASSERT_EQUAL_INT16(2, GsmFsmTestAccess::signalBer(gsm));
    TEST_ASSERT_FALSE(test_log::contains("CSQ:"));

    test_log::clear();
    GsmFsmTestAccess::rx(gsm, "+CSQ: 20,4");
    TEST_ASSERT_EQUAL_INT16(20, GsmFsmTestAccess::signal(gsm));
    TEST_ASSERT_TRUE(test_log::contains("CSQ: rssi=20"));

    GsmFsmTestAccess::rx(gsm, "+CSQ: 99,0");
    TEST_ASSERT_EQUAL_INT16(99, GsmFsmTestAccess::signal(gsm));
    TEST_ASSERT_EQUAL_INT16(0, GsmFsmTestAccess::signalBer(gsm));

    test_log::clear();
    GsmFsmTestAccess::rx(gsm, "+CSQ: 5,0");
    TEST_ASSERT_EQUAL_INT16(5, GsmFsmTestAccess::signal(gsm));
    TEST_ASSERT_TRUE(test_log::contains("CSQ: rssi=5"));

    GsmFsmTestAccess::rx(gsm, "+CSQ: 5");
    TEST_ASSERT_EQUAL_INT16(5, GsmFsmTestAccess::signal(gsm));

    GsmFsmTestAccess::rx(gsm, "+CSQ: -1,2");
    TEST_ASSERT_EQUAL_INT16(5, GsmFsmTestAccess::signal(gsm));
    TEST_ASSERT_EQUAL_INT16(2, GsmFsmTestAccess::signalBer(gsm));

    GsmFsmTestAccess::rx(gsm, "+CSQ: 31,7");
    TEST_ASSERT_EQUAL_INT16(31, GsmFsmTestAccess::signal(gsm));
    TEST_ASSERT_EQUAL_INT16(7, GsmFsmTestAccess::signalBer(gsm));
}

static void test_urc_operator_and_snapshots() {
    GsmController gsm;

    GsmFsmTestAccess::rx(gsm, "+COPS: 0,0,\"MTS\",7");
    TEST_ASSERT_EQUAL_STRING("MTS", GsmFsmTestAccess::operatorName(gsm));
    TEST_ASSERT_TRUE(test_log::contains("operator: MTS"));

    test_log::clear();
    GsmFsmTestAccess::rx(gsm, "+COPS: 0,0,\"MTS\",7");
    TEST_ASSERT_FALSE(test_log::contains("operator:"));

    GsmFsmTestAccess::rx(gsm, "+COPS: 0,0,\"\",7");
    TEST_ASSERT_EQUAL_STRING("MTS", GsmFsmTestAccess::operatorName(gsm));
    GsmFsmTestAccess::rx(gsm, "+COPS: broken");
    TEST_ASSERT_EQUAL_STRING("MTS", GsmFsmTestAccess::operatorName(gsm));

    GsmFsmTestAccess::rx(gsm, "+COPS: 0,0,\"123456789012345678901234\",7");
    TEST_ASSERT_EQUAL_UINT(19, (unsigned)strlen(GsmFsmTestAccess::operatorName(gsm)));

    GsmFsmTestAccess::rx(gsm, "+CIPGSMLOC: 0,37.6,55.7");
    TEST_ASSERT_EQUAL_STRING("+CIPGSMLOC: 0,37.6,55.7", GsmFsmTestAccess::cipgsmlocSnap(gsm));
    TEST_ASSERT_TRUE(test_log::contains("CIPGSMLOC code=0"));

    GsmFsmTestAccess::rx(gsm, "+CIPGSMLOC: garbage");
    TEST_ASSERT_EQUAL_STRING("+CIPGSMLOC: garbage", GsmFsmTestAccess::cipgsmlocSnap(gsm));
    TEST_ASSERT_TRUE(test_log::contains("CIPGSMLOC +CIPGSMLOC: garbage"));

    GsmFsmTestAccess::rx(gsm, "+CCLK: \"24/01/01,12:00:00+12\"");
    TEST_ASSERT_EQUAL_STRING("+CCLK: \"24/01/01,12:00:00+12\"", GsmFsmTestAccess::cclkSnap(gsm));
}

static void test_urc_cntp_status_and_voice_fallback() {
    GsmController gsm;

    GsmFsmTestAccess::rx(gsm, "+CNTP: 1");
    TEST_ASSERT_TRUE(GsmFsmTestAccess::ntpOk(gsm));
    TEST_ASSERT_FALSE(GsmFsmTestAccess::ntpFail(gsm));
    TEST_ASSERT_TRUE(test_log::contains("CNTP URC code=1 (ok)"));

    const struct {
        const char* line;
        const char* why;
    } codes[] = {
        {"+CNTP: 61", "network"},
        {"+CNTP: 62", "dns"},
        {"+CNTP: 63", "connect"},
        {"+CNTP: 64", "response"},
        {"+CNTP: 65", "timeout"},
        {"+CNTP: 99", "?"},
    };
    for (const auto& c : codes) {
        test_log::clear();
        GsmFsmTestAccess::rx(gsm, c.line);
        TEST_ASSERT_TRUE(GsmFsmTestAccess::ntpFail(gsm));
        TEST_ASSERT_TRUE(test_log::contains(c.why));
    }

    GsmFsmTestAccess::rx(gsm, "+CNTP: bad");
    TEST_ASSERT_TRUE(GsmFsmTestAccess::ntpOk(gsm));

    uint8_t head = GsmFsmTestAccess::eventHead(gsm);
    GsmFsmTestAccess::rx(gsm, "RDY");
    TEST_ASSERT_EQUAL_UINT8((uint8_t)((head + 1) % Gsm::EVENT_RING_SIZE),
                            GsmFsmTestAccess::eventHead(gsm));
    head = GsmFsmTestAccess::eventHead(gsm);
    GsmFsmTestAccess::rx(gsm, "Call Ready");
    TEST_ASSERT_EQUAL_UINT8((uint8_t)((head + 1) % Gsm::EVENT_RING_SIZE),
                            GsmFsmTestAccess::eventHead(gsm));
    head = GsmFsmTestAccess::eventHead(gsm);
    GsmFsmTestAccess::rx(gsm, "SMS Ready");
    TEST_ASSERT_EQUAL_UINT8((uint8_t)((head + 1) % Gsm::EVENT_RING_SIZE),
                            GsmFsmTestAccess::eventHead(gsm));

    GsmFsmTestAccess::rx(gsm, "+CREG: 0,1");
    TEST_ASSERT_EQUAL_INT8(1, GsmFsmTestAccess::cregStat(gsm));
    GsmFsmTestAccess::rx(gsm, "+CREG: 0,9");
    TEST_ASSERT_EQUAL_INT8(1, GsmFsmTestAccess::cregStat(gsm));
    GsmFsmTestAccess::rx(gsm, "+CGATT: 1");
    TEST_ASSERT_EQUAL_INT8(1, GsmFsmTestAccess::cgattStat(gsm));
    GsmFsmTestAccess::rx(gsm, "+CGATT: 2");
    TEST_ASSERT_EQUAL_INT8(1, GsmFsmTestAccess::cgattStat(gsm));

    GsmFsmTestAccess::rx(gsm, "PDP DEACT");
    TEST_ASSERT_TRUE(GsmFsmTestAccess::pdpDeact(gsm));
    GsmFsmTestAccess::rx(gsm, "CLOSED");
    TEST_ASSERT_TRUE(GsmFsmTestAccess::closedSeen(gsm));

    // Не-URC строка уходит в голосовой слой; здесь важен только безопасный проход.
    GsmFsmTestAccess::rx(gsm, "RING");

    GsmFsmTestAccess::rx(gsm, nullptr);
    GsmFsmTestAccess::rx(gsm, "");
    GsmFsmTestAccess::urc(gsm, nullptr);
    GsmFsmTestAccess::urc(gsm, "");
}

static void test_await_flags_timeout_and_stale_id() {
    GsmController gsm;

    TEST_ASSERT_EQUAL_INT((int)GsmFsmTestAccess::AwaitKind::NONE,
                          (int)GsmFsmTestAccess::awaitKind(gsm));
    GsmFsmTestAccess::awaitLine(gsm, "OK");
    TEST_ASSERT_FALSE(GsmFsmTestAccess::awaitOk(gsm));

    GsmFsmTestAccess::beginAwait(gsm, GsmFsmTestAccess::AwaitKind::OK, 10);
    TEST_ASSERT_EQUAL_INT((int)GsmFsmTestAccess::AwaitKind::OK,
                          (int)GsmFsmTestAccess::awaitKind(gsm));
    TEST_ASSERT_FALSE(GsmFsmTestAccess::awaitTimedOut(gsm, millis()));
    GsmFsmTestAccess::rx(gsm, "OK");
    TEST_ASSERT_TRUE(GsmFsmTestAccess::awaitOk(gsm));

    GsmFsmTestAccess::resetAwait(gsm);
    TEST_ASSERT_EQUAL_INT((int)GsmFsmTestAccess::AwaitKind::NONE,
                          (int)GsmFsmTestAccess::awaitKind(gsm));
    TEST_ASSERT_FALSE(GsmFsmTestAccess::awaitOk(gsm));
    TEST_ASSERT_FALSE(GsmFsmTestAccess::awaitError(gsm));
    TEST_ASSERT_FALSE(GsmFsmTestAccess::awaitGotCreg(gsm));
    TEST_ASSERT_FALSE(GsmFsmTestAccess::awaitGotIp(gsm));

    const char* errors[] = {
        "ERROR",
        "+CME ERROR: 10",
        "+CMS ERROR: 10",
        "NO CARRIER",
        "NO ANSWER",
        "BUSY",
    };
    for (const char* line : errors) {
        GsmFsmTestAccess::beginAwait(gsm, GsmFsmTestAccess::AwaitKind::OK, 100);
        GsmFsmTestAccess::rx(gsm, line);
        TEST_ASSERT_TRUE(GsmFsmTestAccess::awaitError(gsm));
    }

    GsmFsmTestAccess::beginAwait(gsm, GsmFsmTestAccess::AwaitKind::OK, 100);
    GsmFsmTestAccess::awaitLine(gsm, nullptr);
    GsmFsmTestAccess::awaitLine(gsm, "");
    TEST_ASSERT_FALSE(GsmFsmTestAccess::awaitOk(gsm));
    TEST_ASSERT_FALSE(GsmFsmTestAccess::awaitError(gsm));

    GsmFsmTestAccess::beginAwait(gsm, GsmFsmTestAccess::AwaitKind::OK, 100);
    GsmFsmTestAccess::bumpCmdId(gsm);
    GsmFsmTestAccess::rx(gsm, "OK");
    TEST_ASSERT_FALSE(GsmFsmTestAccess::awaitOk(gsm));

    GsmFsmTestAccess::beginAwait(gsm, GsmFsmTestAccess::AwaitKind::OK, 10);
    TEST_ASSERT_FALSE(GsmFsmTestAccess::awaitTimedOut(gsm, millis()));
    test_clock::advance(10);
    TEST_ASSERT_TRUE(GsmFsmTestAccess::awaitTimedOut(gsm, millis()));
    GsmFsmTestAccess::resetAwait(gsm);
    TEST_ASSERT_FALSE(GsmFsmTestAccess::awaitTimedOut(gsm, millis()));
}

static void test_await_creg_and_ip_lines() {
    GsmController gsm;

    GsmFsmTestAccess::beginAwait(gsm, GsmFsmTestAccess::AwaitKind::CREG, 100);
    GsmFsmTestAccess::rx(gsm, "+CREG: 0,5");
    TEST_ASSERT_EQUAL_INT8(5, GsmFsmTestAccess::cregStat(gsm));
    TEST_ASSERT_TRUE(GsmFsmTestAccess::awaitGotCreg(gsm));
    GsmFsmTestAccess::rx(gsm, "OK");
    TEST_ASSERT_TRUE(GsmFsmTestAccess::awaitOk(gsm));

    GsmFsmTestAccess::beginAwait(gsm, GsmFsmTestAccess::AwaitKind::CREG, 100);
    GsmFsmTestAccess::rx(gsm, "+CREG: 0,9");
    TEST_ASSERT_FALSE(GsmFsmTestAccess::awaitGotCreg(gsm));

    GsmFsmTestAccess::beginAwait(gsm, GsmFsmTestAccess::AwaitKind::IP, 100);
    GsmFsmTestAccess::rx(gsm, "10.1.2.3");
    TEST_ASSERT_TRUE(GsmFsmTestAccess::awaitGotIp(gsm));

    GsmFsmTestAccess::beginAwait(gsm, GsmFsmTestAccess::AwaitKind::IP, 100);
    GsmFsmTestAccess::rx(gsm, "+SAPBR: 1,1,\"10.1.2.3\"");
    TEST_ASSERT_TRUE(GsmFsmTestAccess::awaitGotIp(gsm));

    GsmFsmTestAccess::beginAwait(gsm, GsmFsmTestAccess::AwaitKind::IP, 100);
    GsmFsmTestAccess::rx(gsm, "+SAPBR: 1,0,\"0.0.0.0\"");
    TEST_ASSERT_FALSE(GsmFsmTestAccess::awaitGotIp(gsm));
}

static void test_registration_creg5_and_retry_error() {
    {
        GsmController gsm;
        GsmFsmTestAccess::armRegistering(gsm);
        GsmFsmTestAccess::setCregStat(gsm, 5);
        GsmFsmTestAccess::reg(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmState::GPRS_SETUP, (int)GsmFsmTestAccess::state(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::armRegistering(gsm);
        GsmFsmTestAccess::setLastCommandTime(gsm, 1);
        GsmFsmTestAccess::setAwaitError(gsm, true);
        GsmFsmTestAccess::reg(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmState::REGISTERING, (int)GsmFsmTestAccess::state(gsm));
        TEST_ASSERT_EQUAL_UINT8(1, GsmFsmTestAccess::retryCount(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::armRegistering(gsm);
        GsmFsmTestAccess::setLastCommandTime(gsm, 1);
        GsmFsmTestAccess::setAwaitError(gsm, true);
        GsmFsmTestAccess::setRetryCount(gsm, Gsm::MAX_RETRIES - 1);
        GsmFsmTestAccess::reg(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmState::ERROR, (int)GsmFsmTestAccess::state(gsm));
        TEST_ASSERT_TRUE(core.getErrorManager().isActive(ErrorCode::GSM_REG_FAIL));
        TEST_ASSERT_TRUE(test_log::contains("CREG returned ERROR"));
    }
}

static void test_registration_searching_timeout_and_resend() {
    {
        GsmController gsm;
        GsmFsmTestAccess::armRegistering(gsm);
        GsmFsmTestAccess::setLastCommandTime(gsm, 1);
        GsmFsmTestAccess::setAwaitOk(gsm, true);
        GsmFsmTestAccess::setAwaitGotCreg(gsm, true);
        GsmFsmTestAccess::setCregStat(gsm, 0);
        GsmFsmTestAccess::setStateStartTime(gsm, millis() - Gsm::REG_TIMEOUT_MS - 1);
        GsmFsmTestAccess::reg(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmState::ERROR, (int)GsmFsmTestAccess::state(gsm));
        TEST_ASSERT_TRUE(core.getErrorManager().isActive(ErrorCode::GSM_REG_FAIL));
        TEST_ASSERT_TRUE(test_log::contains("registration failed"));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::armRegistering(gsm);
        GsmFsmTestAccess::setLastCommandTime(gsm, 1);
        GsmFsmTestAccess::setAwaitOk(gsm, true);
        GsmFsmTestAccess::setAwaitGotCreg(gsm, true);
        GsmFsmTestAccess::setCregStat(gsm, 0);
        GsmFsmTestAccess::setStateStartTime(gsm, millis());
        Serial.clearTx();
        GsmFsmTestAccess::reg(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmState::REGISTERING, (int)GsmFsmTestAccess::state(gsm));
        GsmFsmTestAccess::flushTx(gsm);
        TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+CREG?"));
    }
}

static void test_gprs_setup_user_pass_and_apn_snapshot() {
    GsmConfigGuard guard;
    strlcpy(config.testBase().gsm.apn, "internet", sizeof(config.testBase().gsm.apn));
    strlcpy(config.testBase().gsm.apn_user, "user", sizeof(config.testBase().gsm.apn_user));
    strlcpy(config.testBase().gsm.apn_pass, "pass", sizeof(config.testBase().gsm.apn_pass));

    GsmController gsm;
    GsmFsmTestAccess::armGprs(gsm);

    Serial.clearTx();
    GsmFsmTestAccess::gprs(gsm);
    GsmFsmTestAccess::flushTx(gsm);
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+SAPBR=3,1,\"Contype\",\"GPRS\""));
    GsmFsmTestAccess::acceptOk(gsm);

    Serial.clearTx();
    GsmFsmTestAccess::gprs(gsm);
    GsmFsmTestAccess::flushTx(gsm);
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+SAPBR=3,1,\"APN\",\"internet\""));
    GsmFsmTestAccess::acceptOk(gsm);

    Serial.clearTx();
    GsmFsmTestAccess::gprs(gsm);
    GsmFsmTestAccess::flushTx(gsm);
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+SAPBR=3,1,\"USER\",\"user\""));
    GsmFsmTestAccess::acceptOk(gsm);

    Serial.clearTx();
    GsmFsmTestAccess::gprs(gsm);
    GsmFsmTestAccess::flushTx(gsm);
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+SAPBR=3,1,\"PWD\",\"pass\""));
    GsmFsmTestAccess::acceptOk(gsm);

    GsmFsmTestAccess::gprs(gsm);
    TEST_ASSERT_EQUAL_INT((int)GsmState::GPRS_ATTACH, (int)GsmFsmTestAccess::state(gsm));
    TEST_ASSERT_TRUE(GsmFsmTestAccess::apnMatchesApplied(gsm));

    strlcpy(config.testBase().gsm.apn, "other", sizeof(config.testBase().gsm.apn));
    TEST_ASSERT_FALSE(GsmFsmTestAccess::apnMatchesApplied(gsm));
    GsmFsmTestAccess::clearAppliedApn(gsm);
    TEST_ASSERT_FALSE(GsmFsmTestAccess::apnMatchesApplied(gsm));
}

static void test_gprs_setup_error_timeout_and_bad_apn() {
    {
        GsmConfigGuard guard;
        GsmController gsm;
        GsmFsmTestAccess::armGprs(gsm);
        GsmFsmTestAccess::gprs(gsm);
        GsmFsmTestAccess::acceptOk(gsm);
        strlcpy(config.testBase().gsm.apn, "bad\"apn", sizeof(config.testBase().gsm.apn));
        GsmFsmTestAccess::gprs(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmState::ERROR, (int)GsmFsmTestAccess::state(gsm));
        TEST_ASSERT_TRUE(test_log::contains("quote or CR/LF"));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::armGprs(gsm);
        GsmFsmTestAccess::setLastCommandTime(gsm, 1);
        GsmFsmTestAccess::setAwaitError(gsm, true);
        GsmFsmTestAccess::gprs(gsm);
        TEST_ASSERT_EQUAL_UINT8(1, GsmFsmTestAccess::retryCount(gsm));
        TEST_ASSERT_EQUAL_INT((int)GsmState::GPRS_SETUP, (int)GsmFsmTestAccess::state(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::armGprs(gsm);
        GsmFsmTestAccess::setCregStat(gsm, 1);
        GsmFsmTestAccess::setLastCommandTime(gsm, 1);
        GsmFsmTestAccess::setAwaitError(gsm, true);
        GsmFsmTestAccess::setRetryCount(gsm, Gsm::MAX_RETRIES - 1);
        GsmFsmTestAccess::gprs(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmState::ERROR, (int)GsmFsmTestAccess::state(gsm));
        TEST_ASSERT_TRUE(core.getErrorManager().isActive(ErrorCode::GSM_APN_FAIL));
        TEST_ASSERT_TRUE(test_log::contains("APN setup failed"));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::armGprs(gsm);
        GsmFsmTestAccess::setLastCommandTime(gsm, 1);
        GsmFsmTestAccess::beginAwait(gsm, GsmFsmTestAccess::AwaitKind::OK, 1);
        test_clock::advance(2);
        GsmFsmTestAccess::gprs(gsm);
        TEST_ASSERT_EQUAL_UINT8(1, GsmFsmTestAccess::retryCount(gsm));
        TEST_ASSERT_EQUAL_INT((int)GsmState::GPRS_SETUP, (int)GsmFsmTestAccess::state(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::armGprs(gsm);
        GsmFsmTestAccess::setCregStat(gsm, 1);
        GsmFsmTestAccess::setLastCommandTime(gsm, 1);
        GsmFsmTestAccess::setRetryCount(gsm, Gsm::MAX_RETRIES - 1);
        GsmFsmTestAccess::beginAwait(gsm, GsmFsmTestAccess::AwaitKind::OK, 1);
        test_clock::advance(2);
        GsmFsmTestAccess::gprs(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmState::ERROR, (int)GsmFsmTestAccess::state(gsm));
        TEST_ASSERT_TRUE(core.getErrorManager().isActive(ErrorCode::GSM_APN_FAIL));
    }
}

static void test_gprs_attach_probe_fallback_and_ready() {
    {
        GsmController gsm;
        GsmFsmTestAccess::armAttach(gsm);

        Serial.clearTx();
        GsmFsmTestAccess::attach(gsm);
        GsmFsmTestAccess::flushTx(gsm);
        TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+SAPBR=2,1"));
        GsmFsmTestAccess::acceptOk(gsm);

        GsmFsmTestAccess::attach(gsm);
        TEST_ASSERT_EQUAL_UINT8(1, GsmFsmTestAccess::attachProbeStep(gsm));
        Serial.clearTx();
        GsmFsmTestAccess::attach(gsm);
        GsmFsmTestAccess::flushTx(gsm);
        TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+SAPBR=1,1"));
        GsmFsmTestAccess::acceptOk(gsm);

        GsmFsmTestAccess::attach(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmState::GPRS_GETIP, (int)GsmFsmTestAccess::state(gsm));

        Serial.clearTx();
        GsmFsmTestAccess::getIp(gsm);
        GsmFsmTestAccess::flushTx(gsm);
        TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+SAPBR=2,1"));
        GsmFsmTestAccess::acceptOk(gsm, "+SAPBR: 1,1,\"10.1.2.3\"");
        GsmFsmTestAccess::getIp(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmState::READY, (int)GsmFsmTestAccess::state(gsm));
        GsmFsmTestAccess::flushTx(gsm);
        TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+CSQ"));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::armAttach(gsm);
        GsmFsmTestAccess::attach(gsm);
        GsmFsmTestAccess::flushTx(gsm);
        GsmFsmTestAccess::acceptOk(gsm);
        GsmFsmTestAccess::attach(gsm);
        GsmFsmTestAccess::attach(gsm);
        GsmFsmTestAccess::flushTx(gsm);
        GsmFsmTestAccess::rx(gsm, "ERROR");
        GsmFsmTestAccess::attach(gsm);
        TEST_ASSERT_EQUAL_UINT8(2, GsmFsmTestAccess::attachProbeStep(gsm));
        GsmFsmTestAccess::attach(gsm);
        GsmFsmTestAccess::flushTx(gsm);
        GsmFsmTestAccess::acceptOk(gsm, "+SAPBR: 1,1,\"10.1.2.3\"");
        GsmFsmTestAccess::attach(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmState::READY, (int)GsmFsmTestAccess::state(gsm));
        TEST_ASSERT_TRUE(test_log::contains("open failed, but IP present"));
    }
}

static void test_gprs_attach_waits_without_result() {
    {
        GsmController gsm;
        GsmFsmTestAccess::armAttach(gsm);
        GsmFsmTestAccess::setLastCommandTime(gsm, 1);
        GsmFsmTestAccess::attach(gsm);
        TEST_ASSERT_EQUAL_UINT8(0, GsmFsmTestAccess::attachProbeStep(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::armAttach(gsm);
        GsmFsmTestAccess::setAttachProbeStep(gsm, 1);
        GsmFsmTestAccess::setLastCommandTime(gsm, 1);
        GsmFsmTestAccess::attach(gsm);
        TEST_ASSERT_EQUAL_UINT8(1, GsmFsmTestAccess::attachProbeStep(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::armAttach(gsm);
        GsmFsmTestAccess::setAttachProbeStep(gsm, 2);
        GsmFsmTestAccess::setLastCommandTime(gsm, 1);
        GsmFsmTestAccess::attach(gsm);
        TEST_ASSERT_EQUAL_UINT8(2, GsmFsmTestAccess::attachProbeStep(gsm));
    }
}

static void test_gprs_attach_and_getip_failures() {
    {
        GsmController gsm;
        GsmFsmTestAccess::armAttach(gsm);
        GsmFsmTestAccess::setAttachProbeStep(gsm, 2);
        GsmFsmTestAccess::setLastCommandTime(gsm, 1);
        GsmFsmTestAccess::setAwaitError(gsm, true);
        GsmFsmTestAccess::attach(gsm);
        TEST_ASSERT_EQUAL_UINT8(1, GsmFsmTestAccess::retryCount(gsm));
        TEST_ASSERT_EQUAL_UINT8(1, GsmFsmTestAccess::attachProbeStep(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::armAttach(gsm);
        GsmFsmTestAccess::setCregStat(gsm, 1);
        GsmFsmTestAccess::setAttachProbeStep(gsm, 2);
        GsmFsmTestAccess::setLastCommandTime(gsm, 1);
        GsmFsmTestAccess::setAwaitError(gsm, true);
        GsmFsmTestAccess::setRetryCount(gsm, Gsm::MAX_RETRIES - 1);
        GsmFsmTestAccess::attach(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmState::ERROR, (int)GsmFsmTestAccess::state(gsm));
        TEST_ASSERT_TRUE(core.getErrorManager().isActive(ErrorCode::GSM_APN_FAIL));
        TEST_ASSERT_TRUE(test_log::contains("SAPBR open failed"));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::armGetIp(gsm);
        GsmFsmTestAccess::setAwaitError(gsm, true);
        GsmFsmTestAccess::getIp(gsm);
        TEST_ASSERT_EQUAL_UINT8(1, GsmFsmTestAccess::retryCount(gsm));
        TEST_ASSERT_EQUAL_INT((int)GsmState::GPRS_GETIP, (int)GsmFsmTestAccess::state(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::armGetIp(gsm);
        GsmFsmTestAccess::setCregStat(gsm, 1);
        GsmFsmTestAccess::setAwaitError(gsm, true);
        GsmFsmTestAccess::setRetryCount(gsm, Gsm::MAX_RETRIES - 1);
        GsmFsmTestAccess::getIp(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmState::ERROR, (int)GsmFsmTestAccess::state(gsm));
        TEST_ASSERT_TRUE(core.getErrorManager().isActive(ErrorCode::GSM_APN_FAIL));
        TEST_ASSERT_TRUE(test_log::contains("failed to get IP"));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::armGetIp(gsm);
        GsmFsmTestAccess::beginAwait(gsm, GsmFsmTestAccess::AwaitKind::IP, 1);
        test_clock::advance(2);
        GsmFsmTestAccess::getIp(gsm);
        TEST_ASSERT_EQUAL_UINT8(1, GsmFsmTestAccess::retryCount(gsm));
        TEST_ASSERT_EQUAL_INT((int)GsmState::GPRS_GETIP, (int)GsmFsmTestAccess::state(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::armGetIp(gsm);
        GsmFsmTestAccess::setCregStat(gsm, 1);
        GsmFsmTestAccess::setRetryCount(gsm, Gsm::MAX_RETRIES - 1);
        GsmFsmTestAccess::beginAwait(gsm, GsmFsmTestAccess::AwaitKind::IP, 1);
        test_clock::advance(2);
        GsmFsmTestAccess::getIp(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmState::ERROR, (int)GsmFsmTestAccess::state(gsm));
        TEST_ASSERT_TRUE(core.getErrorManager().isActive(ErrorCode::GSM_APN_FAIL));
    }
}

static void test_update_dispatches_all_states() {
    const GsmState states[] = {
        GsmState::IDLE,
        GsmState::INIT,
        GsmState::REGISTERING,
        GsmState::GPRS_SETUP,
        GsmState::GPRS_ATTACH,
        GsmState::GPRS_GETIP,
        GsmState::READY,
        GsmState::ERROR,
    };
    for (GsmState state : states) {
        GsmController gsm;
        GsmFsmTestAccess::setState(gsm, state);
        GsmFsmTestAccess::update(gsm);
        TEST_ASSERT_EQUAL_INT((int)state, (int)GsmFsmTestAccess::state(gsm));
    }
}

static void test_update_drains_at_result_and_prompt() {
    {
        GsmController gsm;
        GsmFsmTestAccess::setState(gsm, GsmState::IDLE);
        TEST_ASSERT_TRUE(GsmFsmTestAccess::enqueueAt(
            gsm, "AT", atExpectMask(AtSession::Expect::Ok)));
        GsmFsmTestAccess::update(gsm);
        GsmFsmTestAccess::atLine(gsm, "OK");
        GsmFsmTestAccess::update(gsm);
        TEST_ASSERT_TRUE(GsmFsmTestAccess::awaitOk(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::setState(gsm, GsmState::IDLE);
        TEST_ASSERT_TRUE(GsmFsmTestAccess::enqueueAt(
            gsm, "AT", atExpectMask(AtSession::Expect::Ok)));
        GsmFsmTestAccess::update(gsm);
        GsmFsmTestAccess::atLine(gsm, "ERROR");
        GsmFsmTestAccess::update(gsm);
        TEST_ASSERT_TRUE(GsmFsmTestAccess::awaitError(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::setState(gsm, GsmState::IDLE);
        TEST_ASSERT_TRUE(GsmFsmTestAccess::enqueueAt(
            gsm, "AT", atExpectMask(AtSession::Expect::Ok), 1));
        GsmFsmTestAccess::update(gsm);
        test_clock::advance(2);
        GsmFsmTestAccess::update(gsm);
        TEST_ASSERT_TRUE(GsmFsmTestAccess::awaitError(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::setState(gsm, GsmState::IDLE);
        GsmFsmTestAccess::setVoicePhase(gsm, GsmController::VoicePhase::CmgsWaitPrompt);
        TEST_ASSERT_TRUE(GsmFsmTestAccess::enqueueAt(
            gsm, "AT+CMGS=\"1\"",
            (uint8_t)(atExpectMask(AtSession::Expect::Prompt) | atExpectMask(AtSession::Expect::Ok))));
        GsmFsmTestAccess::update(gsm);
        GsmFsmTestAccess::atByte(gsm, '>');
        GsmFsmTestAccess::update(gsm);
        TEST_ASSERT_TRUE(GsmFsmTestAccess::voicePromptSeen(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::setState(gsm, GsmState::IDLE);
        GsmFsmTestAccess::setVoicePhase(gsm, GsmController::VoicePhase::CmgsWaitPrompt);
        TEST_ASSERT_TRUE(GsmFsmTestAccess::enqueueAt(
            gsm, "AT+CMGS=\"1\"",
            (uint8_t)(atExpectMask(AtSession::Expect::Prompt) | atExpectMask(AtSession::Expect::Ok))));
        GsmFsmTestAccess::update(gsm);
        GsmFsmTestAccess::atLine(gsm, "ERROR");
        GsmFsmTestAccess::update(gsm);
        TEST_ASSERT_TRUE(GsmFsmTestAccess::awaitError(gsm));
    }
}

static void test_absorb_result_and_stall_fingerprint() {
    GsmController gsm;
    AtSession::Result r{};

    GsmFsmTestAccess::resetAwait(gsm);
    r.ok = true;
    GsmFsmTestAccess::absorb(gsm, r);
    TEST_ASSERT_TRUE(GsmFsmTestAccess::awaitOk(gsm));

    GsmFsmTestAccess::resetAwait(gsm);
    r = AtSession::Result{};
    r.error = true;
    GsmFsmTestAccess::absorb(gsm, r);
    TEST_ASSERT_TRUE(GsmFsmTestAccess::awaitError(gsm));

    GsmFsmTestAccess::resetAwait(gsm);
    r = AtSession::Result{};
    r.timedOut = true;
    GsmFsmTestAccess::absorb(gsm, r);
    TEST_ASSERT_TRUE(GsmFsmTestAccess::awaitError(gsm));

    GsmFsmTestAccess::setState(gsm, GsmState::INIT);
    const uint32_t fp1 = GsmFsmTestAccess::stallFingerprint(gsm);
    GsmFsmTestAccess::setAwaitOk(gsm, true);
    const uint32_t fp2 = GsmFsmTestAccess::stallFingerprint(gsm);
    TEST_ASSERT_NOT_EQUAL(fp1, fp2);
    GsmFsmTestAccess::setAwaitOk(gsm, false);

    test_log::clear();
    GsmFsmTestAccess::logStall(gsm, millis());
    test_clock::advance(Gsm::STALL_LOG_INTERVAL_MS + 1);
    GsmFsmTestAccess::logStall(gsm, millis());
    TEST_ASSERT_TRUE(test_log::contains("stall: state=INIT"));

    auto logAwait = [&](GsmFsmTestAccess::AwaitKind kind, const char* awaitText) {
        GsmFsmTestAccess::beginAwait(gsm, kind, 100);
        test_log::clear();
        GsmFsmTestAccess::logStall(gsm, millis());
        test_clock::advance(Gsm::STALL_LOG_INTERVAL_MS + 1);
        GsmFsmTestAccess::logStall(gsm, millis());
        TEST_ASSERT_TRUE(test_log::contains(awaitText));
    };
    logAwait(GsmFsmTestAccess::AwaitKind::OK, "await=OK");
    logAwait(GsmFsmTestAccess::AwaitKind::CREG, "await=CREG");
    logAwait(GsmFsmTestAccess::AwaitKind::IP, "await=IP");
}

static void test_ready_reattach_apn_and_diagnostics() {
    {
        GsmController gsm;
        GsmFsmTestAccess::setState(gsm, GsmState::READY);
        GsmFsmTestAccess::setReattachRequested(gsm, true);
        GsmFsmTestAccess::setReattachCooldown(gsm, 0);
        GsmFsmTestAccess::update(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmState::GPRS_ATTACH, (int)GsmFsmTestAccess::state(gsm));
        TEST_ASSERT_FALSE(GsmFsmTestAccess::reattachRequested(gsm));
        TEST_ASSERT_TRUE(test_log::contains("reconnect (ready)"));
    }

    {
        GsmConfigGuard guard;
        GsmController gsm;
        GsmFsmTestAccess::setState(gsm, GsmState::READY);
        GsmFsmTestAccess::setApnAppliedValid(gsm, true);
        strlcpy(config.testBase().gsm.apn, "other", sizeof(config.testBase().gsm.apn));
        GsmFsmTestAccess::update(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmState::GPRS_SETUP, (int)GsmFsmTestAccess::state(gsm));
        TEST_ASSERT_TRUE(test_log::contains("APN config changed"));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::setState(gsm, GsmState::READY);
        GsmFsmTestAccess::setPdpDeactSeen(gsm, true);
        GsmFsmTestAccess::setReattachCooldown(gsm, millis() + 100000);
        GsmFsmTestAccess::update(gsm);
        TEST_ASSERT_FALSE(GsmFsmTestAccess::pdpDeactSeen(gsm));
        TEST_ASSERT_TRUE(GsmFsmTestAccess::reattachRequested(gsm));
        TEST_ASSERT_TRUE(test_log::contains("PDP DEACT seen"));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::setState(gsm, GsmState::READY);
        GsmFsmTestAccess::setReattachCooldown(gsm, millis() + 100000);
        for (int i = 0; i < Gsm::TCP_CLOSED_REATTACH_THRESHOLD; i++) {
            GsmFsmTestAccess::setClosedSeen(gsm, true);
            GsmFsmTestAccess::update(gsm);
        }
        TEST_ASSERT_FALSE(GsmFsmTestAccess::closedSeen(gsm));
        TEST_ASSERT_TRUE(GsmFsmTestAccess::reattachRequested(gsm));
        TEST_ASSERT_TRUE(test_log::contains("TCP CLOSED threshold reached"));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::setState(gsm, GsmState::READY);
        GsmFsmTestAccess::setLastDiagMs(gsm, 0);
        GsmFsmTestAccess::setLastOperatorMs(gsm, 0);
        test_clock::advance(Gsm::READY_OPERATOR_INTERVAL_MS + 1);
        Serial.clearTx();
        GsmFsmTestAccess::update(gsm);
        GsmFsmTestAccess::flushTx(gsm);
        TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+CSQ"));
        GsmFsmTestAccess::acceptOk(gsm);
        GsmFsmTestAccess::flushTx(gsm);
        TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+COPS?"));
    }
}

static void test_ready_user_reboot_and_service_busy() {
    {
        GsmController gsm;
        GsmFsmTestAccess::setState(gsm, GsmState::READY);
        GsmFsmTestAccess::setUserRebootRequested(gsm, true);
        Serial.clearTx();
        GsmFsmTestAccess::update(gsm);
        TEST_ASSERT_TRUE(GsmFsmTestAccess::mqttHardDropPending(gsm));
        TEST_ASSERT_EQUAL_UINT8(1, GsmFsmTestAccess::rebootStep(gsm));
        GsmFsmTestAccess::flushTx(gsm);
        TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+SAPBR=0,1"));

        GsmFsmTestAccess::acceptOk(gsm);
        Serial.clearTx();
        GsmFsmTestAccess::update(gsm);
        GsmFsmTestAccess::flushTx(gsm);
        TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+CFUN=1,1"));
        TEST_ASSERT_FALSE(GsmFsmTestAccess::userRebootRequested(gsm));
        TEST_ASSERT_EQUAL_INT((int)GsmState::INIT, (int)GsmFsmTestAccess::state(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::setState(gsm, GsmState::READY);
        GsmFsmTestAccess::setUserRebootRequested(gsm, true);
        GsmFsmTestAccess::setRebootStep(gsm, 1);
        Serial.clearTx();
        GsmFsmTestAccess::update(gsm);
        TEST_ASSERT_TRUE(GsmFsmTestAccess::userRebootRequested(gsm));
        TEST_ASSERT_EQUAL_INT((int)GsmState::READY, (int)GsmFsmTestAccess::state(gsm));
        TEST_ASSERT_NULL(strstr(Serial.tx(), "AT+CFUN=1,1"));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::setState(gsm, GsmState::READY);
        GsmFsmTestAccess::setVoicePhase(gsm, GsmController::VoicePhase::CollectPassword);
        GsmFsmTestAccess::setUserRebootRequested(gsm, true);
        GsmFsmTestAccess::update(gsm);
        TEST_ASSERT_TRUE(GsmFsmTestAccess::userRebootRequested(gsm));
        TEST_ASSERT_EQUAL_INT((int)GsmState::READY, (int)GsmFsmTestAccess::state(gsm));
    }
}

static void test_error_recovery_cooldown_levels_and_restart() {
    {
        GsmController gsm;
        GsmFsmTestAccess::setState(gsm, GsmState::ERROR);
        GsmFsmTestAccess::setCooldownUntil(gsm, millis() + 1000);
        GsmFsmTestAccess::update(gsm);
        TEST_ASSERT_EQUAL_UINT8(0, GsmFsmTestAccess::recoveryLevel(gsm));
        TEST_ASSERT_FALSE(GsmFsmTestAccess::restartPending(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::setState(gsm, GsmState::ERROR);
        GsmFsmTestAccess::setCooldownUntil(gsm, 0);
        GsmFsmTestAccess::setBringupStartMs(gsm, millis());
        GsmFsmTestAccess::update(gsm);
        TEST_ASSERT_EQUAL_UINT8(2, GsmFsmTestAccess::recoveryLevel(gsm));
        TEST_ASSERT_TRUE(GsmFsmTestAccess::restartPending(gsm));
        TEST_ASSERT_TRUE(test_log::contains("recovery (level 1)"));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::setState(gsm, GsmState::ERROR);
        GsmFsmTestAccess::setCooldownUntil(gsm, 0);
        GsmFsmTestAccess::setErrorRecoveryCycles(gsm, Gsm::ERROR_RECOVERY_MAX_CYCLES);
        GsmFsmTestAccess::update(gsm);
        TEST_ASSERT_TRUE(core.getErrorManager().isActive(ErrorCode::GSM_NO_RESPONSE));
        TEST_ASSERT_EQUAL_UINT8(0, GsmFsmTestAccess::errorRecoveryCycles(gsm));
        TEST_ASSERT_EQUAL_UINT8(1, GsmFsmTestAccess::recoveryLevel(gsm));
        TEST_ASSERT_TRUE(GsmFsmTestAccess::restartPending(gsm));
        TEST_ASSERT_TRUE(test_log::contains("recovery exhausted"));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::setState(gsm, GsmState::ERROR);
        GsmFsmTestAccess::setCooldownUntil(gsm, 0);
        GsmFsmTestAccess::setBringupStartMs(gsm, millis() - Gsm::BRINGUP_ESCALATE_MS - 1);
        GsmFsmTestAccess::update(gsm);
        TEST_ASSERT_TRUE(GsmFsmTestAccess::errorRecoveryCmdPending(gsm));
        TEST_ASSERT_TRUE(test_log::contains("recovery (level 2)"));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::setState(gsm, GsmState::ERROR);
        GsmFsmTestAccess::setCooldownUntil(gsm, 0);
        GsmFsmTestAccess::setRecoveryLevel(gsm, 2);
        GsmFsmTestAccess::setErrorRecoveryCmdPending(gsm, true);
        TEST_ASSERT_TRUE(GsmFsmTestAccess::enqueueAt(
            gsm, "AT", atExpectMask(AtSession::Expect::Ok)));
        GsmFsmTestAccess::update(gsm);
        TEST_ASSERT_EQUAL_UINT8(2, GsmFsmTestAccess::recoveryLevel(gsm));
        TEST_ASSERT_TRUE(GsmFsmTestAccess::errorRecoveryCmdPending(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::setState(gsm, GsmState::ERROR);
        GsmFsmTestAccess::setCooldownUntil(gsm, 0);
        GsmFsmTestAccess::setRecoveryLevel(gsm, 2);
        GsmFsmTestAccess::setErrorRecoveryCmdPending(gsm, true);
        GsmFsmTestAccess::update(gsm);
        TEST_ASSERT_EQUAL_UINT8(3, GsmFsmTestAccess::recoveryLevel(gsm));
        TEST_ASSERT_TRUE(GsmFsmTestAccess::restartPending(gsm));
        TEST_ASSERT_FALSE(GsmFsmTestAccess::errorRecoveryCmdPending(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::setState(gsm, GsmState::ERROR);
        GsmFsmTestAccess::setCooldownUntil(gsm, 0);
        GsmFsmTestAccess::setRecoveryLevel(gsm, 3);
        GsmFsmTestAccess::setErrorRecoveryCmdPending(gsm, false);
        Serial.clearTx();
        GsmFsmTestAccess::update(gsm);
        TEST_ASSERT_TRUE(GsmFsmTestAccess::errorRecoveryCmdPending(gsm));
        TEST_ASSERT_TRUE(test_log::contains("recovery (level 3)"));
        GsmFsmTestAccess::flushTx(gsm);
        TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+SAPBR=0,1"));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::setState(gsm, GsmState::ERROR);
        GsmFsmTestAccess::setCooldownUntil(gsm, 0);
        GsmFsmTestAccess::setRecoveryLevel(gsm, 3);
        GsmFsmTestAccess::setErrorRecoveryCmdPending(gsm, true);
        GsmFsmTestAccess::resetAwait(gsm);
        GsmFsmTestAccess::update(gsm);
        TEST_ASSERT_EQUAL_UINT8(3, GsmFsmTestAccess::recoveryLevel(gsm));
        TEST_ASSERT_TRUE(GsmFsmTestAccess::errorRecoveryCmdPending(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::setState(gsm, GsmState::ERROR);
        GsmFsmTestAccess::setCooldownUntil(gsm, 0);
        GsmFsmTestAccess::setRecoveryLevel(gsm, 3);
        GsmFsmTestAccess::setErrorRecoveryCmdPending(gsm, true);
        GsmFsmTestAccess::setAwaitOk(gsm, true);
        GsmFsmTestAccess::update(gsm);
        TEST_ASSERT_EQUAL_UINT8(4, GsmFsmTestAccess::recoveryLevel(gsm));
        TEST_ASSERT_TRUE(GsmFsmTestAccess::restartPending(gsm));
        TEST_ASSERT_FALSE(GsmFsmTestAccess::errorRecoveryCmdPending(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::setState(gsm, GsmState::ERROR);
        GsmFsmTestAccess::setCooldownUntil(gsm, 0);
        GsmFsmTestAccess::setRecoveryLevel(gsm, 4);
        GsmFsmTestAccess::setErrorRecoveryCmdPending(gsm, false);
        GsmFsmTestAccess::update(gsm);
        TEST_ASSERT_EQUAL_UINT8(1, GsmFsmTestAccess::recoveryLevel(gsm));
        TEST_ASSERT_EQUAL_UINT8(1, GsmFsmTestAccess::errorRecoveryCycles(gsm));
        TEST_ASSERT_TRUE(GsmFsmTestAccess::restartPending(gsm));
        TEST_ASSERT_TRUE(test_log::contains("recovery (level 4)"));
    }
}

static void test_time_sync_cclk_success_and_guards() {
    GsmController gsm;
    TEST_ASSERT_FALSE(gsm.requestTimeSync("pool.ntp.org", 3));

    GsmFsmTestAccess::setState(gsm, GsmState::READY);
    TEST_ASSERT_TRUE(gsm.requestTimeSync("pool.ntp.org", 3));
    TEST_ASSERT_FALSE(gsm.requestTimeSync("pool.ntp.org", 3));

    Serial.clearTx();
    GsmFsmTestAccess::serviceTime(gsm, millis());
    GsmFsmTestAccess::flushTx(gsm);
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+CCLK?"));

    GsmFsmTestAccess::rx(gsm, "+CCLK: \"26/01/01,12:00:00+12\"");
    GsmFsmTestAccess::acceptOk(gsm);
    GsmFsmTestAccess::serviceTime(gsm, millis());

    time_t epoch = 0;
    GsmController::TimeSource source = GsmController::TimeSource::None;
    int8_t tz = 0;
    bool tzValid = false;
    TEST_ASSERT_TRUE(gsm.takeTimeEpochUtc(epoch, &source, &tz, &tzValid));
    TEST_ASSERT_EQUAL_INT((int)GsmController::TimeSource::Cclk, (int)source);
    TEST_ASSERT_GREATER_THAN(0, (long)epoch);
    TEST_ASSERT_TRUE(tzValid);
    TEST_ASSERT_EQUAL_INT8(3, tz);
    TEST_ASSERT_FALSE(gsm.takeTimeEpochUtc(epoch, &source, &tz, &tzValid));

    uint8_t mask = 0;
    TEST_ASSERT_FALSE(gsm.takeTimeSyncFail(mask));
}

static void test_time_sync_cclk_lite_soft_miss_and_guards() {
    GsmController gsm;
    GsmFsmTestAccess::setState(gsm, GsmState::READY);
    TEST_ASSERT_TRUE(gsm.requestCclkProbe(2));
    TEST_ASSERT_TRUE(GsmFsmTestAccess::timeCclkOnly(gsm));
    TEST_ASSERT_FALSE(gsm.requestCclkProbe(2));

    Serial.clearTx();
    GsmFsmTestAccess::serviceTime(gsm, millis());
    GsmFsmTestAccess::flushTx(gsm);
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+CCLK?"));

    test_clock::advance(Gsm::CCLK_TIMEOUT_MS + 1);
    GsmFsmTestAccess::update(gsm);
    TEST_ASSERT_EQUAL_INT((int)GsmController::TimeStep::Idle,
                          (int)GsmFsmTestAccess::timeStep(gsm));
    TEST_ASSERT_FALSE(GsmFsmTestAccess::timeCclkOnly(gsm));
    TEST_ASSERT_TRUE(test_log::contains("CCLK-lite miss"));

    time_t epoch = 0;
    TEST_ASSERT_FALSE(gsm.takeTimeEpochUtc(epoch));
    uint8_t mask = 0;
    TEST_ASSERT_FALSE(gsm.takeTimeSyncFail(mask));
}

static void test_time_sync_cipgsmloc_success() {
    GsmController gsm;
    GsmFsmTestAccess::setState(gsm, GsmState::READY);
    TEST_ASSERT_TRUE(gsm.requestTimeSync("pool.ntp.org", 3));

    GsmFsmTestAccess::serviceTime(gsm, millis());
    GsmFsmTestAccess::acceptOk(gsm);
    GsmFsmTestAccess::serviceTime(gsm, millis());
    TEST_ASSERT_EQUAL_INT((int)GsmController::TimeStep::Cipshut,
                          (int)GsmFsmTestAccess::timeStep(gsm));

    GsmFsmTestAccess::serviceTime(gsm, millis());
    GsmFsmTestAccess::acceptOk(gsm);
    GsmFsmTestAccess::serviceTime(gsm, millis());
    TEST_ASSERT_EQUAL_INT((int)GsmController::TimeStep::Cipgsmloc,
                          (int)GsmFsmTestAccess::timeStep(gsm));

    GsmFsmTestAccess::serviceTime(gsm, millis());
    GsmFsmTestAccess::acceptOk(gsm);
    GsmFsmTestAccess::serviceTime(gsm, millis());
    TEST_ASSERT_EQUAL_INT((int)GsmController::TimeStep::WaitCipgsmlocUrc,
                          (int)GsmFsmTestAccess::timeStep(gsm));

    GsmFsmTestAccess::rx(gsm, "+CIPGSMLOC: 0,2026/01/01,12:00:00");
    GsmFsmTestAccess::serviceTime(gsm, millis());

    time_t epoch = 0;
    GsmController::TimeSource source = GsmController::TimeSource::None;
    TEST_ASSERT_TRUE(gsm.takeTimeEpochUtc(epoch, &source));
    TEST_ASSERT_EQUAL_INT((int)GsmController::TimeSource::Cipgsmloc, (int)source);
    TEST_ASSERT_GREATER_THAN(0, (long)epoch);
}

static void test_time_sync_cntp_success() {
    GsmController gsm;
    GsmFsmTestAccess::setState(gsm, GsmState::READY);
    TEST_ASSERT_TRUE(gsm.requestTimeSync("pool.ntp.org", 0));

    GsmFsmTestAccess::serviceTime(gsm, millis());
    GsmFsmTestAccess::acceptOk(gsm);
    GsmFsmTestAccess::serviceTime(gsm, millis()); // CCLK stale -> CIPSHUT
    GsmFsmTestAccess::serviceTime(gsm, millis()); // send CIPSHUT
    GsmFsmTestAccess::acceptOk(gsm);
    GsmFsmTestAccess::serviceTime(gsm, millis()); // -> CIPGSMLOC
    GsmFsmTestAccess::serviceTime(gsm, millis()); // send CIPGSMLOC
    GsmFsmTestAccess::acceptOk(gsm);
    GsmFsmTestAccess::serviceTime(gsm, millis()); // -> WaitCipgsmlocUrc

    test_clock::advance(Gsm::CIPGSMLOC_URC_GRACE_MS + 1);
    GsmFsmTestAccess::serviceTime(gsm, millis()); // no URC -> CNTPCID
    TEST_ASSERT_EQUAL_INT((int)GsmController::TimeStep::Cntpcid,
                          (int)GsmFsmTestAccess::timeStep(gsm));

    Serial.clearTx();
    GsmFsmTestAccess::serviceTime(gsm, millis());
    GsmFsmTestAccess::flushTx(gsm);
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+CNTPCID=1"));
    GsmFsmTestAccess::acceptOk(gsm);
    GsmFsmTestAccess::serviceTime(gsm, millis());

    Serial.clearTx();
    GsmFsmTestAccess::serviceTime(gsm, millis());
    GsmFsmTestAccess::flushTx(gsm);
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+CNTP=\"pool.ntp.org\""));
    GsmFsmTestAccess::acceptOk(gsm);
    GsmFsmTestAccess::serviceTime(gsm, millis()); // -> CntpRun

    Serial.clearTx();
    GsmFsmTestAccess::serviceTime(gsm, millis());
    GsmFsmTestAccess::flushTx(gsm);
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+CNTP\r"));
    GsmFsmTestAccess::acceptOk(gsm);
    GsmFsmTestAccess::serviceTime(gsm, millis()); // -> WaitCntpUrc

    GsmFsmTestAccess::rx(gsm, "+CNTP: 1");
    GsmFsmTestAccess::serviceTime(gsm, millis());
    TEST_ASSERT_EQUAL_INT((int)GsmController::TimeStep::CclkAfterCntp,
                          (int)GsmFsmTestAccess::timeStep(gsm));

    GsmFsmTestAccess::serviceTime(gsm, millis());
    GsmFsmTestAccess::rx(gsm, "+CCLK: \"26/01/01,12:00:00+12\"");
    GsmFsmTestAccess::acceptOk(gsm);
    GsmFsmTestAccess::serviceTime(gsm, millis());

    time_t epoch = 0;
    GsmController::TimeSource source = GsmController::TimeSource::None;
    TEST_ASSERT_TRUE(gsm.takeTimeEpochUtc(epoch, &source));
    TEST_ASSERT_EQUAL_INT((int)GsmController::TimeSource::Cntp, (int)source);
    TEST_ASSERT_GREATER_THAN(0, (long)epoch);
}

static void test_time_sync_failure_masks() {
    {
        GsmController gsm;
        GsmFsmTestAccess::setState(gsm, GsmState::READY);
        TEST_ASSERT_TRUE(gsm.requestTimeSync("", 0));

        GsmFsmTestAccess::serviceTime(gsm, millis());
        GsmFsmTestAccess::acceptOk(gsm);
        GsmFsmTestAccess::serviceTime(gsm, millis()); // -> CIPSHUT
        GsmFsmTestAccess::serviceTime(gsm, millis());
        GsmFsmTestAccess::acceptOk(gsm);
        GsmFsmTestAccess::serviceTime(gsm, millis()); // -> CIPGSMLOC
        GsmFsmTestAccess::serviceTime(gsm, millis());
        GsmFsmTestAccess::acceptOk(gsm);
        GsmFsmTestAccess::serviceTime(gsm, millis()); // -> Wait
        test_clock::advance(Gsm::CIPGSMLOC_URC_GRACE_MS + 1);
        GsmFsmTestAccess::serviceTime(gsm, millis()); // no server -> fail

        uint8_t mask = 0;
        TEST_ASSERT_TRUE(gsm.takeTimeSyncFail(mask));
        TEST_ASSERT_EQUAL_UINT8((uint8_t)GsmController::TimeFailCipgsmloc, mask);
        time_t epoch = 0;
        TEST_ASSERT_FALSE(gsm.takeTimeEpochUtc(epoch));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::setTimeStep(gsm, GsmController::TimeStep::CclkProbe);
        GsmFsmTestAccess::timeFailStep(gsm, "cclk");
        uint8_t mask = 0;
        TEST_ASSERT_TRUE(gsm.takeTimeSyncFail(mask));
        TEST_ASSERT_EQUAL_UINT8((uint8_t)GsmController::TimeFailCclk, mask);
    }
    {
        GsmController gsm;
        GsmFsmTestAccess::setTimeStep(gsm, GsmController::TimeStep::Cipshut);
        GsmFsmTestAccess::timeFailStep(gsm, "cip");
        uint8_t mask = 0;
        TEST_ASSERT_TRUE(gsm.takeTimeSyncFail(mask));
        TEST_ASSERT_EQUAL_UINT8((uint8_t)GsmController::TimeFailCipgsmloc, mask);
    }
    {
        GsmController gsm;
        GsmFsmTestAccess::setTimeStep(gsm, GsmController::TimeStep::Cntpcid);
        GsmFsmTestAccess::timeFailStep(gsm, "cntp");
        uint8_t mask = 0;
        TEST_ASSERT_TRUE(gsm.takeTimeSyncFail(mask));
        TEST_ASSERT_EQUAL_UINT8((uint8_t)GsmController::TimeFailCntp, mask);
    }
    {
        GsmController gsm;
        GsmFsmTestAccess::setTimeStep(gsm, GsmController::TimeStep::Idle);
        GsmFsmTestAccess::timeFailStep(gsm, "idle");
        uint8_t mask = 0;
        TEST_ASSERT_FALSE(gsm.takeTimeSyncFail(mask));
    }
}

static void test_core_state_strings_and_response_ring() {
    GsmController gsm;
    TEST_ASSERT_EQUAL_STRING("IDLE", gsm.getStateString());

    const GsmState states[] = {
        GsmState::IDLE,
        GsmState::INIT,
        GsmState::REGISTERING,
        GsmState::GPRS_SETUP,
        GsmState::GPRS_ATTACH,
        GsmState::GPRS_GETIP,
        GsmState::READY,
        GsmState::ERROR,
    };
    const char* names[] = {"IDLE", "INIT", "REGISTERING", "GPRS_SETUP",
                           "GPRS_ATTACH", "GPRS_GETIP", "READY", "ERROR"};
    for (size_t i = 0; i < sizeof(states) / sizeof(states[0]); i++) {
        GsmFsmTestAccess::setState(gsm, states[i]);
        TEST_ASSERT_EQUAL_STRING(names[i], gsm.getStateString());
    }
    GsmFsmTestAccess::setState(gsm, static_cast<GsmState>(255));
    TEST_ASSERT_EQUAL_STRING("UNKNOWN", gsm.getStateString());

    GsmFsmTestAccess::clearResponse(gsm);
    TEST_ASSERT_FALSE(GsmFsmTestAccess::responseContains(gsm, nullptr));
    TEST_ASSERT_FALSE(GsmFsmTestAccess::responseContains(gsm, ""));
    TEST_ASSERT_FALSE(GsmFsmTestAccess::responseContains(gsm, "OK"));
    GsmFsmTestAccess::appendResponse(gsm, 'O');
    GsmFsmTestAccess::appendResponse(gsm, 'K');
    TEST_ASSERT_TRUE(GsmFsmTestAccess::responseContains(gsm, "OK"));
    TEST_ASSERT_FALSE(GsmFsmTestAccess::responseContains(gsm, "OKOK"));

    for (int i = 0; i < (int)Gsm::RESPONSE_BUFFER_SIZE + 20; i++) {
        GsmFsmTestAccess::appendResponse(gsm, 'x');
    }
    GsmFsmTestAccess::appendResponse(gsm, 'O');
    GsmFsmTestAccess::appendResponse(gsm, 'K');
    TEST_ASSERT_TRUE(GsmFsmTestAccess::responseContains(gsm, "OK"));
    GsmFsmTestAccess::logRxSnippet(gsm, "ring");
    GsmFsmTestAccess::flushInput(gsm);

    GsmFsmTestAccess::clearResponse(gsm);
    for (const char* p = "SIMCOM"; *p; ++p) GsmFsmTestAccess::appendResponse(gsm, *p);
    for (const char* p = "OK"; *p; ++p) GsmFsmTestAccess::appendResponse(gsm, *p);
    TEST_ASSERT_TRUE(GsmFsmTestAccess::cgmiOk(gsm));
    GsmFsmTestAccess::clearResponse(gsm);
    for (const char* p = "OK"; *p; ++p) GsmFsmTestAccess::appendResponse(gsm, *p);
    TEST_ASSERT_FALSE(GsmFsmTestAccess::cgmiOk(gsm));

    GsmFsmTestAccess::setState(gsm, GsmState::READY);
    GsmFsmTestAccess::setTimeStep(gsm, GsmController::TimeStep::CclkProbe);
    GsmFsmTestAccess::changeState(gsm, GsmState::INIT);
    uint8_t mask = 0;
    TEST_ASSERT_TRUE(gsm.takeTimeSyncFail(mask));
    TEST_ASSERT_EQUAL_UINT8((uint8_t)GsmController::TimeFailCclk, mask);
    TEST_ASSERT_EQUAL_INT((int)GsmInitPhase::HypSendAt, (int)GsmFsmTestAccess::phase(gsm));
}

static void test_core_ipr_and_bearer_classification() {
    GsmController gsm;
    uint32_t baud = 0;

    for (const char* p = "+IPR: 115200"; *p; ++p) GsmFsmTestAccess::appendResponse(gsm, *p);
    TEST_ASSERT_TRUE(GsmFsmTestAccess::parseIpr(gsm, baud));
    TEST_ASSERT_EQUAL_UINT32(115200, baud);

    GsmFsmTestAccess::clearResponse(gsm);
    for (const char* p = "+IPR: 0"; *p; ++p) GsmFsmTestAccess::appendResponse(gsm, *p);
    TEST_ASSERT_FALSE(GsmFsmTestAccess::parseIpr(gsm, baud));

    GsmFsmTestAccess::clearResponse(gsm);
    for (const char* p = "+IPR: 5000000"; *p; ++p) GsmFsmTestAccess::appendResponse(gsm, *p);
    TEST_ASSERT_FALSE(GsmFsmTestAccess::parseIpr(gsm, baud));

    GsmFsmTestAccess::clearResponse(gsm);
    for (const char* p = "NO IPR"; *p; ++p) GsmFsmTestAccess::appendResponse(gsm, *p);
    TEST_ASSERT_FALSE(GsmFsmTestAccess::parseIpr(gsm, baud));

    GsmFsmTestAccess::setCregStat(gsm, 0);
    TEST_ASSERT_EQUAL_INT((int)ErrorCode::GSM_REG_FAIL,
                          (int)GsmFsmTestAccess::classifyBearerFail(gsm));
    GsmFsmTestAccess::setCregStat(gsm, 1);
    GsmFsmTestAccess::setSignalBer(gsm, -1);
    TEST_ASSERT_EQUAL_INT((int)ErrorCode::GSM_APN_FAIL,
                          (int)GsmFsmTestAccess::classifyBearerFail(gsm));
    GsmFsmTestAccess::setSignalBer(gsm, 0);
    GsmFsmTestAccess::setSignal(gsm, 99);
    TEST_ASSERT_EQUAL_INT((int)ErrorCode::GSM_REG_FAIL,
                          (int)GsmFsmTestAccess::classifyBearerFail(gsm));
    GsmFsmTestAccess::setSignal(gsm, 1);
    TEST_ASSERT_EQUAL_INT((int)ErrorCode::GSM_REG_FAIL,
                          (int)GsmFsmTestAccess::classifyBearerFail(gsm));
    GsmFsmTestAccess::setSignal(gsm, 5);
    TEST_ASSERT_EQUAL_INT((int)ErrorCode::GSM_APN_FAIL,
                          (int)GsmFsmTestAccess::classifyBearerFail(gsm));
    GsmFsmTestAccess::setCregStat(gsm, 5);
    TEST_ASSERT_EQUAL_INT((int)ErrorCode::GSM_APN_FAIL,
                          (int)GsmFsmTestAccess::classifyBearerFail(gsm));

    auto& err = core.getErrorManager();
    err.set(ErrorCode::GSM_NO_RESPONSE);
    err.set(ErrorCode::GSM_REG_FAIL);
    err.set(ErrorCode::GSM_APN_FAIL);
    GsmFsmTestAccess::clearBringupErrors(gsm);
    TEST_ASSERT_FALSE(err.isActive(ErrorCode::GSM_NO_RESPONSE));
    TEST_ASSERT_FALSE(err.isActive(ErrorCode::GSM_REG_FAIL));
    TEST_ASSERT_FALSE(err.isActive(ErrorCode::GSM_APN_FAIL));
}

static void test_core_leave_ready_and_reattach_backoff() {
    {
        GsmController gsm;
        GsmFsmTestAccess::setState(gsm, GsmState::READY);
        GsmFsmTestAccess::setSignal(gsm, 15);
        GsmFsmTestAccess::setSignalBer(gsm, 0);
        const uint32_t before = millis();
        GsmFsmTestAccess::leaveReady(gsm, "test");
        TEST_ASSERT_EQUAL_INT((int)GsmState::GPRS_ATTACH, (int)GsmFsmTestAccess::state(gsm));
        TEST_ASSERT_EQUAL_UINT8(1, GsmFsmTestAccess::reattachBackoffStep(gsm));
        TEST_ASSERT_TRUE(GsmFsmTestAccess::reattachCooldown(gsm) >=
                         before + Gsm::REATTACH_BACKOFF_BASE_MS);
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::setState(gsm, GsmState::READY);
        GsmFsmTestAccess::setReattachBackoffStep(gsm, 1);
        GsmFsmTestAccess::setSignal(gsm, 5);
        GsmFsmTestAccess::setSignalBer(gsm, 0);
        const uint32_t before = millis();
        GsmFsmTestAccess::leaveReady(gsm, "weak");
        TEST_ASSERT_TRUE(GsmFsmTestAccess::reattachCooldown(gsm) >=
                         before + Gsm::REATTACH_WEAK_RSSI_FLOOR_MS);
    }

    {
        GsmConfigGuard guard;
        GsmController gsm;
        GsmFsmTestAccess::setState(gsm, GsmState::READY);
        GsmFsmTestAccess::setApnAppliedValid(gsm, true);
        strlcpy(config.testBase().gsm.apn, "other", sizeof(config.testBase().gsm.apn));
        GsmFsmTestAccess::leaveReady(gsm, "apn");
        TEST_ASSERT_EQUAL_INT((int)GsmState::GPRS_SETUP, (int)GsmFsmTestAccess::state(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::setReattachBackoffStep(gsm, 3);
        GsmFsmTestAccess::setReattachCooldown(gsm, 12345);
        GsmFsmTestAccess::clearReattachBackoff(gsm);
        TEST_ASSERT_EQUAL_UINT8(0, GsmFsmTestAccess::reattachBackoffStep(gsm));
        TEST_ASSERT_EQUAL_UINT32(0, GsmFsmTestAccess::reattachCooldown(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::pollModemRx(gsm);
    }
}

static void test_core_sendat_queue_full_and_stop() {
    {
        GsmController gsm;
        for (uint8_t i = 0; i < Gsm::AT_QSIZE; i++) {
            TEST_ASSERT_TRUE(GsmFsmTestAccess::enqueueAt(
                gsm, "AT", atExpectMask(AtSession::Expect::Ok)));
        }
        TEST_ASSERT_FALSE(GsmFsmTestAccess::sendAt(
            gsm, "AT+CREG?", nullptr, GsmFsmTestAccess::AwaitKind::OK, 100));
        TEST_ASSERT_TRUE(test_log::contains("sendAt: queue full"));
        TEST_ASSERT_EQUAL_INT((int)GsmFsmTestAccess::AwaitKind::NONE,
                              (int)GsmFsmTestAccess::awaitKind(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::setState(gsm, GsmState::READY);
        GsmFsmTestAccess::setSignal(gsm, 17);
        GsmFsmTestAccess::rx(gsm, "+COPS: 0,0,\"MTS\",7");
        TEST_ASSERT_EQUAL_STRING("MTS", GsmFsmTestAccess::operatorName(gsm));
        GsmFsmTestAccess::stop(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmState::IDLE, (int)GsmFsmTestAccess::state(gsm));
        TEST_ASSERT_EQUAL_INT16(0, GsmFsmTestAccess::signal(gsm));
        TEST_ASSERT_EQUAL_STRING("", GsmFsmTestAccess::operatorName(gsm));
        GsmFsmTestAccess::stop(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmState::IDLE, (int)GsmFsmTestAccess::state(gsm));
    }
}

static void test_bringup_reset_note_and_open_uart() {
    {
        GsmController gsm;
        GsmFsmTestAccess::armSilentBaud(gsm);
        GsmFsmTestAccess::setApnAppliedValid(gsm, true);
        GsmFsmTestAccess::resetSessionAfterStop(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmInitPhase::None, (int)GsmFsmTestAccess::phase(gsm));
        TEST_ASSERT_FALSE(GsmFsmTestAccess::apnMatchesApplied(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::noteModemSoftReboot(gsm, true);
        TEST_ASSERT_TRUE(GsmFsmTestAccess::mqttHardDropPending(gsm));
        TEST_ASSERT_FALSE(GsmFsmTestAccess::apnMatchesApplied(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::openUart(gsm, 115200);
        TEST_ASSERT_EQUAL_UINT32(115200, GsmFsmTestAccess::baud(gsm));
    }
}

static void test_init_hypothesis_to_ready_resume() {
    GsmConfigGuard guard;
    GsmController gsm;
    GsmFsmTestAccess::armInit(gsm);

    Serial.clearTx();
    GsmFsmTestAccess::init(gsm);
    GsmFsmTestAccess::flushTx(gsm);
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT\r"));
    GsmFsmTestAccess::acceptOk(gsm);

    GsmFsmTestAccess::init(gsm);
    GsmFsmTestAccess::flushTx(gsm);
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+CGMI"));
    GsmFsmTestAccess::acceptOkText(gsm, "+CGMI: SIMCOM", "SIMCOM");

    GsmFsmTestAccess::init(gsm);
    GsmFsmTestAccess::init(gsm);
    GsmFsmTestAccess::flushTx(gsm);
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+IPR?"));
    GsmFsmTestAccess::acceptOkText(gsm, "+IPR: 115200", "+IPR: 115200");

    GsmFsmTestAccess::init(gsm);
    GsmFsmTestAccess::init(gsm);
    GsmFsmTestAccess::flushTx(gsm);
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+CREG?"));
    GsmFsmTestAccess::acceptOkText(gsm, "+CREG: 0,1", "+CREG: 0,1");

    GsmFsmTestAccess::init(gsm);
    GsmFsmTestAccess::init(gsm);
    GsmFsmTestAccess::flushTx(gsm);
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+CGATT?"));
    GsmFsmTestAccess::acceptOkText(gsm, "+CGATT: 1", "+CGATT: 1");

    GsmFsmTestAccess::init(gsm);
    GsmFsmTestAccess::init(gsm);
    GsmFsmTestAccess::flushTx(gsm);
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+SAPBR=2,1"));
    GsmFsmTestAccess::snapshotAppliedApn(gsm);
    GsmFsmTestAccess::acceptOkText(gsm, "+SAPBR: 1,1,\"10.1.2.3\"",
                                   "+SAPBR: 1,1,\"10.1.2.3\"");

    int guardSteps = 0;
    while (GsmFsmTestAccess::state(gsm) != GsmState::READY && guardSteps++ < 30) {
        GsmFsmTestAccess::init(gsm);
        GsmFsmTestAccess::acceptOk(gsm);
    }
    TEST_ASSERT_EQUAL_INT((int)GsmState::READY, (int)GsmFsmTestAccess::state(gsm));
    GsmFsmTestAccess::flushTx(gsm);
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+CSQ"));
}

static void test_init_ipr_mismatch_lock_flow() {
    GsmController gsm;
    GsmFsmTestAccess::setState(gsm, GsmState::INIT);
    GsmFsmTestAccess::setInitPhase(gsm, GsmInitPhase::DIprWait);
    GsmFsmTestAccess::appendText(gsm, "+IPR: 9600");
    GsmFsmTestAccess::setAwaitOk(gsm, true);

    GsmFsmTestAccess::init(gsm);
    TEST_ASSERT_EQUAL_INT((int)GsmInitPhase::DLockWaitIpr,
                          (int)GsmFsmTestAccess::phase(gsm));
    Serial.clearTx();
    GsmFsmTestAccess::flushTx(gsm);
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+IPR=115200"));
    GsmFsmTestAccess::acceptOk(gsm);

    GsmFsmTestAccess::init(gsm);
    TEST_ASSERT_EQUAL_INT((int)GsmInitPhase::DLockWaitW,
                          (int)GsmFsmTestAccess::phase(gsm));
    Serial.clearTx();
    GsmFsmTestAccess::flushTx(gsm);
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT&W"));
    GsmFsmTestAccess::acceptOk(gsm);

    GsmFsmTestAccess::init(gsm);
    TEST_ASSERT_EQUAL_INT((int)GsmInitPhase::DLockAwaitVerifyAt,
                          (int)GsmFsmTestAccess::phase(gsm));
    Serial.clearTx();
    GsmFsmTestAccess::flushTx(gsm);
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT\r"));
    GsmFsmTestAccess::acceptOk(gsm);

    GsmFsmTestAccess::init(gsm);
    TEST_ASSERT_EQUAL_INT((int)GsmInitPhase::CCreg,
                          (int)GsmFsmTestAccess::phase(gsm));
}

static void test_init_cgatt_retry_backoff() {
    GsmController gsm;
    GsmFsmTestAccess::setState(gsm, GsmState::INIT);
    GsmFsmTestAccess::setInitPhase(gsm, GsmInitPhase::CCgattWait);
    GsmFsmTestAccess::setAwaitError(gsm, true);

    GsmFsmTestAccess::init(gsm);
    TEST_ASSERT_EQUAL_INT((int)GsmInitPhase::CCgattBackoff,
                          (int)GsmFsmTestAccess::phase(gsm));
    test_clock::advance(Gsm::INIT_CGATT_RETRY_DELAY_MS + 1);
    GsmFsmTestAccess::init(gsm);
    TEST_ASSERT_EQUAL_INT((int)GsmInitPhase::CCgatt,
                          (int)GsmFsmTestAccess::phase(gsm));
    Serial.clearTx();
    GsmFsmTestAccess::init(gsm);
    GsmFsmTestAccess::flushTx(gsm);
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+CGATT?"));
}

static void test_init_precfun_and_post_cfun_baud_search() {
    {
        GsmController gsm;
        GsmFsmTestAccess::armInit(gsm);
        GsmFsmTestAccess::setFirstAtFallback(gsm, millis() - Gsm::PRE_CFUN_AFTER_MS - 1);
        GsmFsmTestAccess::setDidPreBaudSearchCfun(gsm, false);

        Serial.clearTx();
        GsmFsmTestAccess::init(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmInitPhase::PreCfunSend,
                              (int)GsmFsmTestAccess::phase(gsm));
        GsmFsmTestAccess::init(gsm);
        GsmFsmTestAccess::flushTx(gsm);
        TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+CFUN=1,1"));

        GsmFsmTestAccess::init(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmInitPhase::PreCfunQuiet,
                              (int)GsmFsmTestAccess::phase(gsm));
        test_clock::advance(Gsm::POST_CFUN_QUIET_MS + 1);
        GsmFsmTestAccess::init(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmInitPhase::HypSendAt,
                              (int)GsmFsmTestAccess::phase(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::armInit(gsm);
        GsmFsmTestAccess::setFirstAtFallback(gsm, millis() - Gsm::PRE_CFUN_AFTER_MS - 1);
        GsmFsmTestAccess::setDidPreBaudSearchCfun(gsm, true);

        GsmFsmTestAccess::init(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmInitPhase::BsSettle,
                              (int)GsmFsmTestAccess::phase(gsm));
        test_clock::advance(Gsm::BAUD_SEARCH_SETTLE_PER_BAUD_MS + 1);
        GsmFsmTestAccess::init(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmInitPhase::BsSendAt,
                              (int)GsmFsmTestAccess::phase(gsm));

        Serial.clearTx();
        GsmFsmTestAccess::init(gsm);
        GsmFsmTestAccess::flushTx(gsm);
        TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT\r"));
        GsmFsmTestAccess::acceptOk(gsm);

        GsmFsmTestAccess::init(gsm);
        GsmFsmTestAccess::flushTx(gsm);
        TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+CGMI"));
        GsmFsmTestAccess::acceptOkText(gsm, "+CGMI: SIMCOM", "SIMCOM");
        GsmFsmTestAccess::init(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmInitPhase::DIprQ,
                              (int)GsmFsmTestAccess::phase(gsm));
    }
}

static void test_init_baud_search_error_and_cgmi_failure() {
    {
        GsmController gsm;
        GsmFsmTestAccess::armInit(gsm);
        GsmFsmTestAccess::setBaudSearchActive(gsm, true);
        GsmFsmTestAccess::setInitPhase(gsm, GsmInitPhase::BsAwaitAt);
        GsmFsmTestAccess::setBaudSearchBaudIdx(gsm, 0);
        GsmFsmTestAccess::setAwaitError(gsm, true);
        GsmFsmTestAccess::init(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmInitPhase::BsSettle,
                              (int)GsmFsmTestAccess::phase(gsm));
        TEST_ASSERT_EQUAL_UINT8(1, GsmFsmTestAccess::baudSearchBaudIdx(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::armInit(gsm);
        GsmFsmTestAccess::setBaudSearchActive(gsm, true);
        GsmFsmTestAccess::setInitPhase(gsm, GsmInitPhase::BsAwaitAt);
        GsmFsmTestAccess::setBaudSearchBaudIdx(gsm, Gsm::UART_BAUD_CANDIDATE_COUNT - 1);
        GsmFsmTestAccess::setAwaitError(gsm, true);
        GsmFsmTestAccess::init(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmInitPhase::BsCooldown,
                              (int)GsmFsmTestAccess::phase(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::armInit(gsm);
        GsmFsmTestAccess::setBaudSearchActive(gsm, true);
        GsmFsmTestAccess::setInitPhase(gsm, GsmInitPhase::BsAwaitCgmi);
        GsmFsmTestAccess::setBaudSearchBaudIdx(gsm, 0);
        GsmFsmTestAccess::setAwaitError(gsm, true);
        GsmFsmTestAccess::init(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmInitPhase::BsSettle,
                              (int)GsmFsmTestAccess::phase(gsm));
        TEST_ASSERT_EQUAL_UINT8(1, GsmFsmTestAccess::baudSearchBaudIdx(gsm));
    }
}

static void test_init_early_ate_ipr_and_lock_failures() {
    {
        GsmController gsm;
        GsmFsmTestAccess::armInit(gsm);
        GsmFsmTestAccess::setInitPhase(gsm, GsmInitPhase::EarlyAteSend);
        GsmFsmTestAccess::init(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmInitPhase::EarlyAteWait,
                              (int)GsmFsmTestAccess::phase(gsm));
        GsmFsmTestAccess::setAwaitError(gsm, true);
        GsmFsmTestAccess::init(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmInitPhase::DIprQ,
                              (int)GsmFsmTestAccess::phase(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::armInit(gsm);
        GsmFsmTestAccess::setInitPhase(gsm, GsmInitPhase::DIprWait);
        GsmFsmTestAccess::setLastCommandTime(gsm, 1);
        GsmFsmTestAccess::setAwaitError(gsm, true);
        GsmFsmTestAccess::init(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmInitPhase::CCreg,
                              (int)GsmFsmTestAccess::phase(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::armInit(gsm);
        GsmFsmTestAccess::setInitPhase(gsm, GsmInitPhase::DIprWait);
        GsmFsmTestAccess::setLastCommandTime(gsm, 1);
        GsmFsmTestAccess::beginAwait(gsm, GsmFsmTestAccess::AwaitKind::OK, 1);
        test_clock::advance(2);
        GsmFsmTestAccess::init(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmInitPhase::CCreg,
                              (int)GsmFsmTestAccess::phase(gsm));
    }

    const GsmInitPhase lockPhases[] = {
        GsmInitPhase::DLockWaitIpr,
        GsmInitPhase::DLockWaitW,
        GsmInitPhase::DLockAwaitVerifyAt,
    };
    for (GsmInitPhase phase : lockPhases) {
        GsmController gsm;
        GsmFsmTestAccess::armInit(gsm);
        GsmFsmTestAccess::setInitPhase(gsm, phase);
        GsmFsmTestAccess::setAwaitError(gsm, true);
        GsmFsmTestAccess::init(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmInitPhase::CCreg,
                              (int)GsmFsmTestAccess::phase(gsm));
    }
}

static void test_init_creg_and_sapbr_failure_targets() {
    {
        GsmController gsm;
        GsmFsmTestAccess::armInit(gsm);
        GsmFsmTestAccess::setInitPhase(gsm, GsmInitPhase::CCregWait);
        GsmFsmTestAccess::setAwaitError(gsm, true);
        GsmFsmTestAccess::init(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmInitPhase::ModAte,
                              (int)GsmFsmTestAccess::phase(gsm));
        TEST_ASSERT_EQUAL_INT((int)GsmState::REGISTERING,
                              (int)GsmFsmTestAccess::postResumeTarget(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::armInit(gsm);
        GsmFsmTestAccess::setInitPhase(gsm, GsmInitPhase::CSapbrWait);
        GsmFsmTestAccess::setCregStat(gsm, 1);
        GsmFsmTestAccess::setAwaitError(gsm, true);
        GsmFsmTestAccess::init(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmInitPhase::ModAte,
                              (int)GsmFsmTestAccess::phase(gsm));
        TEST_ASSERT_EQUAL_INT((int)GsmState::GPRS_SETUP,
                              (int)GsmFsmTestAccess::postResumeTarget(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::armInit(gsm);
        GsmFsmTestAccess::setInitPhase(gsm, GsmInitPhase::CSapbrWait);
        GsmFsmTestAccess::setCregStat(gsm, 0);
        GsmFsmTestAccess::setAwaitError(gsm, true);
        GsmFsmTestAccess::init(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmInitPhase::ModAte,
                              (int)GsmFsmTestAccess::phase(gsm));
        TEST_ASSERT_EQUAL_INT((int)GsmState::REGISTERING,
                              (int)GsmFsmTestAccess::postResumeTarget(gsm));
    }

    {
        GsmController gsm;
        GsmFsmTestAccess::armInit(gsm);
        GsmFsmTestAccess::setInitPhase(gsm, GsmInitPhase::CSapbrWait);
        GsmFsmTestAccess::setCregStat(gsm, 1);
        GsmFsmTestAccess::setAwaitOk(gsm, true);
        GsmFsmTestAccess::init(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmState::GPRS_SETUP,
                              (int)GsmFsmTestAccess::postResumeTarget(gsm));
    }
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_creg_home_moves_to_gprs_setup);
    RUN_TEST(test_gprs_apn_then_warm_bearer_reaches_ready);
    RUN_TEST(test_silent_modem_baud_search_stops_at_round_limit);
    RUN_TEST(test_urc_csq_signal_and_ber);
    RUN_TEST(test_urc_operator_and_snapshots);
    RUN_TEST(test_urc_cntp_status_and_voice_fallback);
    RUN_TEST(test_await_flags_timeout_and_stale_id);
    RUN_TEST(test_await_creg_and_ip_lines);
    RUN_TEST(test_registration_creg5_and_retry_error);
    RUN_TEST(test_registration_searching_timeout_and_resend);
    RUN_TEST(test_gprs_setup_user_pass_and_apn_snapshot);
    RUN_TEST(test_gprs_setup_error_timeout_and_bad_apn);
    RUN_TEST(test_gprs_attach_probe_fallback_and_ready);
    RUN_TEST(test_gprs_attach_waits_without_result);
    RUN_TEST(test_gprs_attach_and_getip_failures);
    RUN_TEST(test_update_dispatches_all_states);
    RUN_TEST(test_update_drains_at_result_and_prompt);
    RUN_TEST(test_absorb_result_and_stall_fingerprint);
    RUN_TEST(test_ready_reattach_apn_and_diagnostics);
    RUN_TEST(test_ready_user_reboot_and_service_busy);
    RUN_TEST(test_error_recovery_cooldown_levels_and_restart);
    RUN_TEST(test_time_sync_cclk_success_and_guards);
    RUN_TEST(test_time_sync_cclk_lite_soft_miss_and_guards);
    RUN_TEST(test_time_sync_cipgsmloc_success);
    RUN_TEST(test_time_sync_cntp_success);
    RUN_TEST(test_time_sync_failure_masks);
    RUN_TEST(test_core_state_strings_and_response_ring);
    RUN_TEST(test_core_ipr_and_bearer_classification);
    RUN_TEST(test_core_leave_ready_and_reattach_backoff);
    RUN_TEST(test_core_sendat_queue_full_and_stop);
    RUN_TEST(test_bringup_reset_note_and_open_uart);
    RUN_TEST(test_init_hypothesis_to_ready_resume);
    RUN_TEST(test_init_ipr_mismatch_lock_flow);
    RUN_TEST(test_init_cgatt_retry_backoff);
    RUN_TEST(test_init_precfun_and_post_cfun_baud_search);
    RUN_TEST(test_init_baud_search_error_and_cgmi_failure);
    RUN_TEST(test_init_early_ate_ipr_and_lock_failures);
    RUN_TEST(test_init_creg_and_sapbr_failure_targets);
    return UNITY_END();
}
