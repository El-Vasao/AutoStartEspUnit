#include <unity.h>

#include <string.h>

#include "HostFakes.h"
#include "LogSink.h"
#include "common/Pins.h"
#include "config/Config.h"
#include "core/Core.h"
#include "core/ErrorManager.h"
#include "io/DigitalInputs.h"
#include "io/RelayController.h"
#include "io/SensorsController.h"
#include "program/ProgramExecutor.h"

static ProgramExecutor& exec() { return core.getProgramExecutor(); }
static RelayController& relays() { return core.getRelay(); }

static CompiledStep step(ActionId action, uint8_t relayId, uint32_t ms) {
    CompiledStep s;
    s.action = action;
    s.relay_id = relayId;
    s.ms = ms;
    return s;
}

static BaseConfig s_pristine;
static bool s_havePristine = false;

void setUp() {
    if (!s_havePristine) {
        s_pristine = config.getBase();
        s_havePristine = true;
    }
    config.testBase() = s_pristine;

    test_clock::set(5000);
    test_gpio::reset();
    core.getInputs().update();
    CoreTestProbe::engineRunning = false;
    ProgramExecutorTestFlags::overrideStarter = false;
    ExecutorTestProbe::intercept = false;
    ProgramTestFeed::reset();
    core.getErrorManager().clear();
    CoreRuntimeTestProbe::reset();
    for (uint8_t i = 0; i < HardwareLimits::INPUTS; i++) core.getInputs().setRuntimeEnabled(i, true);
    core.getSensors().testSetVoltage(0.0f, false);
    core.getSensors().testSetWindowFull(false);
    relays().begin();
    relays().allOff();
    exec().setLifecycleCallback(nullptr, nullptr);
    exec().stop();
}

void tearDown() {
    config.testBase() = s_pristine;
    relays().allOff();
    ProgramTestFeed::reset();
    exec().setLifecycleCallback(nullptr, nullptr);
    exec().stop();
}

static void test_steps_run_in_order_then_finish() {
    const CompiledStep steps[] = {
        step(ActionId::RELAY_ON, 1, 0),
        step(ActionId::WAIT, 0, 1000),
        step(ActionId::RELAY_OFF, 1, 0),
    };
    ProgramTestFeed::set(steps, 3, "run");
    TEST_ASSERT_TRUE(exec().start(3));
    TEST_ASSERT_TRUE(exec().isRunning());
    TEST_ASSERT_TRUE(relays().getState(0));
    TEST_ASSERT_EQUAL_UINT8(1, exec().getCurrentStep());

    test_clock::advance(999);
    exec().update();
    TEST_ASSERT_TRUE(exec().isRunning());
    TEST_ASSERT_TRUE(relays().getState(0));

    test_clock::advance(1);
    exec().update();
    TEST_ASSERT_FALSE(exec().isRunning());
    TEST_ASSERT_FALSE(relays().getState(0));
    TEST_ASSERT_EQUAL_UINT8(3, exec().getLastProgramId());
}

static void test_stop_turns_every_relay_off() {
    const CompiledStep steps[] = {
        step(ActionId::RELAY_ON, 1, 0),
        step(ActionId::RELAY_ON, 2, 0),
        step(ActionId::WAIT, 0, 60000),
    };
    ProgramTestFeed::set(steps, 3, "hold");
    TEST_ASSERT_TRUE(exec().start(1));
    TEST_ASSERT_TRUE(relays().getState(0));
    TEST_ASSERT_TRUE(relays().getState(1));

    exec().stop();
    TEST_ASSERT_FALSE(exec().isRunning());
    TEST_ASSERT_EQUAL_UINT8(0, relays().getMask());
}

static void test_new_run_preempts_and_drops_only_starter() {
    const CompiledStep first[] = {
        step(ActionId::RELAY_ON, 1, 0),
        step(ActionId::RELAY_ON, 2, 0),
        step(ActionId::WAIT, 0, 60000),
    };
    ProgramTestFeed::set(first, 3, "first");
    TEST_ASSERT_TRUE(exec().start(1));
    TEST_ASSERT_EQUAL_INT8(2, relays().starterIndex());
    TEST_ASSERT_TRUE(relays().on(2));
    TEST_ASSERT_EQUAL_UINT8(0x07, relays().getMask());

    const CompiledStep second[] = {
        step(ActionId::RELAY_ON, 1, 0),
        step(ActionId::WAIT, 0, 60000),
    };
    ProgramTestFeed::set(second, 2, "second");
    TEST_ASSERT_TRUE(exec().start(4));
    TEST_ASSERT_TRUE(exec().isRunning());
    TEST_ASSERT_EQUAL_UINT8(4, exec().getCurrentProgramId());
    TEST_ASSERT_TRUE(relays().getState(0));
    TEST_ASSERT_TRUE(relays().getState(1));
    TEST_ASSERT_FALSE(relays().getState(2));
}

