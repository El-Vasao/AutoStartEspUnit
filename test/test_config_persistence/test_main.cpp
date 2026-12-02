#include <unity.h>

#include <cstring>
#include <string>

#include "LogSink.h"
#include "common/Constants.h"
#include "common/ErrorCodes.h"
#include "config/Config.h"
#include "config/ConfigTypes.h"
#include "config/DefaultConfig.h"
#include "fs/FsManager.h"
#include "io/SensorsController.h"

namespace {

void resetFs() {
    ram_fs::reset();
    if (fileSystem.isInitialized()) fileSystem.end();
    TEST_ASSERT_TRUE(fileSystem.begin());
    test_log::clear();
}

std::string factoryJson() {
    // На native PROGMEM — обычная строка.
    return std::string(DEFAULT_CONFIG_JSON);
}

} // namespace

void setUp() {
    resetFs();
    config.testBase() = BaseConfig{};
    // loaded/configCRC через публичный API после load/reset.
}

void tearDown() {}

static void test_missing_config_writes_factory_and_recommends_reboot() {
    TEST_ASSERT_FALSE(ram_fs::exists("/config.json"));
    const ConfigLoadOutcome out = config.loadWithOutcome();
    TEST_ASSERT_EQUAL_UINT8((uint8_t)ConfigLoadOutcome::OkAfterFactoryDefaultsWrittenRebootRecommended,
                            (uint8_t)out);
    TEST_ASSERT_TRUE(ram_fs::exists("/config.json"));
    TEST_ASSERT_TRUE(config.isLoaded());
    TEST_ASSERT_TRUE(config.getBase().setup_required);
    // Utils + stub MAC → AutoStart-112233
    TEST_ASSERT_EQUAL_STRING("AutoStart-112233", config.getBase().wifi.ssid);
    TEST_ASSERT_TRUE(test_log::contains("defaults written"));
}

static void test_good_file_loads_ok_from_file() {
    TEST_ASSERT_EQUAL_UINT8(
        (uint8_t)ConfigLoadOutcome::OkAfterFactoryDefaultsWrittenRebootRecommended,
        (uint8_t)config.loadWithOutcome());
    const uint16_t crc = config.getCRC();
    const char* ssid = config.getBase().wifi.ssid;

    const ConfigLoadOutcome again = config.loadWithOutcome();
    TEST_ASSERT_EQUAL_UINT8((uint8_t)ConfigLoadOutcome::OkFromFile, (uint8_t)again);
    TEST_ASSERT_EQUAL_UINT16(crc, config.getCRC());
    TEST_ASSERT_EQUAL_STRING(ssid, config.getBase().wifi.ssid);
}

static void test_hard_parse_failure_rewrites_factory() {
    ram_fs::put("/config.json", "{not-json");
    const ConfigLoadOutcome out = config.loadWithOutcome();
    TEST_ASSERT_EQUAL_UINT8((uint8_t)ConfigLoadOutcome::OkAfterFactoryDefaultsWrittenRebootRecommended,
                            (uint8_t)out);
    TEST_ASSERT_EQUAL((int)ErrorCode::NONE, (int)config.lastLoadError());
    TEST_ASSERT_TRUE(config.isLoaded());
    TEST_ASSERT_TRUE(test_log::contains("JSON parse error") || test_log::contains("config load failed"));
    // Lenient обрыв (без syntax error) файл не переписывает — CONVENTIONS.
    resetFs();
    std::string trunc = factoryJson();
    trunc.resize(trunc.size() / 2);
    ram_fs::put("/config.json", trunc.c_str());
    TEST_ASSERT_EQUAL_UINT8((uint8_t)ConfigLoadOutcome::OkFromFile, (uint8_t)config.loadWithOutcome());
    TEST_ASSERT_TRUE(config.isLoaded());
}

static void test_lenient_load_keeps_bad_start_block() {
    // docs/modules/config.md: плохой start_block при загрузке не очищается.
    // IN2 остаётся, но тип входа — импульсный → checkBlockInput fails, id не сбрасывается.
    std::string body = factoryJson();
    const size_t in2 = body.find("\"name\": \"Gear neutral SW\"");
    TEST_ASSERT_TRUE(in2 != std::string::npos);
    const size_t typePos = body.rfind("\"type\": 0", in2);
    TEST_ASSERT_TRUE(typePos != std::string::npos);
    body.replace(typePos, strlen("\"type\": 0"), "\"type\": 1");
    ram_fs::put("/config.json", body.c_str());

    TEST_ASSERT_EQUAL_UINT8((uint8_t)ConfigLoadOutcome::OkFromFile, (uint8_t)config.loadWithOutcome());
    TEST_ASSERT_EQUAL_UINT8(2, config.getBase().vehicle.start_block_input_id);
    TEST_ASSERT_EQUAL((int)InputType::PULSE_COUNTER, (int)config.getBase().inputs[1].type);
    TEST_ASSERT_TRUE(test_log::contains("engine start stays blocked") ||
                     test_log::contains("start block input must be digital"));
}

