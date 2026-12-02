#include <unity.h>

#include "Client.h"
#include "HostFakes.h"
#include "LogSink.h"
#include "common/Constants.h"
#include "config/Config.h"
#include "core/Core.h"
#include "core/ModeManager.h"
#include "gsm/GsmController.h"
#include "io/RelayController.h"
#include "mqtt/MqttClient.h"
#include "ota/OtaHandler.h"
#include "program/ProgramExecutor.h"
#include "web/WebServer.h"

namespace {

class NullClient : public Client {
public:
    int connect(IPAddress, uint16_t) override { return 0; }
    int connect(const char*, uint16_t) override { return 0; }
    size_t write(uint8_t) override { return 0; }
    size_t write(const uint8_t*, size_t) override { return 0; }
    int available() override { return 0; }
    int read() override { return -1; }
    int read(uint8_t*, size_t) override { return 0; }
    int peek() override { return -1; }
    void flush() override {}
    void stop() override {}
    uint8_t connected() override { return 0; }
    operator bool() override { return false; }
};

NullClient gNet;
GsmController gGsm;
MqttClient gMqtt(gNet);
OtaHandler gOta;
ModeManager gModes;

} // namespace

void setUp() {
    test_clock::set(5000);
    test_log::clear();
    WebServerModeProbe::reset();
    DomainOtaProbe::reset();
    ProgramExecutorTestFlags::set(false, false);
    core.getRelay().begin();
    core.getRelay().allOff();
    TEST_ASSERT_TRUE(core.getRelay().on(0));
    gModes = ModeManager{};
    gModes.init(webServer, gGsm, gMqtt, config, gOta);
}

void tearDown() {}

static void test_same_mode_is_noop() {
    TEST_ASSERT_EQUAL((int)CoreMode::BOOT, (int)gModes.getCurrentMode());
    gModes.switchMode(CoreMode::BOOT);
    TEST_ASSERT_EQUAL_INT(0, WebServerModeProbe::starts);
    TEST_ASSERT_EQUAL_INT(0, WebServerModeProbe::stops);
    TEST_ASSERT_EQUAL_STRING(StateStrings::MODE_BOOT, gModes.getModeName());
}

static void test_boot_to_setup_starts_web() {
    gModes.switchMode(CoreMode::SETUP_AP);
    TEST_ASSERT_EQUAL((int)CoreMode::SETUP_AP, (int)gModes.getCurrentMode());
    TEST_ASSERT_EQUAL_STRING(StateStrings::MODE_SETUP, gModes.getModeName());
    TEST_ASSERT_EQUAL_INT(1, WebServerModeProbe::starts);
    TEST_ASSERT_EQUAL((int)CoreMode::SETUP_AP, (int)WebServerModeProbe::lastStartMode);
    TEST_ASSERT_EQUAL_INT(0, WebServerModeProbe::stops);
}

static void test_setup_to_ota_keeps_web() {
    gModes.switchMode(CoreMode::SETUP_AP);
    WebServerModeProbe::reset();
    DomainOtaProbe::reset();
    gModes.switchMode(CoreMode::OTA_UPDATE);
    TEST_ASSERT_EQUAL((int)CoreMode::OTA_UPDATE, (int)gModes.getCurrentMode());
    TEST_ASSERT_EQUAL_STRING(StateStrings::MODE_OTA, gModes.getModeName());
    // keepWeb=true: exitSetupAP не зовёт stop().
    TEST_ASSERT_EQUAL_INT(0, WebServerModeProbe::stops);
    TEST_ASSERT_EQUAL_INT(1, DomainOtaProbe::suspends);
    TEST_ASSERT_FALSE(core.getRelay().getState(0));
}

static void test_normal_to_silent_stops_web() {
    gModes.switchMode(CoreMode::NORMAL);
    TEST_ASSERT_EQUAL_INT(1, WebServerModeProbe::starts);
    WebServerModeProbe::reset();
    gModes.switchMode(CoreMode::NORMAL_SILENT);
    TEST_ASSERT_EQUAL((int)CoreMode::NORMAL_SILENT, (int)gModes.getCurrentMode());
    TEST_ASSERT_EQUAL_STRING(StateStrings::MODE_NORMAL_SILENT, gModes.getModeName());
    TEST_ASSERT_EQUAL_INT(1, WebServerModeProbe::stops);
}

static void test_ota_stops_running_program_and_restores_on_exit() {
    gModes.switchMode(CoreMode::NORMAL);
    ProgramExecutorTestFlags::set(true, false);
    DomainOtaProbe::reset();
    gModes.switchMode(CoreMode::OTA_UPDATE);
    TEST_ASSERT_EQUAL_INT(1, DomainOtaProbe::suspends);
    TEST_ASSERT_FALSE(core.getProgramExecutor().isRunning());

    gModes.switchMode(CoreMode::NORMAL);
    TEST_ASSERT_EQUAL_INT(1, DomainOtaProbe::restores);
    TEST_ASSERT_EQUAL((int)CoreMode::NORMAL, (int)gModes.getCurrentMode());
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_same_mode_is_noop);
    RUN_TEST(test_boot_to_setup_starts_web);
    RUN_TEST(test_setup_to_ota_keeps_web);
    RUN_TEST(test_normal_to_silent_stops_web);
    RUN_TEST(test_ota_stops_running_program_and_restores_on_exit);
    return UNITY_END();
}
