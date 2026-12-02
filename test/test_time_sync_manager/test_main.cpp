#include <unity.h>

#include <string.h>
#include <time.h>

#include "Arduino.h"
#include "HostFakes.h"
#include "LogSink.h"
#include "common/Constants.h"
#include "common/ErrorCodes.h"
#include "config/Config.h"
#include "core/Core.h"
#include "core/ErrorManager.h"
#include "core/TimeSyncManager.h"
#include "gsm/GsmController.h"

struct GsmFsmTestAccess {
    static void setState(GsmController& gsm, GsmState state) {
        gsm._state = state;
        gsm._stateStartTime = millis();
    }
    static void timeFailStep(GsmController& gsm, const char* why) { gsm.timeFailStep_(why); }
};

void setUp() {
    test_clock::set(1'000'000);
    test_log::clear();
    core.getErrorManager().clear();
    TimeTestProbe::reset();
    config.testBase().time = TimeConfig{};
    config.testBase().time.tz_offset_hours = 3;
    config.testBase().time.sync_interval_hours = 24;
}

void tearDown() {}

static void test_apply_epoch_rejects_insane_and_accepts_sane() {
    GsmController gsm;
    TimeSyncManager ts(config, gsm);
    ts.begin();
    TEST_ASSERT_FALSE(ts.isBootTimeSettled());

    ts.applyEpochUtc(TimeSync::MIN_SANE_EPOCH_UTC - 1, "override");
    TEST_ASSERT_FALSE(ts.isBootTimeSettled());

    ts.applyEpochUtc(TimeSync::MIN_SANE_EPOCH_UTC + 100, "override");
    TEST_ASSERT_TRUE(ts.isSynced());
    TEST_ASSERT_EQUAL_STRING("override", ts.lastSource());
    TEST_ASSERT_TRUE(ts.isBootTimeSettled());
    TEST_ASSERT_FALSE(ts.isStale());
    TEST_ASSERT_EQUAL_INT16(3, ts.tzOffsetHours());
}

static void test_apply_clears_time_sync_errors() {
    GsmController gsm;
    TimeSyncManager ts(config, gsm);
    core.getErrorManager().set(ErrorCode::TIME_CCLK_FAIL);
    ts.applyEpochUtc(1'750'000'000L, "mqtt");
    TEST_ASSERT_EQUAL_STRING("mqtt", ts.lastSource());
    TEST_ASSERT_FALSE(core.getErrorManager().isActive(ErrorCode::TIME_CCLK_FAIL));
}

static void test_rtc_restore_on_begin() {
    GsmController gsm;
    {
        TimeSyncManager ts(config, gsm);
        ts.begin();
        ts.applyEpochUtc(1'750'000'000L, "override");
        TEST_ASSERT_TRUE(ts.isSynced());
    }
    TimeSyncManager again(config, gsm);
    again.begin();
    TEST_ASSERT_TRUE(again.isSynced());
    TEST_ASSERT_EQUAL_STRING("rtc", again.lastSource());
}

static void test_fail_mask_sets_error_and_settles_boot() {
    GsmController gsm;
    GsmFsmTestAccess::setState(gsm, GsmState::READY);
    TimeSyncManager ts(config, gsm);
    ts.begin();
    TEST_ASSERT_TRUE(gsm.requestTimeSync("", 0));
    GsmFsmTestAccess::timeFailStep(gsm, "cclk");
    ts.update();
    TEST_ASSERT_TRUE(ts.isBootTimeSettled());
    TEST_ASSERT_TRUE(core.getErrorManager().isActive(ErrorCode::TIME_CCLK_FAIL));
}

static void test_heavy_fail_then_retry_not_immediate() {
    GsmController gsm;
    GsmFsmTestAccess::setState(gsm, GsmState::READY);
    TimeSyncManager ts(config, gsm);
    ts.begin();
    ts.update();
    if (!gsm.timeSyncBusy()) {
        TEST_ASSERT_TRUE(gsm.requestTimeSync("", 0));
    }
    TEST_ASSERT_TRUE(gsm.timeSyncBusy());

    GsmFsmTestAccess::timeFailStep(gsm, "cclk");
    ts.update();
    TEST_ASSERT_TRUE(core.getErrorManager().isActive(ErrorCode::TIME_CCLK_FAIL));
    TEST_ASSERT_FALSE(gsm.timeSyncBusy());
    ts.update();
    TEST_ASSERT_FALSE(gsm.timeSyncBusy());
}

static void test_yield_notify_without_phase_is_noop() {
    GsmController gsm;
    TimeSyncManager ts(config, gsm);
    ts.begin();
    TEST_ASSERT_FALSE(ts.needsMqttDrainForSync());
    TEST_ASSERT_FALSE(ts.isSyncYieldEpochBusy());
    ts.notifyMqttDrainedForSync();
    TEST_ASSERT_FALSE(ts.needsMqttDrainForSync());
}

static void test_local_broken_down_probe_and_real() {
    GsmController gsm;
    TimeSyncManager ts(config, gsm);
    ts.applyEpochUtc(1'750'000'000L, "override");

    TimeTestProbe::useProbe = true;
    TimeTestProbe::local.tm_yday = 42;
    struct tm out {};
    TEST_ASSERT_TRUE(ts.localBrokenDown(out));
    TEST_ASSERT_EQUAL_INT(42, out.tm_yday);

    TimeTestProbe::useProbe = false;
    TEST_ASSERT_TRUE(ts.localBrokenDown(out));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_apply_epoch_rejects_insane_and_accepts_sane);
    RUN_TEST(test_apply_clears_time_sync_errors);
    RUN_TEST(test_rtc_restore_on_begin);
    RUN_TEST(test_fail_mask_sets_error_and_settles_boot);
    RUN_TEST(test_heavy_fail_then_retry_not_immediate);
    RUN_TEST(test_yield_notify_without_phase_is_noop);
    RUN_TEST(test_local_broken_down_probe_and_real);
    return UNITY_END();
}
