#include <unity.h>

#include <string.h>

#include "HostFakes.h"
#include "common/Constants.h"
#include "config/Config.h"
#include "core/ThermostatManager.h"
#include "io/SensorsController.h"
#include "program/ProgramExecutor.h"

namespace {

constexpr char kRom[] = "28:FF:4A:01:02:03:04:B7";

struct Harness {
    SensorsController sensors;
    ProgramExecutor exec;
    ThermostatManager thermo;
    Harness() : thermo(config, sensors, exec) {}
};

void seedReadyThermostat(bool enabled) {
    ThermostatConfig& ts = config.testBase().thermostat;
    ts = ThermostatConfig{};
    ts.enabled = enabled;
    ts.sensor_id = 1;
    ts.lower_threshold = -15.0f;
    ts.upper_threshold = 10.0f;
    ts.program_id_lower = 7;
    ts.program_id_upper = 8;
    strcpy(ts.comparison, "above"); // хранится, менеджером не читается

    SensorConfig& s = config.testBase().sensors[0];
    s = SensorConfig{};
    s.id = 1;
    strcpy(s.rom, kRom);
    strcpy(s.name, "Cabin");
}

void bindValidTemp(Harness& h, float celsius) {
    h.sensors.testBindRom(0, kRom);
    h.sensors.testSetTemperature(0, celsius, true);
}

void tick(Harness& h) { h.thermo.update(); }

} // namespace

void setUp() {
    test_clock::set(1000000);
    seedReadyThermostat(true);
    ExecutorTestProbe::reset();
    ExecutorTestProbe::intercept = true;
    ProgramExecutorTestFlags::set(false, false);
}

void tearDown() {}

static void test_begin_runtime_requires_enabled_and_ready() {
    seedReadyThermostat(false);
    Harness off;
    off.thermo.begin();
    TEST_ASSERT_FALSE(off.thermo.isEnabled());

    seedReadyThermostat(true);
    config.testBase().thermostat.sensor_id = 0; // !ready
    Harness incomplete;
    incomplete.thermo.begin();
    TEST_ASSERT_FALSE(incomplete.thermo.isEnabled());

    seedReadyThermostat(true);
    Harness ok;
    ok.thermo.begin();
    TEST_ASSERT_TRUE(ok.thermo.isEnabled());
}

static void test_lower_and_upper_fire_once_with_hysteresis() {
    Harness h;
    bindValidTemp(h, 0.0f); // между порогами
    h.thermo.begin();
    tick(h);
    TEST_ASSERT_EQUAL_INT(0, ExecutorTestProbe::starts);

    h.sensors.testSetTemperature(0, -15.1f, true);
    tick(h);
    TEST_ASSERT_EQUAL_INT(1, ExecutorTestProbe::starts);
    TEST_ASSERT_EQUAL_UINT8(7, ExecutorTestProbe::lastStartId);

    h.sensors.testSetTemperature(0, -14.8f, true);
    tick(h);
    TEST_ASSERT_EQUAL_INT(1, ExecutorTestProbe::starts);

    // Отпуск: выше lower + 0.5 °C, затем снова ниже.
    h.sensors.testSetTemperature(0, -14.4f, true);
    tick(h);
    h.sensors.testSetTemperature(0, -15.2f, true);
    tick(h);
    TEST_ASSERT_EQUAL_INT(2, ExecutorTestProbe::starts);
    TEST_ASSERT_EQUAL_UINT8(7, ExecutorTestProbe::lastStartId);

    h.sensors.testSetTemperature(0, 10.1f, true);
    tick(h);
    TEST_ASSERT_EQUAL_INT(3, ExecutorTestProbe::starts);
    TEST_ASSERT_EQUAL_UINT8(8, ExecutorTestProbe::lastStartId);
}

static void test_boot_seed_suppresses_immediate_fire() {
    Harness h;
    bindValidTemp(h, -20.0f);
    h.thermo.begin();
    tick(h);
    TEST_ASSERT_EQUAL_INT(0, ExecutorTestProbe::starts);

    h.sensors.testSetTemperature(0, -14.4f, true);
    tick(h);
    h.sensors.testSetTemperature(0, -15.2f, true);
    tick(h);
    TEST_ASSERT_EQUAL_INT(1, ExecutorTestProbe::starts);
    TEST_ASSERT_EQUAL_UINT8(7, ExecutorTestProbe::lastStartId);
}

