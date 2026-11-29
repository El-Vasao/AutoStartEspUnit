#include <unity.h>

#include <string.h>

#include "Arduino.h"
#include "HostFakes.h"
#include "LogSink.h"
#include "config/Config.h"
#include "core/Core.h"
#include "gsm/GsmController.h"
#include "modem/AtSession.h"
#include "program/ProgramExecutor.h"

struct GsmVoiceTestAccess {
    using AwaitKind = GsmController::AwaitKind;

    static void armInboundHangup(GsmController& gsm, uint8_t programId) {
        gsm._state = GsmState::READY;
        gsm._voiceKind = GsmController::VoiceKind::Inbound;
        gsm._voicePhase = GsmController::VoicePhase::HangupSend;
        gsm._voicePendingProgramId = programId;
        gsm._voicePendingProgramValid = true;
        gsm._voiceResultOk = true;
        gsm._voiceEpochStartMs = millis();
        gsm._voiceHangupDeadlineMs = 0;
    }

    static void armSmsWaitOk(GsmController& gsm) {
        gsm._state = GsmState::READY;
        gsm._voiceKind = GsmController::VoiceKind::OutSms;
        gsm._voicePhase = GsmController::VoicePhase::CmgsWaitOk;
        // Эпоха уже дольше голосового потолка; await submit ещё жив.
        gsm._voiceEpochStartMs = millis() - Gsm::VOICE_CALL_CEILING_MS - 1000;
        gsm._voiceResultReady = false;
        gsm._voiceResultOk = false;
        gsm.beginAwait(GsmController::AwaitKind::OK, Gsm::SMS_CMGS_SUBMIT_TIMEOUT_MS);
    }

    static bool holdAtBusy(GsmController& gsm) {
        AtSession::Request req{};
        req.cmd = "AT";
        req.timeoutMs = 60000;
        req.expectMask = (uint8_t)AtSession::Expect::Ok;
        if (!gsm._stack.at.enqueue(req)) return false;
        gsm._stack.at.tick(millis());
        return gsm._stack.at.isBusy();
    }

    static void service(GsmController& gsm) { gsm.serviceVoice_(millis()); }

    static void rx(GsmController& gsm, const char* line) { gsm.onRxLine(line); }

    static void armCollectPassword(GsmController& gsm) {
        gsm._state = GsmState::READY;
        gsm._voiceKind = GsmController::VoiceKind::Inbound;
        gsm._voicePhase = GsmController::VoicePhase::CollectPassword;
        gsm._voiceEpochStartMs = millis();
        gsm._voiceDtmfLen = 0;
        gsm._voiceDtmfBuf[0] = '\0';
        gsm._voiceProgDigitLen = 0;
        gsm._voiceProgDigits[0] = '\0';
        gsm._voicePendingProgramValid = false;
    }

    static void armReady(GsmController& gsm, bool tcpConnected) {
        gsm._state = GsmState::READY;
        gsm._stack.tcp.testSetConnected(tcpConnected);
    }

    static bool pumpOk(GsmController& gsm) {
        gsm._stack.at.tick(millis());
        if (!gsm._stack.at.hasResult()) gsm._stack.at.onLine("OK");
        if (!gsm._stack.at.hasResult()) return false;
        const AtSession::Result r = gsm._stack.at.takeResult();
        (void)gsm._stack.tcp.consumeAtResult(r);
        gsm.onRxLine("OK");
        return true;
    }

    static void tickAt(GsmController& gsm) { gsm._stack.at.tick(millis()); }
    static void atByte(GsmController& gsm, char c) { gsm._stack.at.onByte(c); }
    static void drain(GsmController& gsm) { gsm.drainAtResult_(); }
    static void notifyDrained(GsmController& gsm) { gsm.notifyMqttDrainedForServiceEpoch(); }