static void test_missing_program_stops_outputs() {
    const CompiledStep steps[] = {step(ActionId::RELAY_ON, 1, 0), step(ActionId::WAIT, 0, 60000)};
    ProgramTestFeed::set(steps, 2, "live");
    TEST_ASSERT_TRUE(exec().start(1));
    ProgramTestFeed::reset();
    TEST_ASSERT_FALSE(exec().start(9));
    TEST_ASSERT_FALSE(exec().isRunning());
    TEST_ASSERT_EQUAL_UINT8(0, relays().getMask());
}

static void startOne(const CompiledStep& s, uint8_t id = 1) {
    ProgramTestFeed::set(&s, 1, "one");
    TEST_ASSERT_TRUE_MESSAGE(exec().start(id), test_log::last());
}

static int g_cbCalls = 0;
static uint8_t g_cbId = 0;
static bool g_cbOk = false;

static void lifecycleCb(void*, uint8_t id, bool ok) {
    g_cbCalls++;
    g_cbId = id;
    g_cbOk = ok;
}

static void test_relay_toggle_round_trip() {
    const CompiledStep s = step(ActionId::RELAY_TOGGLE, 1, 0);
    startOne(s);
    TEST_ASSERT_TRUE(relays().getState(0));
    TEST_ASSERT_FALSE(exec().isRunning());

    startOne(s);
    TEST_ASSERT_FALSE(relays().getState(0));
}

static void test_pulse_on_off_on_phases_and_timer() {
    const CompiledStep steps[] = {
        step(ActionId::RELAY_PULSE_ON_OFF_ON, 1, 100),
        step(ActionId::WAIT, 0, 1000),
    };
    ProgramTestFeed::set(steps, 2, "pulse");
    TEST_ASSERT_TRUE(exec().start(1));
    TEST_ASSERT_TRUE(relays().getState(0));
    TEST_ASSERT_EQUAL_UINT32(100, exec().getTimerRemainingMs());

    test_clock::advance(99);
    exec().update();
    TEST_ASSERT_TRUE(relays().getState(0));
    TEST_ASSERT_EQUAL_UINT32(1, exec().getTimerRemainingMs());

    test_clock::advance(1);
    exec().update();
    TEST_ASSERT_FALSE(relays().getState(0));
    TEST_ASSERT_EQUAL_UINT32(100, exec().getTimerRemainingMs());

    test_clock::advance(100);
    exec().update();
    TEST_ASSERT_TRUE(relays().getState(0));
    TEST_ASSERT_EQUAL_UINT8(1, exec().getCurrentStep());
    TEST_ASSERT_EQUAL_UINT32(1000, exec().getTimerRemainingMs());
    exec().stop();
}

static void test_pulse_off_on_off_phases() {
    const CompiledStep steps[] = {
        step(ActionId::RELAY_PULSE_OFF_ON_OFF, 1, 100),
        step(ActionId::WAIT, 0, 1000),
    };
    relays().allOff();
    ProgramTestFeed::set(steps, 2, "pulse-off");
    TEST_ASSERT_TRUE(exec().start(1));
    TEST_ASSERT_FALSE(relays().getState(0));

    test_clock::advance(100);
    exec().update();
    TEST_ASSERT_TRUE(relays().getState(0));

    test_clock::advance(100);
    exec().update();
    TEST_ASSERT_FALSE(relays().getState(0));
    TEST_ASSERT_EQUAL_UINT8(1, exec().getCurrentStep());
    exec().stop();
}

