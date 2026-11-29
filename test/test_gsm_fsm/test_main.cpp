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
    static int16_t signalBer(const GsmController& gsm) { return gsm._signalBer; }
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
    return UNITY_END();
}