    static GsmController::VoicePhase phase(const GsmController& gsm) { return gsm._voicePhase; }
    static void setPhase(GsmController& gsm, GsmController::VoicePhase phase) {
        gsm._voicePhase = phase;
        gsm._voiceEpochStartMs = millis();
    }
    static void setPhaseDeadline(GsmController& gsm, uint32_t deadline) {
        gsm._voicePhaseDeadlineMs = deadline;
    }
    static void setHangupDeadline(GsmController& gsm, uint32_t deadline) {
        gsm._voiceHangupDeadlineMs = deadline;
    }
    static void setNoCarrier(GsmController& gsm, bool v) { gsm._voiceNoCarrier = v; }
    static void setKind(GsmController& gsm, GsmController::VoiceKind kind) { gsm._voiceKind = kind; }
    static void setResult(GsmController& gsm, bool ready, bool ok) {
        gsm._voiceResultReady = ready;
        gsm._voiceResultOk = ok;
    }
    static void beginAwait(GsmController& gsm, GsmController::AwaitKind kind, uint32_t timeoutMs) {
        gsm.beginAwait(kind, timeoutMs);
    }
    static void setAwaitError(GsmController& gsm, bool v) { gsm._awaitError = v; }
    static void setAwaitOk(GsmController& gsm, bool v) { gsm._awaitOk = v; }
    static GsmController::VoiceKind kind(const GsmController& gsm) { return gsm._voiceKind; }
    static const char* phone(const GsmController& gsm) { return gsm._voicePhone; }
    static bool resultReady(const GsmController& gsm) { return gsm._voiceResultReady; }
    static bool resultOk(const GsmController& gsm) { return gsm._voiceResultOk; }

    static bool pendingValid(const GsmController& gsm) { return gsm._voicePendingProgramValid; }
};

void setUp() {
    test_clock::set(10000);
    test_log::clear();
    Serial.clearTx();
    config.testBase().gsm.owner_phone[0] = '\0';
    config.testBase().gsm.dtmf_password[0] = '\0';
    ExecutorTestProbe::reset();
    ExecutorTestProbe::intercept = false;
    ProgramExecutorTestFlags::set(false, false);
}

void tearDown() {}

static void test_hangup_send_deadline_does_not_start_program() {
    GsmController gsm;
    GsmVoiceTestAccess::armInboundHangup(gsm, 4);
    TEST_ASSERT_TRUE(GsmVoiceTestAccess::holdAtBusy(gsm));

    GsmVoiceTestAccess::service(gsm);
    TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::HangupSend, (int)GsmVoiceTestAccess::phase(gsm));
    TEST_ASSERT_TRUE(GsmVoiceTestAccess::pendingValid(gsm));
    TEST_ASSERT_NULL(strstr(Serial.tx(), "ATH"));

    test_clock::advance(Gsm::VOICE_HANGUP_TIMEOUT_MS);
    GsmVoiceTestAccess::service(gsm);

    uint8_t programId = 99;
    TEST_ASSERT_FALSE(gsm.takePendingProgramStart(programId));
    TEST_ASSERT_EQUAL_UINT8(99, programId);
    TEST_ASSERT_FALSE(GsmVoiceTestAccess::pendingValid(gsm));
    TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::FinishFail, (int)GsmVoiceTestAccess::phase(gsm));
    TEST_ASSERT_TRUE((int)GsmVoiceTestAccess::phase(gsm) != (int)GsmController::VoicePhase::FinishOk);
    TEST_ASSERT_NULL(strstr(Serial.tx(), "ATH"));
}

static void test_sms_wait_ok_ignores_voice_epoch_ceiling() {
    GsmController gsm;
    GsmVoiceTestAccess::armSmsWaitOk(gsm);

    GsmVoiceTestAccess::service(gsm);

    TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::CmgsWaitOk,
                          (int)GsmVoiceTestAccess::phase(gsm));
    TEST_ASSERT_FALSE(test_log::contains("voice: epoch ceiling"));
}

static void test_ring_during_mqtt_drains_cip_before_answer() {
    strlcpy(config.testBase().gsm.owner_phone, "+79991234567", sizeof(config.testBase().gsm.owner_phone));
    strlcpy(config.testBase().gsm.dtmf_password, "12", sizeof(config.testBase().gsm.dtmf_password));

    GsmController gsm;
    GsmVoiceTestAccess::armReady(gsm, true);

    GsmVoiceTestAccess::rx(gsm, "RING");
    GsmVoiceTestAccess::rx(gsm, "+CLIP: \"+79991234567\",145");
    TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::NeedMqttDrain, (int)GsmVoiceTestAccess::phase(gsm));

    GsmVoiceTestAccess::service(gsm);
    TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::NeedMqttDrain, (int)GsmVoiceTestAccess::phase(gsm));
    TEST_ASSERT_NULL(strstr(Serial.tx(), "ATA"));
    TEST_ASSERT_NULL(strstr(Serial.tx(), "CIPCLOSE"));

    gsm.notifyMqttDrainedForServiceEpoch();
    GsmVoiceTestAccess::service(gsm);
    TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::StopTcp, (int)GsmVoiceTestAccess::phase(gsm));
    TEST_ASSERT_NULL(strstr(Serial.tx(), "ATA"));

    TEST_ASSERT_TRUE(GsmVoiceTestAccess::pumpOk(gsm));
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+CIPCLOSE"));
    TEST_ASSERT_NULL(strstr(Serial.tx(), "ATA"));

    Serial.clearTx();
    GsmVoiceTestAccess::service(gsm);
    TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::AnswerSend, (int)GsmVoiceTestAccess::phase(gsm));
    GsmVoiceTestAccess::service(gsm);
    GsmVoiceTestAccess::tickAt(gsm);
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "ATA"));
    TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::AnswerWait, (int)GsmVoiceTestAccess::phase(gsm));
}

