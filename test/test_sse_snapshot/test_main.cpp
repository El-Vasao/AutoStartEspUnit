#include <unity.h>

#include <string.h>

#include "HostFakes.h"
#include "common/Constants.h"
#include "core/Core.h"
#include "core/ErrorManager.h"
#include "core/FlashCommitCoordinator.h"
#include "io/DigitalInputs.h"
#include "io/RelayController.h"
#include "io/SensorsController.h"
#include "web/internal/SseIncCommon.h"
#include "web/internal/SseStatusPort.h"

// Глобальный flashCommit — из FlashCommitCoordinator.cpp (native filter).

namespace {

class BufPrint : public Print {
public:
    size_t write(uint8_t c) override {
        if (n_ + 1 < sizeof(buf_)) {
            buf_[n_++] = static_cast<char>(c);
            buf_[n_] = '\0';
        } else {
            n_++;
        }
        return 1;
    }
    const char* data() const { return buf_; }

private:
    char buf_[2048]{};
    size_t n_{0};
};

} // namespace

void setUp() {
    test_gpio::reset();
    core.getRelay().begin();
    core.getRelay().allOff();
    core.getInputs().begin();
    core.getErrorManager().clear();
    ProgramExecutorTestFlags::set(false, false);
}

void tearDown() {}

static void test_hardware_payload_matches_golden_json() {
    TEST_ASSERT_TRUE(core.getRelay().on(0));
    core.getSensors().testSetVoltage(12.5f, true);

    SseStatusPort st;
    st.relay = &core.getRelay();
    st.inputs = &core.getInputs();
    st.sensors = &core.getSensors();
    st.engineRunning = true;

    BufPrint out;
    sse_inc_detail::emitHardwarePayload(out, st);
    const char* golden =
        "{\"relaysById\":{\"K1\":true,\"K2\":false,\"K3\":false,\"K4\":false,\"K5\":false},"
        "\"inputsById\":{\"IN1\":false,\"IN2\":false,\"IN3\":false},"
        "\"inputFrequenciesById\":{\"IN1\":null,\"IN2\":null,\"IN3\":null},"
        "\"inputsEnabledById\":{\"IN1\":true,\"IN2\":true,\"IN3\":true},"
        "\"tempSensors\":["
        "{\"id\":null,\"valid\":false,\"lastMs\":0,\"t\":null},"
        "{\"id\":null,\"valid\":false,\"lastMs\":0,\"t\":null},"
        "{\"id\":null,\"valid\":false,\"lastMs\":0,\"t\":null}"
        "],\"voltage\":12.50,\"engineRunning\":true}";
    TEST_ASSERT_EQUAL_STRING(golden, out.data());
}

static void test_queue_threshold_and_dedup() {
    // web.md: hard = SSE_MAX_QUEUED_MESSAGES (21), soft gate для tick = hard−3.
    // Отдельный STATUS_QUEUE_MAX / SSE_SOFT_QUEUE_MAX = 20 — для log/status backpressure.
    TEST_ASSERT_EQUAL_UINT32(20, (uint32_t)WebSseLimits::SSE_SOFT_QUEUE_MAX);
    TEST_ASSERT_EQUAL_UINT32(20, (uint32_t)WebSseLimits::STATUS_QUEUE_MAX);
    TEST_ASSERT_EQUAL_UINT32(18, (uint32_t)sse_inc_detail::sseSoftQueueThreshold(21));
    TEST_ASSERT_EQUAL_UINT32(1, (uint32_t)sse_inc_detail::sseSoftQueueThreshold(4));
    TEST_ASSERT_TRUE(sse_inc_detail::sseDedupChanged(0, 1));
    TEST_ASSERT_FALSE(sse_inc_detail::sseDedupChanged(0xA5A5A5A5u, 0xA5A5A5A5u));
}

