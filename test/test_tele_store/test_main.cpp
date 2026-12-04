#include <unity.h>

#include <string.h>

#include "common/Constants.h"
#include "fs/FsManager.h"
#include "mqtt/TeleStore.h"

#include "LittleFS.h" // ram_fs::reset for isolated /tele between cases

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
    void clear() {
        n_ = 0;
        buf_[0] = '\0';
    }

private:
    char buf_[2048]{};
    size_t n_{0};
};

} // namespace

void setUp() {
    ram_fs::reset();
    fileSystem.begin();
}

void tearDown() {}

static void test_anchor_epoch_math() {
    TeleStore store;
    store.begin();
    TEST_ASSERT_FALSE(store.anchorValid());
    store.setAnchor(1'700'000'000u, 1000u);
    TEST_ASSERT_TRUE(store.anchorValid());
    TEST_ASSERT_EQUAL_INT32(1'700'000'005, store.epochFromUptime(6000u));
    store.invalidateUptimeHalf();
    TEST_ASSERT_FALSE(store.anchorValid());
}

static void test_ingest_coalesce_voltage() {
    TeleStore store;
    store.begin();
    store.setAnchor(1000, 0);
    TEST_ASSERT_TRUE(store.ingest(TeleKindId::Voltage, 12.50f, 100, true));
    TEST_ASSERT_FALSE(store.ingest(TeleKindId::Voltage, 12.55f, 200, true)); // < VOLTAGE_EPS within window
    TEST_ASSERT_TRUE(store.ingest(TeleKindId::Voltage, 12.70f, 1500, true));
    TEST_ASSERT_EQUAL_UINT16(2, store.ramUsed());
}

static void test_coalesce_overwrites_within_window() {
    TeleStore store;
    store.begin();
    store.setAnchor(1000, 0);
    TEST_ASSERT_TRUE(store.ingest(TeleKindId::Voltage, 12.0f, 100, false));
    TEST_ASSERT_TRUE(store.ingest(TeleKindId::Voltage, 12.5f, 300, false)); // ≥0.1 V, within 500 ms
    TEST_ASSERT_EQUAL_UINT16(1, store.ramUsed());
    TEST_ASSERT_EQUAL_INT16(1250, store.testBank(store.testActiveBank())[0].valueX100);
}

static void test_engine_no_coalesce() {
    TeleStore store;
    store.begin();
    store.setAnchor(1000, 0);
    TEST_ASSERT_TRUE(store.ingest(TeleKindId::Engine, 0.0f, 10, true));
    TEST_ASSERT_TRUE(store.ingest(TeleKindId::Engine, 1.0f, 20, true));
    TEST_ASSERT_TRUE(store.ingest(TeleKindId::Engine, 0.0f, 30, true));
    TEST_ASSERT_EQUAL_UINT16(3, store.ramUsed());
}

static void test_pack_json_uses_epoch() {
    TeleStore store;
    store.begin();
    store.setAnchor(1000, 0);
    TEST_ASSERT_TRUE(store.ingest(TeleKindId::Voltage, 12.50f, 5000, true));
    BufPrint out;
    const uint8_t n = store.encodePackJsonAfter(out, 0, Tele::PACK_EVENTS_MAX);
    TEST_ASSERT_EQUAL_UINT8(1, n);
    TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"t\":1005"));
    TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"v\":12.50"));
    store.markPackDelivered();
    TEST_ASSERT_EQUAL_UINT16(1, store.ramUsed());
    (void)store.discardThrough(1005);
    TEST_ASSERT_EQUAL_UINT16(0, store.ramUsed());
}

static void test_encode_after_filters() {
    TeleStore store;
    store.begin();
    store.setAnchor(1000, 0);
    (void)store.ingest(TeleKindId::Voltage, 11.0f, 0, false);
    (void)store.ingest(TeleKindId::Voltage, 12.0f, 2000, false);
    (void)store.ingest(TeleKindId::Voltage, 13.0f, 4000, false);

    TEST_ASSERT_TRUE(store.hasPendingAfter(1001));
    TEST_ASSERT_FALSE(store.hasPendingAfter(1015));

    BufPrint out;
    const uint8_t n = store.encodePackJsonAfter(out, 1001, Tele::PACK_EVENTS_MAX);
    TEST_ASSERT_EQUAL_UINT8(2, n);
    TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"t\":1002"));
    TEST_ASSERT_NOT_NULL(strstr(out.data(), "\"t\":1004"));
    store.abandonPack();

    TEST_ASSERT_EQUAL_UINT32(2, store.discardThrough(1002));
    TEST_ASSERT_TRUE(store.hasPendingAfter(1002));
    TEST_ASSERT_FALSE(store.hasPendingAfter(1004));
}

static void test_spill_requires_anchor() {
    TeleStore store;
    store.begin();
    for (uint16_t i = 0; i < 10; i++) {
        (void)store.ingest(TeleKindId::Voltage, 12.0f + (float)i * 0.2f, (uint32_t)i * 2000u, false);
    }
    store.tickPersist(Tele::SPILL_MIN_INTERVAL_MS + 1, false);
    TEST_ASSERT_EQUAL_UINT8(0, store.flashSegmentCount());

    store.setAnchor(2000, 0);
    store.tickPersist(Tele::SPILL_MIN_INTERVAL_MS * 2, true);
    TEST_ASSERT_TRUE(store.flashSegmentCount() >= 1 || store.ramUsed() == 0);
}

static void test_discard_through_stale_after_is_noop() {
    // Phone cursor far behind the ring must not rewrite/drop newer samples.
    TeleStore store;
    store.begin();
    store.setAnchor(1'700'000'000u, 0);
    TEST_ASSERT_TRUE(store.ingest(TeleKindId::Voltage, 12.5f, 5000u, true));
    TEST_ASSERT_TRUE(store.ingest(TeleKindId::Voltage, 12.7f, 7000u, true));
    TEST_ASSERT_EQUAL_UINT16(2, store.ramUsed());

    TEST_ASSERT_EQUAL_UINT32(0, store.discardThrough(1'700'000'000 - 2300, 1));
    TEST_ASSERT_EQUAL_UINT16(2, store.ramUsed());
    TEST_ASSERT_TRUE(store.hasPendingAfter(1'700'000'000 - 2300));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_anchor_epoch_math);
    RUN_TEST(test_ingest_coalesce_voltage);
    RUN_TEST(test_coalesce_overwrites_within_window);
    RUN_TEST(test_engine_no_coalesce);
    RUN_TEST(test_pack_json_uses_epoch);
    RUN_TEST(test_encode_after_filters);
    RUN_TEST(test_spill_requires_anchor);
    RUN_TEST(test_discard_through_stale_after_is_noop);
    return UNITY_END();
}