static void test_save_round_trip_preserves_fields() {
    TEST_ASSERT_EQUAL_UINT8(
        (uint8_t)ConfigLoadOutcome::OkAfterFactoryDefaultsWrittenRebootRecommended,
        (uint8_t)config.loadWithOutcome());
    config.testBase().mqtt.publish_interval_sec = 120;
    strcpy(config.testBase().mqtt.broker, "broker.example");
    TEST_ASSERT_TRUE(config.save());

    config.testBase() = BaseConfig{};
    TEST_ASSERT_EQUAL_UINT8((uint8_t)ConfigLoadOutcome::OkFromFile, (uint8_t)config.loadWithOutcome());
    TEST_ASSERT_EQUAL_UINT16(120, config.getBase().mqtt.publish_interval_sec);
    TEST_ASSERT_EQUAL_STRING("broker.example", config.getBase().mqtt.broker);
}

static void test_set_tz_offset_rejects_range_and_persists() {
    TEST_ASSERT_EQUAL_UINT8(
        (uint8_t)ConfigLoadOutcome::OkAfterFactoryDefaultsWrittenRebootRecommended,
        (uint8_t)config.loadWithOutcome());
    TEST_ASSERT_FALSE(config.setTzOffsetHours(20));
    TEST_ASSERT_EQUAL_INT8(3, config.getBase().time.tz_offset_hours);

    TEST_ASSERT_TRUE(config.setTzOffsetHours(-5));
    TEST_ASSERT_EQUAL_INT8(-5, config.getBase().time.tz_offset_hours);
    TEST_ASSERT_EQUAL_UINT8((uint8_t)ConfigLoadOutcome::OkFromFile, (uint8_t)config.loadWithOutcome());
    TEST_ASSERT_EQUAL_INT8(-5, config.getBase().time.tz_offset_hours);
}

static void test_posted_apply_accepts_full_factory_rejects_truncated() {
    SensorsController sensors;
    const std::string factory = factoryJson();
    ram_fs::put("/cfg.post.tmp", factory.c_str());
    TEST_ASSERT_TRUE(config.applyPostedConfigJsonFile("/cfg.post.tmp", sensors));
    TEST_ASSERT_FALSE(ram_fs::exists("/cfg.post.tmp"));
    TEST_ASSERT_TRUE(ram_fs::exists("/config.json"));
    TEST_ASSERT_TRUE(config.isLoaded());
    TEST_ASSERT_TRUE(config.getBase().setup_required);

    ram_fs::put("/cfg.bad.tmp", "{\"wifi\":{\"ssid\":\"x\",\"password\":\"12345678\"}}");
    TEST_ASSERT_FALSE(config.applyPostedConfigJsonFile("/cfg.bad.tmp", sensors));
    TEST_ASSERT_TRUE(test_log::contains("missing required sections") ||
                     test_log::contains("received config rejected"));

    ram_fs::put("/cfg.trunc.tmp", "{\"wifi\":");
    TEST_ASSERT_FALSE(config.applyPostedConfigJsonFile("/cfg.trunc.tmp", sensors));
}

static void test_posted_apply_rejects_enabled_thermostat_without_ready() {
    SensorsController sensors;
    std::string body = factoryJson();
    // enabled=true при sensor_id=T1 и program ids — ready=true на заводе.
    // Ломаем ready: sensor_id пустой.
    const char* needle = "\"sensor_id\": \"T1\"";
    size_t pos = body.find(needle);
    TEST_ASSERT_TRUE(pos != std::string::npos);
    // Первое вхождение — thermostat.
    body.replace(pos, strlen(needle), "\"sensor_id\": \"\"");
    pos = body.find("\"enabled\": false", body.find("\"thermostat\""));
    TEST_ASSERT_TRUE(pos != std::string::npos);
    body.replace(pos, strlen("\"enabled\": false"), "\"enabled\": true");

    ram_fs::put("/cfg.ts.tmp", body.c_str());
    TEST_ASSERT_FALSE(config.applyPostedConfigJsonFile("/cfg.ts.tmp", sensors));
    TEST_ASSERT_TRUE(test_log::contains("failed cross-check") || test_log::contains("rejected"));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_missing_config_writes_factory_and_recommends_reboot);
    RUN_TEST(test_good_file_loads_ok_from_file);
    RUN_TEST(test_hard_parse_failure_rewrites_factory);
    RUN_TEST(test_lenient_load_keeps_bad_start_block);
    RUN_TEST(test_save_round_trip_preserves_fields);
    RUN_TEST(test_set_tz_offset_rejects_range_and_persists);
    RUN_TEST(test_posted_apply_accepts_full_factory_rejects_truncated);
    RUN_TEST(test_posted_apply_rejects_enabled_thermostat_without_ready);
    return UNITY_END();
}
