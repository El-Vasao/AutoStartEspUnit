#include <unity.h>

#include <math.h>

#include "Arduino.h"
#include "HostFakes.h"
#include "common/Constants.h"
#include "common/ErrorCodes.h"
#include "config/Config.h"
#include "core/Core.h"
#include "core/ErrorManager.h"
#include "io/SensorsController.h"

namespace {

uint16_t rawForVolts(float volts) {
    const float coeff = config.getBase().vehicle.adc_voltage_coeff;
    TEST_ASSERT_TRUE(coeff > 0.0f);
    return static_cast<uint16_t>(volts / coeff + 0.5f);
}

void feedTicks(SensorsController& s, uint16_t raw, int ticks) {
    test_adc::set(raw);
    for (int i = 0; i < ticks; i++) {
        test_clock::advance(Timing::VOLTAGE_READ_INTERVAL_MS);
        s.update();
    }
}

void settleAt(SensorsController& s, float volts) {
    // Полное окно медианы + запас, чтобы evidence/filt стабилизировались.
    feedTicks(s, rawForVolts(volts), Adc::SAMPLES + 8);
    TEST_ASSERT_TRUE(s.isVoltageValid());
    TEST_ASSERT_TRUE(s.isVoltageWindowFull());
}

} // namespace

void setUp() {
    test_clock::set(1000000);
    test_adc::reset();
    SensorsTestProbe::windowResets = 0;
    config.testBase().vehicle.adc_voltage_coeff = Adc::DEFAULT_COEFF;
    core.getErrorManager().clear();
}

void tearDown() {}

static void test_deadband_holds_quiet_noise() {
    // docs/modules/io.md: |evidence − выход| < 0,10 В → не двигаем.
    SensorsController s;
    settleAt(s, 12.0f);
    const float baseline = s.getVoltage();

    feedTicks(s, rawForVolts(12.05f), 6);
    TEST_ASSERT_FLOAT_WITHIN(0.02f, baseline, s.getVoltage());
}

static void test_fast_track_jump_commits_then_slews() {
    // io.md: медиана 5 тиков → EMA → |Δ|≥0,5 В commit за 1 тик → slew.
    SensorsController s;
    settleAt(s, 12.0f);
    const float baseline = s.getVoltage();

    // 3 из 5 в окне — новая медиана (~13.2 В); дальше EMA/fast-track.
    feedTicks(s, rawForVolts(13.2f), 3);
    TEST_ASSERT_TRUE(s.getVoltage() > baseline + 0.2f);
    TEST_ASSERT_TRUE(s.getVoltage() < 13.2f);

    feedTicks(s, rawForVolts(13.2f), 40);
    TEST_ASSERT_FLOAT_WITHIN(0.15f, 13.2f, s.getVoltage());
}

static void test_commit_step_needs_two_ticks() {
    // Ступенька ≥ 0,1 В: после смены медианы — 2 тика |Δ|≥COMMIT → slew.
    SensorsController s;
    settleAt(s, 12.0f);
    const float baseline = s.getVoltage();

    // Пока медиана ещё ~12 В (1–2 новых отсчёта) — выход почти стоит.
    feedTicks(s, rawForVolts(12.30f), 2);
    TEST_ASSERT_FLOAT_WITHIN(0.08f, baseline, s.getVoltage());

    // Медиана уезжает; COMMIT_TICKS=2 на evidence относительно filt.
    feedTicks(s, rawForVolts(12.30f), 4);
    TEST_ASSERT_TRUE(s.getVoltage() > baseline + 0.05f);
}

static void test_reset_voltage_window_keeps_filtered_level() {
    // resetVoltageWindow сбрасывает только кольцо доверия, не filt.
    SensorsController s;
    settleAt(s, 12.4f);
    const float before = s.getVoltage();
    const int resets = SensorsTestProbe::windowResets;

    s.resetVoltageWindow();
    TEST_ASSERT_EQUAL_INT(resets + 1, SensorsTestProbe::windowResets);
    TEST_ASSERT_FALSE(s.isVoltageWindowFull());
    TEST_ASSERT_FLOAT_WITHIN(0.02f, before, s.getVoltage());

    feedTicks(s, rawForVolts(12.4f), Adc::SAMPLES);
    TEST_ASSERT_TRUE(s.isVoltageWindowFull());
    TEST_ASSERT_FLOAT_WITHIN(0.05f, before, s.getVoltage());
}

static void test_adc_saturation_sets_sticky_error() {
    SensorsController s;
    settleAt(s, 12.0f);
    TEST_ASSERT_FALSE(core.getErrorManager().isActive(ErrorCode::ADC_READ_FAIL));

    feedTicks(s, Adc::MAX_RAW, Sensors::ADC_SAT_FAIL_STREAK);
    TEST_ASSERT_TRUE(core.getErrorManager().isActive(ErrorCode::ADC_READ_FAIL));

    feedTicks(s, rawForVolts(12.0f), Sensors::ADC_SAT_FAIL_STREAK);
    TEST_ASSERT_FALSE(core.getErrorManager().isActive(ErrorCode::ADC_READ_FAIL));
}

static void test_rail_zero_marks_invalid_after_window() {
    SensorsController s;
    settleAt(s, 12.0f);
    feedTicks(s, 0, Adc::SAMPLES + 2);
    // med==0 → rail: valid=false, filt сохраняется для следующего живого окна.
    TEST_ASSERT_FALSE(s.isVoltageValid());
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_deadband_holds_quiet_noise);
    RUN_TEST(test_fast_track_jump_commits_then_slews);
    RUN_TEST(test_commit_step_needs_two_ticks);
    RUN_TEST(test_reset_voltage_window_keeps_filtered_level);
    RUN_TEST(test_adc_saturation_sets_sticky_error);
    RUN_TEST(test_rail_zero_marks_invalid_after_window);
    return UNITY_END();
}