static void test_runtime_program_and_flash_payloads() {
    {
        SseStatusPort st;
        st.thermostatRuntime = true;
        st.thermostatAllowed = true;
        st.batterySaverRuntime = true;
        st.batterySaverAllowed = true;
        st.batterySaverAttemptsToday = 2;
        BufPrint out;
        sse_inc_detail::emitRuntimePayload(out, st);
        TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"thermostat\":true"));
        TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"thermostatAllowed\":true"));
        TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"batterySaver\":true"));
        TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"batterySaverAllowed\":true"));
        TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"batterySaverAttemptsToday\":2"));
        TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"inputTriggersById\":{}"));
        TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"tempTriggersById\":{}"));
    }

    {
        SseStatusPort st;
        st.program = &core.getProgramExecutor();
        BufPrint out;
        sse_inc_detail::emitProgramPayload(out, st);
        TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"currentProgramName\":null"));
        TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"programRunning\":false"));
        TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"lastProgramName\":"));

        ProgramExecutorTestFlags::set(true, false);
        BufPrint runningOut;
        sse_inc_detail::emitProgramPayload(runningOut, st);
        TEST_ASSERT_NOT_NULL(strstr(runningOut.data(), "\"currentProgramName\":\""));
        TEST_ASSERT_NOT_NULL(strstr(runningOut.data(), "\"programRunning\":true"));
    }

    {
        SseStatusPort st;
        st.flash = &flashCommit;
        BufPrint out;
        sse_inc_detail::emitFlashPayload(out, st);
        TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"flashCommit\":{"));
        TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"pending\":false"));
        TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"lastOp\":\"none\""));
        TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"lastOk\":true"));

        BufPrint nullOut;
        SseStatusPort nullPort;
        sse_inc_detail::emitFlashPayload(nullOut, nullPort);
        TEST_ASSERT_EQUAL_STRING("", nullOut.data());

        BufPrint nullProgramOut;
        sse_inc_detail::emitProgramPayload(nullProgramOut, nullPort);
        TEST_ASSERT_EQUAL_STRING("", nullProgramOut.data());
    }
}

static void test_errors_clocks_snapshot_and_null_hardware() {
    {
        SseStatusPort st;
        BufPrint out;
        sse_inc_detail::emitActiveErrorsArray(out, st);
        TEST_ASSERT_EQUAL_STRING("[]", out.data());

        core.getErrorManager().set(ErrorCode::FS_UNKNOWN);
        st.errors = &core.getErrorManager();
        BufPrint withError;
        sse_inc_detail::emitActiveErrorsArray(withError, st);
        TEST_ASSERT_NOT_NULL(strstr(withError.data(), "\"code\":"));
        TEST_ASSERT_NOT_NULL(strstr(withError.data(), "\"msg\":\""));
        TEST_ASSERT_NOT_NULL(strstr(withError.data(), "\"active\":true"));
    }

    {
        SseStatusPort st;
        st.uptimeSec = 123;
        st.freeHeap = 4567;
        st.epochUtc = 1700000000;
        st.tzOffsetHours = 3;
        st.timeSynced = true;
        st.timeStale = false;
        strlcpy(st.timeSource, "cntp", sizeof(st.timeSource));
        BufPrint out;
        sse_inc_detail::emitClocksPayload(out, st);
        TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"uptime\":123"));
        TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"freeHeap\":4567"));
        TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"epoch\":1700000000"));
        TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"synced\":true"));
        TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"stale\":false"));
        TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"tzOffsetHours\":3"));
        TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"timeSource\":\"cntp\""));
    }

    {
        SseStatusPort st;
        st.modeName = "NORMAL";
        st.uptimeSec = 7;
        st.engineRunning = true;
        st.csqRssi = 12;
        st.csqBer = -1;
        st.mqttConnected = true;
        st.thermostatRuntime = true;
        BufPrint out;
        sse_inc_detail::emitSnapshotPayload(out, st);
        TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"mode\":\"NORMAL\""));
        TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"uptime\":7"));
        TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"activeErrors\":[]"));
        TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"engineRunning\":true"));
        TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"gsmState\":\"\""));
        TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"rssi\":12"));
        TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"ber\":-1"));
        TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"mqttConnected\":true"));
        TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"runtime\":{\"thermostat\":true"));
        TEST_ASSERT_NULL(strstr(out.data(), "\"relaysById\""));
        TEST_ASSERT_NULL(strstr(out.data(), "\"flashCommit\""));
    }

    {
        SseStatusPort st;
        st.engineRunning = true;
        BufPrint out;
        sse_inc_detail::emitHardwarePayload(out, st);
        TEST_ASSERT_EQUAL_STRING("{\"engineRunning\":true}", out.data());
    }
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_hardware_payload_matches_golden_json);
    RUN_TEST(test_queue_threshold_and_dedup);
    RUN_TEST(test_runtime_program_and_flash_payloads);
    RUN_TEST(test_errors_clocks_snapshot_and_null_hardware);
    return UNITY_END();
}