static void test_dtmf_during_starter_step_is_taken_for_start_same_tick() {
    strlcpy(config.testBase().gsm.dtmf_password, "12", sizeof(config.testBase().gsm.dtmf_password));
    GsmController gsm;
    GsmVoiceTestAccess::armCollectPassword(gsm);
    ProgramExecutor& running = core.getProgramExecutor();
    ProgramExecutorTestFlags::set(running, 1, true, true);
    TEST_ASSERT_TRUE(running.isInStarterStep());

    GsmVoiceTestAccess::rx(gsm, "+DTMF: 1");
    uint8_t programId = 0;
    TEST_ASSERT_FALSE(gsm.takePendingProgramStart(programId));
    GsmVoiceTestAccess::rx(gsm, "+DTMF: 2");
    GsmVoiceTestAccess::rx(gsm, "+DTMF: 4");
    GsmVoiceTestAccess::rx(gsm, "+DTMF: #");

    TEST_ASSERT_TRUE(gsm.takePendingProgramStart(programId));
    TEST_ASSERT_EQUAL_UINT8(4, programId);
    TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::HangupSend, (int)GsmVoiceTestAccess::phase(gsm));
    // Тот же тик: Core вызывает start() поверх ENGINE_START; здесь считаем вызов, без загрузки JSON.
    ExecutorTestProbe::intercept = true;
    TEST_ASSERT_TRUE(running.start(programId));
    TEST_ASSERT_EQUAL_UINT8(4, ExecutorTestProbe::lastStartId);
    TEST_ASSERT_EQUAL_INT(1, ExecutorTestProbe::starts);
}

static void test_request_call_owner_guards_and_success() {
    {
        GsmController gsm;
        GsmVoiceTestAccess::armReady(gsm, false);
        TEST_ASSERT_FALSE(gsm.requestCallOwner());
        TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::Idle,
                              (int)GsmVoiceTestAccess::phase(gsm));
    }

    strlcpy(config.testBase().gsm.owner_phone, "+79991234567",
            sizeof(config.testBase().gsm.owner_phone));
    GsmController gsm;
    GsmVoiceTestAccess::armReady(gsm, false);
    TEST_ASSERT_TRUE(gsm.requestCallOwner());
    TEST_ASSERT_EQUAL_INT((int)GsmController::VoiceKind::OutCall,
                          (int)GsmVoiceTestAccess::kind(gsm));
    TEST_ASSERT_EQUAL_STRING("+79991234567", GsmVoiceTestAccess::phone(gsm));
    TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::NeedMqttDrain,
                          (int)GsmVoiceTestAccess::phase(gsm));
    TEST_ASSERT_FALSE(gsm.requestCallOwner());

    GsmVoiceTestAccess::notifyDrained(gsm);
    GsmVoiceTestAccess::service(gsm);
    TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::DialSend,
                          (int)GsmVoiceTestAccess::phase(gsm));
    GsmVoiceTestAccess::service(gsm);
    GsmVoiceTestAccess::tickAt(gsm);
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "ATD+79991234567;"));
    TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::DialWaitOk,
                          (int)GsmVoiceTestAccess::phase(gsm));
    TEST_ASSERT_TRUE(GsmVoiceTestAccess::pumpOk(gsm));
    GsmVoiceTestAccess::service(gsm);
    TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::DialRing,
                          (int)GsmVoiceTestAccess::phase(gsm));

    test_clock::advance(Gsm::VOICE_CLCC_POLL_MS + 1);
    GsmVoiceTestAccess::service(gsm);
    GsmVoiceTestAccess::tickAt(gsm);
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+CLCC"));
    GsmVoiceTestAccess::rx(gsm, "+CLCC: 1,0,0");
    GsmVoiceTestAccess::service(gsm);
    TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::HangupSend,
                          (int)GsmVoiceTestAccess::phase(gsm));
    TEST_ASSERT_TRUE(GsmVoiceTestAccess::pumpOk(gsm));
    GsmVoiceTestAccess::service(gsm);
    GsmVoiceTestAccess::tickAt(gsm);
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "ATH"));
    TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::HangupWait,
                          (int)GsmVoiceTestAccess::phase(gsm));
    TEST_ASSERT_TRUE(GsmVoiceTestAccess::pumpOk(gsm));
    GsmVoiceTestAccess::service(gsm);
    GsmVoiceTestAccess::service(gsm);
    TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::Idle,
                          (int)GsmVoiceTestAccess::phase(gsm));
    TEST_ASSERT_TRUE(GsmVoiceTestAccess::resultReady(gsm));
    TEST_ASSERT_TRUE(GsmVoiceTestAccess::resultOk(gsm));
    bool ok = false;
    TEST_ASSERT_TRUE(gsm.takeVoiceOpResult(ok));
    TEST_ASSERT_TRUE(ok);
}

