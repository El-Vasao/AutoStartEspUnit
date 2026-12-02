#include <unity.h>

#include <cstring>
#include <string>

#include "LogSink.h"
#include "common/Constants.h"
#include "config/Config.h"
#include "fs/FsManager.h"

namespace {

void resetFs() {
    ram_fs::reset();
    if (fileSystem.isInitialized()) fileSystem.end();
    TEST_ASSERT_TRUE(fileSystem.begin());
    test_log::clear();
}

} // namespace

void setUp() { resetFs(); }
void tearDown() {}

static void test_reset_programs_writes_factory_and_index() {
    // resetPrograms() — публичный API; writeFactoryPrograms private.
    TEST_ASSERT_TRUE(config.resetPrograms());
    TEST_ASSERT_TRUE(ram_fs::exists("/programs/1.json"));
    TEST_ASSERT_TRUE(ram_fs::exists("/programs/2.json"));
    TEST_ASSERT_TRUE(ram_fs::exists("/programs/index.json"));
    TEST_ASSERT_TRUE(config.rebuildProgramIndex());
    TEST_ASSERT_TRUE(config.programsRev() != 0);
}

static void test_delete_program_updates_index() {
    TEST_ASSERT_TRUE(config.resetPrograms());
    TEST_ASSERT_TRUE(config.deleteProgram(2));
    TEST_ASSERT_FALSE(ram_fs::exists("/programs/2.json"));
    TEST_ASSERT_TRUE(ram_fs::exists("/programs/index.json"));
    const std::string index = ram_fs::read("/programs/index.json");
    // Точный id: иначе `"id":230` ловит подстроку `"id":2`.
    TEST_ASSERT_NULL(strstr(index.c_str(), "\"id\":2,"));
    TEST_ASSERT_NOT_NULL(strstr(index.c_str(), "\"id\":1,"));
}

static void test_reset_programs_rewrites_after_delete() {
    TEST_ASSERT_TRUE(config.resetPrograms());
    TEST_ASSERT_TRUE(config.deleteProgram(1));
    TEST_ASSERT_TRUE(config.resetPrograms());
    TEST_ASSERT_TRUE(ram_fs::exists("/programs/1.json"));
    TEST_ASSERT_TRUE(ram_fs::exists("/programs/2.json"));
}

static void test_ensure_index_creates_factory_when_empty() {
    TEST_ASSERT_TRUE(fileSystem.mkdir("/programs"));
    TEST_ASSERT_TRUE(config.ensureProgramIndex());
    TEST_ASSERT_TRUE(ram_fs::exists("/programs/index.json"));
    TEST_ASSERT_TRUE(ram_fs::exists("/programs/1.json"));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_reset_programs_writes_factory_and_index);
    RUN_TEST(test_delete_program_updates_index);
    RUN_TEST(test_reset_programs_rewrites_after_delete);
    RUN_TEST(test_ensure_index_creates_factory_when_empty);
    return UNITY_END();
}