static void test_invalid_reading_does_not_release_latch() {
    Harness h;
    bindValidTemp(h, 0.0f);
    h.thermo.begin();
    h.sensors.testSetTemperature(0, -15.1f, true);
    tick(h);
    TEST_ASSERT_EQUAL_INT(1, ExecutorTestProbe::starts);

    h.sensors.testSetTemperature(0, 0.0f, false);
    tick(h);
    TEST_ASSERT_EQUAL_INT(1, ExecutorTestProbe::starts);

    // После «битого» замера валидное значение всё ещё ниже порога — без отпускания гистерезиса.
    h.sensors.testSetTemperature(0, -15.3f, true);
    tick(h);
    TEST_ASSERT_EQUAL_INT(1, ExecutorTestProbe::starts);
}

static void test_zero_program_ids_skip_start() {
    config.testBase().thermostat.program_id_lower = 0;
    config.testBase().thermostat.program_id_upper = 0;
    // ready требует хотя бы один program_id ≠ 0 — принудительно runtime через setEnabled.
    Harness h;
    bindValidTemp(h, 0.0f);
    h.thermo.begin();
    TEST_ASSERT_FALSE(h.thermo.isEnabled());
    h.thermo.setEnabled(true);
    // ready=false → update no-op даже с runtime on.
    h.sensors.testSetTemperature(0, -20.0f, true);
    tick(h);
    TEST_ASSERT_EQUAL_INT(0, ExecutorTestProbe::starts);

    seedReadyThermostat(true);
    config.testBase().thermostat.program_id_lower = 0;
    config.testBase().thermostat.program_id_upper = 9;
    Harness upperOnly;
    bindValidTemp(upperOnly, 0.0f);
    upperOnly.thermo.begin();
    upperOnly.sensors.testSetTemperature(0, -20.0f, true);
    tick(upperOnly);
    TEST_ASSERT_EQUAL_INT(0, ExecutorTestProbe::starts);
    upperOnly.sensors.testSetTemperature(0, 11.0f, true);
    tick(upperOnly);
    TEST_ASSERT_EQUAL_INT(1, ExecutorTestProbe::starts);
    TEST_ASSERT_EQUAL_UINT8(9, ExecutorTestProbe::lastStartId);
}

static void test_runtime_off_or_not_ready_resets_latches() {
    Harness h;
    bindValidTemp(h, 0.0f);
    h.thermo.begin();
    h.sensors.testSetTemperature(0, -15.1f, true);
    tick(h);
    TEST_ASSERT_EQUAL_INT(1, ExecutorTestProbe::starts);

    h.thermo.setEnabled(false);
    tick(h);
    h.thermo.setEnabled(true);
    // После reset защёлки повторный cold reading снова фронт.
    h.sensors.testSetTemperature(0, -15.2f, true);
    tick(h);
    TEST_ASSERT_EQUAL_INT(2, ExecutorTestProbe::starts);
}

static void test_failed_start_keeps_latch() {
    ExecutorTestProbe::startOk = false;
    Harness h;
    bindValidTemp(h, 0.0f);
    h.thermo.begin();
    h.sensors.testSetTemperature(0, -15.1f, true);
    tick(h);
    TEST_ASSERT_EQUAL_INT(1, ExecutorTestProbe::starts);
    tick(h);
    TEST_ASSERT_EQUAL_INT(1, ExecutorTestProbe::starts);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_begin_runtime_requires_enabled_and_ready);
    RUN_TEST(test_lower_and_upper_fire_once_with_hysteresis);
    RUN_TEST(test_boot_seed_suppresses_immediate_fire);
    RUN_TEST(test_invalid_reading_does_not_release_latch);
    RUN_TEST(test_zero_program_ids_skip_start);
    RUN_TEST(test_runtime_off_or_not_ready_resets_latches);
    RUN_TEST(test_failed_start_keeps_latch);
    return UNITY_END();
}
