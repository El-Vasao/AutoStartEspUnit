#include <unity.h>

#include <string.h>

#include "HostFakes.h"
#include "common/Constants.h"
#include "common/Pins.h"
#include "config/Config.h"
#include "core/Core.h"
#include "core/TriggerManager.h"
#include "io/DigitalInputs.h"
#include "io/SensorsController.h"
#include "program/ProgramExecutor.h"

namespace {

constexpr char kRom[] = "28:AA:BB:01:02:03:04:CC";

struct Harness {
    SensorsController sensors;
    ProgramExecutor exec;
    TriggerManager triggers;
    Harness() : triggers(config, core.getInputs(), sensors, exec) {}
};

void seedInputs() {
    BaseConfig& base = config.testBase();
    for (uint8_t i = 0; i < HardwareLimits::INPUTS; i++) {
        base.inputs[i] = InputConfig{};
        base.inputs[i].id = i + 1;
        base.inputs[i].enabled = true;
        base.inputs[i].type = InputType::DIGITAL;
        base.inputs[i].active_state = true;
    }
}

void seedOneInputTrigger(uint8_t programId, uint8_t level = 1) {
    BaseConfig& base = config.testBase();
    base.input_triggers_count = 1;
    base.input_triggers[0] = TriggerConfig{};
    base.input_triggers[0].id = 1;
    base.input_triggers[0].enabled = true;
    base.input_triggers[0].input_id = 1;
    base.input_triggers[0].trigger_level = level;
    base.input_triggers[0].program_id = programId;
    base.temperature_triggers_count = 0;
}

void seedOneTempTrigger(const char* cmp, float thr, uint8_t programId) {
    BaseConfig& base = config.testBase();
    base.input_triggers_count = 0;
    base.temperature_triggers_count = 1;
    base.temperature_triggers[0] = TempTriggerConfig{};
    base.temperature_triggers[0].id = 1;
    base.temperature_triggers[0].enabled = true;
    base.temperature_triggers[0].sensor_id = 1;
    base.temperature_triggers[0].threshold = thr;
    base.temperature_triggers[0].program_id = programId;
    strcpy(base.temperature_triggers[0].comparison, cmp);

    SensorConfig& s = base.sensors[0];
    s = SensorConfig{};
    s.id = 1;
    strcpy(s.rom, kRom);
}

void settleInput(uint8_t index, bool active) {
    digitalWrite(Pin::INPUT_PINS[index], active ? HIGH : LOW);
    core.getInputs().update();
    test_clock::advance(Timing::DEBOUNCE_DELAY_MS);
    core.getInputs().update();
}

void poll(Harness& h) {
    test_clock::advance(Timing::TRIGGER_CHECK_INTERVAL_MS);
    h.triggers.update();
}

} // namespace

void setUp() {
    test_clock::set(1000000);
    test_gpio::reset();
    seedInputs();
    config.testBase().input_triggers_count = 0;
    config.testBase().temperature_triggers_count = 0;
    core.getInputs().begin();
    for (uint8_t i = 0; i < HardwareLimits::INPUTS; i++) {
        settleInput(i, false);
        core.getInputs().setRuntimeEnabled(i, true);
    }
    ExecutorTestProbe::reset();
    ExecutorTestProbe::intercept = true;
    ProgramExecutorTestFlags::set(false, false);
}

void tearDown() {}

static void test_input_edge_fires_once_and_program_zero_skips() {
    seedOneInputTrigger(5);
    Harness h;
    h.triggers.begin();
    poll(h);
    TEST_ASSERT_EQUAL_INT(0, ExecutorTestProbe::starts);

    settleInput(0, true);
    poll(h);
    TEST_ASSERT_EQUAL_INT(1, ExecutorTestProbe::starts);
    TEST_ASSERT_EQUAL_UINT8(5, ExecutorTestProbe::lastStartId);

    poll(h);
    TEST_ASSERT_EQUAL_INT(1, ExecutorTestProbe::starts);

    settleInput(0, false);
    poll(h);
    settleInput(0, true);
    poll(h);
    TEST_ASSERT_EQUAL_INT(2, ExecutorTestProbe::starts);

    seedOneInputTrigger(0);
    Harness zero;
    settleInput(0, false);
    zero.triggers.begin();
    settleInput(0, true);
    poll(zero);
    TEST_ASSERT_EQUAL_INT(2, ExecutorTestProbe::starts); // без нового start
}

static void test_boot_seed_suppresses_already_active_input() {
    seedOneInputTrigger(3);
    settleInput(0, true);
    // begin() читает текущий уровень и взводит защёлку без пуска.
    core.getInputs().begin();
    Harness h;
    h.triggers.begin();
    poll(h);
    TEST_ASSERT_EQUAL_INT(0, ExecutorTestProbe::starts);

    settleInput(0, false);
    poll(h);
    settleInput(0, true);
    poll(h);
    TEST_ASSERT_EQUAL_INT(1, ExecutorTestProbe::starts);
    TEST_ASSERT_EQUAL_UINT8(3, ExecutorTestProbe::lastStartId);
}