static void test_input_and_trigger_runtime_actions() {
    CompiledStep input = step(ActionId::INPUT_DISABLE, 0, 0);
    input.input_id = 1;
    startOne(input);
    TEST_ASSERT_FALSE(core.getInputs().isRuntimeEnabled(0));
    input.action = ActionId::INPUT_ENABLE;
    startOne(input);
    TEST_ASSERT_TRUE(core.getInputs().isRuntimeEnabled(0));

    BaseConfig& base = config.testBase();
    base.input_triggers_count = 1;
    base.input_triggers[0].id = 7;
    base.temperature_triggers_count = 1;
    base.temperature_triggers[0].id = 9;

    CompiledStep s = step(ActionId::INPUT_TRIGGER_ENABLE, 0, 0);
    s.input_trigger_id = 7;
    startOne(s);
    TEST_ASSERT_TRUE(core.getTriggerRuntime(0));
    s.action = ActionId::INPUT_TRIGGER_DISABLE;
    startOne(s);
    TEST_ASSERT_FALSE(core.getTriggerRuntime(0));

    s = step(ActionId::TEMP_TRIGGER_ENABLE, 0, 0);
    s.temp_trigger_id = 9;
    startOne(s);
    TEST_ASSERT_TRUE(core.getTempTriggerRuntime(0));
    s.action = ActionId::TEMP_TRIGGER_DISABLE;
    startOne(s);
    TEST_ASSERT_FALSE(core.getTempTriggerRuntime(0));
}

static void test_battery_and_thermostat_runtime_actions() {
    BaseConfig& base = config.testBase();
    base.thermostat.sensor_id = 1;
    strcpy(base.thermostat.comparison, "above");
    base.thermostat.lower_threshold = -15.0f;
    base.thermostat.upper_threshold = 10.0f;
    base.thermostat.program_id_lower = 1;
    base.thermostat.program_id_upper = 2;
    base.battery_saver.voltage_start_threshold = 11.8f;
    base.battery_saver.voltage_abort_threshold = 10.5f;
    base.battery_saver.hysteresis = 0.5f;
    base.battery_saver.max_attempts_per_day = 3;
    base.battery_saver.program_id = 1;

    startOne(step(ActionId::BATTERY_SAVER_ON, 0, 0));
    TEST_ASSERT_TRUE(core.getBatterySaverRuntime());
    startOne(step(ActionId::BATTERY_SAVER_OFF, 0, 0));
    TEST_ASSERT_FALSE(core.getBatterySaverRuntime());

    startOne(step(ActionId::THERMOSTAT_ON, 0, 0));
    TEST_ASSERT_TRUE(core.getThermostatRuntime());
    startOne(step(ActionId::THERMOSTAT_OFF, 0, 0));
    TEST_ASSERT_FALSE(core.getThermostatRuntime());
}

static void test_wait_timer_and_finish() {
    const CompiledStep steps[] = {
        step(ActionId::WAIT, 0, 1000),
        step(ActionId::WAIT, 0, 500),
    };
    ProgramTestFeed::set(steps, 2, "wait");
    TEST_ASSERT_TRUE(exec().start(3));
    TEST_ASSERT_EQUAL_UINT32(1000, exec().getTimerRemainingMs());

    test_clock::advance(400);
    exec().update();
    TEST_ASSERT_EQUAL_UINT32(600, exec().getTimerRemainingMs());

    test_clock::advance(600);
    exec().update();
    TEST_ASSERT_EQUAL_UINT8(1, exec().getCurrentStep());
    TEST_ASSERT_EQUAL_UINT32(500, exec().getTimerRemainingMs());

    test_clock::advance(500);
    exec().update();
    TEST_ASSERT_FALSE(exec().isRunning());
    TEST_ASSERT_EQUAL_UINT32(0, exec().getTimerRemainingMs());
    TEST_ASSERT_EQUAL_UINT8(3, exec().getLastProgramId());
}

static void test_lifecycle_callback_success_and_stop() {
    g_cbCalls = 0;
    exec().setLifecycleCallback(lifecycleCb, nullptr);
    startOne(step(ActionId::WAIT, 0, 0), 5);
    exec().update();
    TEST_ASSERT_EQUAL_INT(1, g_cbCalls);
    TEST_ASSERT_EQUAL_UINT8(5, g_cbId);
    TEST_ASSERT_TRUE(g_cbOk);

    const CompiledStep stopStep = step(ActionId::WAIT, 0, 1000);
    ProgramTestFeed::set(&stopStep, 1, "stop");
    TEST_ASSERT_TRUE(exec().start(6));
    exec().stop();
    exec().update();
    TEST_ASSERT_EQUAL_INT(2, g_cbCalls);
    TEST_ASSERT_EQUAL_UINT8(6, g_cbId);
    TEST_ASSERT_FALSE(g_cbOk);
}