static void test_request_sms_owner_guards_and_success() {
    strlcpy(config.testBase().gsm.owner_phone, "+79991234567",
            sizeof(config.testBase().gsm.owner_phone));

    {
        GsmController gsm;
        GsmVoiceTestAccess::armReady(gsm, false);
        TEST_ASSERT_FALSE(gsm.requestSmsOwner(nullptr));
        TEST_ASSERT_FALSE(gsm.requestSmsOwner(""));
    }

    GsmController gsm;
    GsmVoiceTestAccess::armReady(gsm, false);
    TEST_ASSERT_TRUE(gsm.requestSmsOwner("hello"));
    TEST_ASSERT_EQUAL_INT((int)GsmController::VoiceKind::OutSms,
                          (int)GsmVoiceTestAccess::kind(gsm));
    TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::NeedMqttDrain,
                          (int)GsmVoiceTestAccess::phase(gsm));
    TEST_ASSERT_FALSE(gsm.requestSmsOwner("again"));

    GsmVoiceTestAccess::notifyDrained(gsm);
    GsmVoiceTestAccess::service(gsm);
    TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::CmgsCmgfSend,
                          (int)GsmVoiceTestAccess::phase(gsm));
    GsmVoiceTestAccess::service(gsm);
    TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::CmgsCmgfWait,
                          (int)GsmVoiceTestAccess::phase(gsm));
    GsmVoiceTestAccess::tickAt(gsm);
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+CMGF=1"));
    TEST_ASSERT_TRUE(GsmVoiceTestAccess::pumpOk(gsm));
    GsmVoiceTestAccess::service(gsm);
    TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::CmgsSend,
                          (int)GsmVoiceTestAccess::phase(gsm));

    GsmVoiceTestAccess::service(gsm);
    GsmVoiceTestAccess::tickAt(gsm);
    TEST_ASSERT_NOT_NULL(strstr(Serial.tx(), "AT+CMGS=\"+79991234567\""));
    GsmVoiceTestAccess::atByte(gsm, '>');
    GsmVoiceTestAccess::drain(gsm);
    GsmVoiceTestAccess::service(gsm);
    TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::CmgsSendBody,
                          (int)GsmVoiceTestAccess::phase(gsm));
    GsmVoiceTestAccess::service(gsm);
    TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::CmgsWaitOk,
                          (int)GsmVoiceTestAccess::phase(gsm));
    GsmVoiceTestAccess::rx(gsm, "OK");
    GsmVoiceTestAccess::service(gsm);
    GsmVoiceTestAccess::service(gsm);

    bool ok = false;
    TEST_ASSERT_TRUE(gsm.takeVoiceOpResult(ok));
    TEST_ASSERT_TRUE(ok);
    TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::Idle,
                          (int)GsmVoiceTestAccess::phase(gsm));
}