static void test_enable_while_active_seeds_without_fire() {
    seedOneInputTrigger(4);
    Harness h;
    h.triggers.begin();
    h.triggers.setInputTriggerEnabled(0, false);
    settleInput(0, true);
    poll(h);
    TEST_ASSERT_EQUAL_INT(0, ExecutorTestProbe::starts);

    h.triggers.setInputTriggerEnabled(0, true);
    poll(h);
    TEST_ASSERT_EQUAL_INT(0, ExecutorTestProbe::starts);

    settleInput(0, false);
    poll(h);
    settleInput(0, true);
    poll(h);
    TEST_ASSERT_EQUAL_INT(1, ExecutorTestProbe::starts);
}

static void test_temp_above_below_and_invalid_compare() {
    seedOneTempTrigger("above", 80.0f, 11);
    Harness above;
    above.sensors.testBindRom(0, kRom);
    above.sensors.testSetTemperature(0, 70.0f, true);
    above.triggers.begin();
    poll(above);
    TEST_ASSERT_EQUAL_INT(0, ExecutorTestProbe::starts);
    above.sensors.testSetTemperature(0, 80.5f, true);
    poll(above);
    TEST_ASSERT_EQUAL_INT(1, ExecutorTestProbe::starts);
    TEST_ASSERT_EQUAL_UINT8(11, ExecutorTestProbe::lastStartId);

    seedOneTempTrigger("below", -10.0f, 12);
    Harness below;
    below.sensors.testBindRom(0, kRom);
    below.sensors.testSetTemperature(0, 0.0f, true);
    below.triggers.begin();
    below.sensors.testSetTemperature(0, -10.1f, true);
    poll(below);
    TEST_ASSERT_EQUAL_INT(2, ExecutorTestProbe::starts);
    TEST_ASSERT_EQUAL_UINT8(12, ExecutorTestProbe::lastStartId);

    seedOneTempTrigger("Above", 0.0f, 13); // BEHAVIOR: любая другая строка — никогда
    Harness bad;
    bad.sensors.testBindRom(0, kRom);
    bad.sensors.testSetTemperature(0, 50.0f, true);
    bad.triggers.begin();
    poll(bad);
    TEST_ASSERT_EQUAL_INT(2, ExecutorTestProbe::starts);
}

static void test_invalid_temp_reading_does_not_release() {
    seedOneTempTrigger("above", 10.0f, 15);
    Harness h;
    h.sensors.testBindRom(0, kRom);
    h.sensors.testSetTemperature(0, 0.0f, true);
    h.triggers.begin();
    h.sensors.testSetTemperature(0, 10.5f, true);
    poll(h);
    TEST_ASSERT_EQUAL_INT(1, ExecutorTestProbe::starts);

    h.sensors.testSetTemperature(0, 0.0f, false);
    poll(h);
    h.sensors.testSetTemperature(0, 11.0f, true);
    poll(h);
    TEST_ASSERT_EQUAL_INT(1, ExecutorTestProbe::starts);
}

static void test_disabled_runtime_input_resets_latch() {
    seedOneInputTrigger(6);
    Harness h;
    h.triggers.begin();
    settleInput(0, true);
    poll(h);
    TEST_ASSERT_EQUAL_INT(1, ExecutorTestProbe::starts);

    core.getInputs().setRuntimeEnabled(0, false);
    poll(h);
    // DigitalInputs при выкл. форсит неактивный уровень; при вкл. не семплирует пин —
    // физический HIGH после debounce снова даёт фронт (защёлка уже сброшена).
    core.getInputs().setRuntimeEnabled(0, true);
    settleInput(0, true);
    poll(h);
    TEST_ASSERT_EQUAL_INT(2, ExecutorTestProbe::starts);
}

static void test_failed_start_keeps_input_latch() {
    ExecutorTestProbe::startOk = false;
    seedOneInputTrigger(9);
    Harness h;
    h.triggers.begin();
    settleInput(0, true);
    poll(h);
    TEST_ASSERT_EQUAL_INT(1, ExecutorTestProbe::starts);
    poll(h);
    TEST_ASSERT_EQUAL_INT(1, ExecutorTestProbe::starts);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_input_edge_fires_once_and_program_zero_skips);
    RUN_TEST(test_boot_seed_suppresses_already_active_input);
    RUN_TEST(test_enable_while_active_seeds_without_fire);
    RUN_TEST(test_temp_above_below_and_invalid_compare);
    RUN_TEST(test_invalid_temp_reading_does_not_release);
    RUN_TEST(test_disabled_runtime_input_resets_latch);
    RUN_TEST(test_failed_start_keeps_input_latch);
    return UNITY_END();
}
