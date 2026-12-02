#include <unity.h>

#include <cstring>
#include <string>

#include "LogSink.h"
#include "common/Constants.h"
#include "config/Config.h"
#include "config/DefaultConfig.h"
#include "core/Core.h"
#include "core/FlashCommitCoordinator.h"
#include "fs/FsManager.h"
#include "io/SensorsController.h"

namespace {

void resetFs() {
    ram_fs::reset();
    if (fileSystem.isInitialized()) fileSystem.end();
    TEST_ASSERT_TRUE(fileSystem.begin());
    test_log::clear();
}

void armConfigBody(const std::string& body) {
    TEST_ASSERT_TRUE(flashCommit.armPostedBody(true, body.size()));
    TEST_ASSERT_TRUE(flashCommit.appendPostedBody(0, reinterpret_cast<const uint8_t*>(body.data()), body.size()));
    TEST_ASSERT_TRUE(flashCommit.postedBodyComplete());
}

} // namespace

void setUp() {
    resetFs();
    test_clock::set(5000);
    // Сброс очереди координатора между тестами.
    flashCommit.dropPostedBody();
    for (int i = 0; i < 8 && flashCommit.isPending(); i++) flashCommit.tick(core);
    TEST_ASSERT_FALSE(flashCommit.isPending());
}

void tearDown() {}

static void test_queue_rejects_second_op_while_busy() {
    TEST_ASSERT_TRUE(flashCommit.queueResetConfig());
    TEST_ASSERT_TRUE(flashCommit.isPending());
    TEST_ASSERT_FALSE(flashCommit.queueResetPrograms());
    TEST_ASSERT_EQUAL((int)FlashCommitOp::RESET_PROGRAMS, (int)flashCommit.getLastFlashOp());
    TEST_ASSERT_FALSE(flashCommit.getLastFlashOk());
    // Повторный reject перезаписывает snapshot своей операцией.
    TEST_ASSERT_FALSE(flashCommit.queueDeleteProgram(1));
    TEST_ASSERT_EQUAL((int)FlashCommitOp::DELETE_PROGRAM, (int)flashCommit.getLastFlashOp());
    TEST_ASSERT_FALSE(flashCommit.getLastFlashOk());

    flashCommit.tick(core);
    TEST_ASSERT_FALSE(flashCommit.isPending());
    TEST_ASSERT_EQUAL((int)FlashCommitOp::RESET_CONFIG, (int)flashCommit.getLastFlashOp());
    TEST_ASSERT_TRUE(flashCommit.getLastFlashOk());
    TEST_ASSERT_TRUE(ram_fs::exists("/config.json"));
}

static void test_arm_blocked_while_deferred_apply_pending() {
    const std::string body = DEFAULT_CONFIG_JSON;
    armConfigBody(body);
    flashCommit.deferPostedConfigApply();
    TEST_ASSERT_TRUE(flashCommit.isPending());
    TEST_ASSERT_FALSE(flashCommit.armPostedBody(true, 4));
    TEST_ASSERT_FALSE(flashCommit.queueResetConfig());

    flashCommit.tick(core);
    TEST_ASSERT_FALSE(flashCommit.isPending());
    TEST_ASSERT_EQUAL((int)FlashCommitOp::SAVE_CONFIG, (int)flashCommit.getLastFlashOp());
    TEST_ASSERT_TRUE(flashCommit.getLastFlashOk());
    TEST_ASSERT_TRUE(ram_fs::exists("/config.json"));
}

static void test_deferred_config_apply_rejects_truncated_body() {
    const char trunc[] = "{\"wifi\":";
    TEST_ASSERT_TRUE(flashCommit.armPostedBody(true, sizeof(trunc) - 1));
    TEST_ASSERT_TRUE(flashCommit.appendPostedBody(0, reinterpret_cast<const uint8_t*>(trunc), sizeof(trunc) - 1));
    flashCommit.deferPostedConfigApply();
    flashCommit.tick(core);
    TEST_ASSERT_FALSE(flashCommit.isPending());
    TEST_ASSERT_EQUAL((int)FlashCommitOp::SAVE_CONFIG, (int)flashCommit.getLastFlashOp());
    TEST_ASSERT_FALSE(flashCommit.getLastFlashOk());
}

static void test_reset_programs_and_delete_program() {
    TEST_ASSERT_TRUE(flashCommit.queueResetPrograms());
    flashCommit.tick(core);
    TEST_ASSERT_TRUE(flashCommit.getLastFlashOk());
    TEST_ASSERT_EQUAL((int)FlashCommitOp::RESET_PROGRAMS, (int)flashCommit.getLastFlashOp());
    TEST_ASSERT_TRUE(ram_fs::exists("/programs/index.json"));
    TEST_ASSERT_TRUE(ram_fs::exists("/programs/1.json"));

    TEST_ASSERT_TRUE(flashCommit.queueDeleteProgram(1));
    flashCommit.tick(core);
    TEST_ASSERT_TRUE(flashCommit.getLastFlashOk());
    TEST_ASSERT_EQUAL((int)FlashCommitOp::DELETE_PROGRAM, (int)flashCommit.getLastFlashOp());
    TEST_ASSERT_FALSE(ram_fs::exists("/programs/1.json"));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_queue_rejects_second_op_while_busy);
    RUN_TEST(test_arm_blocked_while_deferred_apply_pending);
    RUN_TEST(test_deferred_config_apply_rejects_truncated_body);
    RUN_TEST(test_reset_programs_and_delete_program);
    return UNITY_END();
}