static void test_voice_error_and_timeout_phases() {
    {
        GsmController gsm;
        GsmVoiceTestAccess::armReady(gsm, false);
        GsmVoiceTestAccess::setKind(gsm, GsmController::VoiceKind::OutCall);
        GsmVoiceTestAccess::setPhase(gsm, GsmController::VoicePhase::DialWaitOk);
        GsmVoiceTestAccess::setAwaitError(gsm, true);
        GsmVoiceTestAccess::service(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::FinishFail,
                              (int)GsmVoiceTestAccess::phase(gsm));
        GsmVoiceTestAccess::service(gsm);
        TEST_ASSERT_TRUE(GsmVoiceTestAccess::resultReady(gsm));
        TEST_ASSERT_FALSE(GsmVoiceTestAccess::resultOk(gsm));
    }

    {
        GsmController gsm;
        GsmVoiceTestAccess::armReady(gsm, false);
        GsmVoiceTestAccess::setKind(gsm, GsmController::VoiceKind::OutCall);
        GsmVoiceTestAccess::setPhase(gsm, GsmController::VoicePhase::DialWaitOk);
        GsmVoiceTestAccess::beginAwait(gsm, GsmVoiceTestAccess::AwaitKind::OK, 1);
        test_clock::advance(2);
        GsmVoiceTestAccess::service(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::FinishFail,
                              (int)GsmVoiceTestAccess::phase(gsm));
    }

    {
        GsmController gsm;
        GsmVoiceTestAccess::armReady(gsm, false);
        GsmVoiceTestAccess::setKind(gsm, GsmController::VoiceKind::OutSms);
        GsmVoiceTestAccess::setPhase(gsm, GsmController::VoicePhase::CmgsCmgfWait);
        GsmVoiceTestAccess::setAwaitError(gsm, true);
        GsmVoiceTestAccess::service(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::FinishFail,
                              (int)GsmVoiceTestAccess::phase(gsm));
        TEST_ASSERT_TRUE(test_log::contains("CMGF=1 failed"));
    }

    {
        GsmController gsm;
        GsmVoiceTestAccess::armReady(gsm, false);
        GsmVoiceTestAccess::setKind(gsm, GsmController::VoiceKind::OutSms);
        GsmVoiceTestAccess::setPhase(gsm, GsmController::VoicePhase::CmgsWaitPrompt);
        GsmVoiceTestAccess::setPhaseDeadline(gsm, millis() - 1);
        GsmVoiceTestAccess::service(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::CmgsAbortEsc,
                              (int)GsmVoiceTestAccess::phase(gsm));
        GsmVoiceTestAccess::setAwaitError(gsm, true);
        GsmVoiceTestAccess::service(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::FinishFail,
                              (int)GsmVoiceTestAccess::phase(gsm));
    }

    {
        GsmController gsm;
        GsmVoiceTestAccess::armReady(gsm, false);
        GsmVoiceTestAccess::setKind(gsm, GsmController::VoiceKind::OutSms);
        GsmVoiceTestAccess::setPhase(gsm, GsmController::VoicePhase::CmgsWaitOk);
        GsmVoiceTestAccess::setAwaitError(gsm, true);
        GsmVoiceTestAccess::service(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::CmgsAbortEsc,
                              (int)GsmVoiceTestAccess::phase(gsm));
        GsmVoiceTestAccess::setAwaitOk(gsm, true);
        GsmVoiceTestAccess::service(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::FinishFail,
                              (int)GsmVoiceTestAccess::phase(gsm));
    }

    {
        GsmController gsm;
        GsmVoiceTestAccess::armReady(gsm, false);
        GsmVoiceTestAccess::setKind(gsm, GsmController::VoiceKind::Inbound);
        GsmVoiceTestAccess::setPhase(gsm, GsmController::VoicePhase::AnswerWait);
        GsmVoiceTestAccess::setAwaitError(gsm, true);
        GsmVoiceTestAccess::service(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::FinishFail,
                              (int)GsmVoiceTestAccess::phase(gsm));
    }

    {
        GsmController gsm;
        GsmVoiceTestAccess::armReady(gsm, false);
        GsmVoiceTestAccess::setKind(gsm, GsmController::VoiceKind::OutCall);
        GsmVoiceTestAccess::setPhase(gsm, GsmController::VoicePhase::HangupWait);
        GsmVoiceTestAccess::setAwaitError(gsm, true);
        GsmVoiceTestAccess::service(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::FinishFail,
                              (int)GsmVoiceTestAccess::phase(gsm));
    }

    {
        GsmController gsm;
        GsmVoiceTestAccess::armReady(gsm, false);
        GsmVoiceTestAccess::setKind(gsm, GsmController::VoiceKind::Inbound);
        GsmVoiceTestAccess::setPhase(gsm, GsmController::VoicePhase::CollectPassword);
        GsmVoiceTestAccess::setPhaseDeadline(gsm, millis() - 1);
        GsmVoiceTestAccess::service(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::HangupSend,
                              (int)GsmVoiceTestAccess::phase(gsm));
        TEST_ASSERT_TRUE(test_log::contains("password timeout"));
    }

    {
        GsmController gsm;
        GsmVoiceTestAccess::armReady(gsm, false);
        GsmVoiceTestAccess::setKind(gsm, GsmController::VoiceKind::Inbound);
        GsmVoiceTestAccess::setPhase(gsm, GsmController::VoicePhase::CollectProgId);
        GsmVoiceTestAccess::setPhaseDeadline(gsm, millis() - 1);
        GsmVoiceTestAccess::service(gsm);
        TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::HangupSend,
                              (int)GsmVoiceTestAccess::phase(gsm));
        TEST_ASSERT_FALSE(GsmVoiceTestAccess::pendingValid(gsm));
        TEST_ASSERT_TRUE(test_log::contains("program id timeout"));
    }
}