static void test_call_and_sms_rejected_without_phone() {
    config.testBase().gsm.owner_phone[0] = '\0';
    startOne(step(ActionId::CALL_OWNER, 0, 0));
    TEST_ASSERT_FALSE(exec().isRunning());
    TEST_ASSERT_EQUAL_UINT8(0, relays().getMask());

    CompiledStep sms = step(ActionId::SMS_OWNER, 0, 0);
    strcpy(sms.message, "hello");
    startOne(sms);
    TEST_ASSERT_FALSE(exec().isRunning());
    TEST_ASSERT_EQUAL_UINT8(0, relays().getMask());
}

static void test_engine_start_already_running_wait_and_blocked() {
    BaseConfig& base = config.testBase();
    base.vehicle.start_method = StartMethod::Timed;
    base.vehicle.starter_relay_id = 3;
    base.vehicle.starter_attempts = 1;
    base.vehicle.starter_max_time_sec = 5;
    base.vehicle.starter_crank_time_sec = 1.0f;
    base.vehicle.wait_after_start_sec = 1;
    base.vehicle.start_block_input_id = 0;

    const CompiledStep engine[] = {
        step(ActionId::ENGINE_START, 0, 0),
        step(ActionId::WAIT, 0, 1000),
    };

    CoreTestProbe::engineRunning = true;
    core.getSensors().testSetVoltage(14.0f, true);
    core.getSensors().testSetWindowFull(true);
    TEST_ASSERT_TRUE(core.isEngineRunning());
    ProgramTestFeed::set(engine, 2, "engine");
    TEST_ASSERT_TRUE_MESSAGE(exec().start(1), test_log::last());
    TEST_ASSERT_TRUE_MESSAGE(CoreTestProbe::engineRunning, test_log::last());
    TEST_ASSERT_TRUE(exec().isRunning());
    TEST_ASSERT_TRUE_MESSAGE(test_log::contains("engine running"), test_log::last());
    TEST_ASSERT_EQUAL_UINT8(1, exec().getCurrentStep());
    TEST_ASSERT_FALSE(exec().isInStarterStep());
    const int8_t starterIdx = relays().starterIndex();
    TEST_ASSERT_TRUE(starterIdx >= 0);
    TEST_ASSERT_FALSE(relays().getState((uint8_t)starterIdx));
    exec().stop();

    CoreTestProbe::engineRunning = false;
    core.getSensors().testSetVoltage(0.0f, false);
    core.getSensors().testSetWindowFull(false);
    ProgramTestFeed::set(engine, 1, "engine-wait");
    TEST_ASSERT_TRUE(exec().start(2));
    TEST_ASSERT_TRUE(exec().isRunning());
    TEST_ASSERT_EQUAL_UINT8(0, exec().getCurrentStep());
    TEST_ASSERT_TRUE(exec().isInStarterStep());
    exec().stop();

    base.vehicle.start_block_input_id = 2;
    digitalWrite(Pin::INPUT_PINS[1], HIGH);
    core.getInputs().update();
    ProgramTestFeed::set(engine, 1, "engine-blocked");
    TEST_ASSERT_TRUE(exec().start(3));
    TEST_ASSERT_FALSE(exec().isRunning());
    TEST_ASSERT_EQUAL_UINT8(0, relays().getMask());
    TEST_ASSERT_TRUE(core.getErrorManager().isActive(ErrorCode::START_BLOCKED));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_steps_run_in_order_then_finish);
    RUN_TEST(test_stop_turns_every_relay_off);
    RUN_TEST(test_new_run_preempts_and_drops_only_starter);
    RUN_TEST(test_missing_program_stops_outputs);
    RUN_TEST(test_relay_toggle_round_trip);
    RUN_TEST(test_pulse_on_off_on_phases_and_timer);
    RUN_TEST(test_pulse_off_on_off_phases);
    RUN_TEST(test_input_and_trigger_runtime_actions);
    RUN_TEST(test_battery_and_thermostat_runtime_actions);
    RUN_TEST(test_wait_timer_and_finish);
    RUN_TEST(test_lifecycle_callback_success_and_stop);
    RUN_TEST(test_call_and_sms_rejected_without_phone);
    RUN_TEST(test_engine_start_already_running_wait_and_blocked);
    return UNITY_END();
}