static void test_voice_abort_and_inbound_guards() {
    {
        GsmController gsm;
        GsmVoiceTestAccess::armReady(gsm, false);
        GsmVoiceTestAccess::setKind(gsm, GsmController::VoiceKind::OutCall);
        GsmVoiceTestAccess::setPhase(gsm, GsmController::VoicePhase::NeedMqttDrain);
        gsm.abortModemServiceEpoch();
        TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::Idle,
                              (int)GsmVoiceTestAccess::phase(gsm));
        TEST_ASSERT_TRUE(GsmVoiceTestAccess::resultReady(gsm));
        TEST_ASSERT_FALSE(GsmVoiceTestAccess::resultOk(gsm));
    }

    {
        GsmController gsm;
        GsmVoiceTestAccess::armReady(gsm, false);
        GsmVoiceTestAccess::setKind(gsm, GsmController::VoiceKind::OutCall);
        GsmVoiceTestAccess::setPhase(gsm, GsmController::VoicePhase::DialRing);
        gsm.abortModemServiceEpoch();
        TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::HangupSend,
                              (int)GsmVoiceTestAccess::phase(gsm));
    }

    {
        GsmController gsm;
        GsmVoiceTestAccess::armReady(gsm, false);
        GsmVoiceTestAccess::setPhase(gsm, GsmController::VoicePhase::Idle);
        gsm.notifyMqttDrainedForServiceEpoch();
        TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::Idle,
                              (int)GsmVoiceTestAccess::phase(gsm));
        gsm.abortModemServiceEpoch();
        TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::Idle,
                              (int)GsmVoiceTestAccess::phase(gsm));
    }

    {
        GsmController gsm;
        GsmVoiceTestAccess::armReady(gsm, false);
        GsmVoiceTestAccess::rx(gsm, "RING");
        TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::Idle,
                              (int)GsmVoiceTestAccess::phase(gsm));
        GsmVoiceTestAccess::rx(gsm, "+CLIP: \"+79991234567\",145");
        TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::Idle,
                              (int)GsmVoiceTestAccess::phase(gsm));
    }

    {
        strlcpy(config.testBase().gsm.owner_phone, "+79991234567",
                sizeof(config.testBase().gsm.owner_phone));
        strlcpy(config.testBase().gsm.dtmf_password, "12",
                sizeof(config.testBase().gsm.dtmf_password));
        GsmController gsm;
        GsmVoiceTestAccess::armReady(gsm, false);
        GsmVoiceTestAccess::rx(gsm, "RING");
        GsmVoiceTestAccess::rx(gsm, "+CLIP: \"+79990000000\",145");
        TEST_ASSERT_EQUAL_INT((int)GsmController::VoicePhase::Idle,
                              (int)GsmVoiceTestAccess::phase(gsm));
        TEST_ASSERT_TRUE(test_log::contains("CLIP rejected"));
    }
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_hangup_send_deadline_does_not_start_program);
    RUN_TEST(test_sms_wait_ok_ignores_voice_epoch_ceiling);
    RUN_TEST(test_ring_during_mqtt_drains_cip_before_answer);
    RUN_TEST(test_dtmf_during_starter_step_is_taken_for_start_same_tick);
    RUN_TEST(test_request_call_owner_guards_and_success);
    RUN_TEST(test_request_sms_owner_guards_and_success);
    RUN_TEST(test_voice_error_and_timeout_phases);
    RUN_TEST(test_voice_abort_and_inbound_guards);
    return UNITY_END();
}
