#include <unity.h>

#include <string>

#include "LogSink.h"
#include "common/Constants.h"
#include "fs/FsManager.h"

// Атомарное закрытие потока: цель уходит в .bak, .tmp становится целью, .bak снимается.
// Если переименование .tmp → цель не удалось, .bak возвращается на место.

void setUp() {
    ram_fs::reset();
    if (fileSystem.isInitialized()) fileSystem.end();
    TEST_ASSERT_TRUE(fileSystem.begin());
    test_log::clear();
}

void tearDown() {}

static File openTmp(const char* path) {
    File f = LittleFS.open(path, "r");
    TEST_ASSERT_TRUE(static_cast<bool>(f));
    return f;
}

static void test_commit_renames_target_to_bak_then_tmp() {
    // Старое содержимое уже на цели, новое записано в .tmp.
    ram_fs::put("/config.json", "staroe");
    ram_fs::put("/config.json.tmp", "novoe");
    File f = openTmp("/config.json.tmp");

    TEST_ASSERT_TRUE(fileSystem.closeWriteStream(f, "/config.json", true));

    const std::string body = ram_fs::read("/config.json");
    TEST_ASSERT_EQUAL_STRING("novoe", body.c_str());
    TEST_ASSERT_FALSE(ram_fs::exists("/config.json.tmp"));
    TEST_ASSERT_FALSE(ram_fs::exists("/config.json.bak"));

    const auto& tr = ram_fs::trace();
    TEST_ASSERT_EQUAL_UINT(3, (unsigned)tr.size());
    TEST_ASSERT_EQUAL_UINT8((uint8_t)ram_fs::RamOpKind::Rename, (uint8_t)tr[0].kind);
    TEST_ASSERT_TRUE(tr[0].ok);
    TEST_ASSERT_EQUAL_STRING("/config.json", tr[0].from.c_str());
    TEST_ASSERT_EQUAL_STRING("/config.json.bak", tr[0].to.c_str());
    TEST_ASSERT_EQUAL_UINT8((uint8_t)ram_fs::RamOpKind::Rename, (uint8_t)tr[1].kind);
    TEST_ASSERT_TRUE(tr[1].ok);
    TEST_ASSERT_EQUAL_STRING("/config.json.tmp", tr[1].from.c_str());
    TEST_ASSERT_EQUAL_STRING("/config.json", tr[1].to.c_str());
    TEST_ASSERT_EQUAL_UINT8((uint8_t)ram_fs::RamOpKind::Remove, (uint8_t)tr[2].kind);
    TEST_ASSERT_TRUE(tr[2].ok);
    TEST_ASSERT_EQUAL_STRING("/config.json.bak", tr[2].from.c_str());
}

static void test_failed_tmp_rename_restores_bak() {
    ram_fs::put("/config.json", "staroe");
    ram_fs::put("/config.json.tmp", "novoe");
    // Следующий rename именно в цель (это .tmp → цель) срывается один раз.
    ram_fs::failNextRenameTo("/config.json");
    File f = openTmp("/config.json.tmp");

    TEST_ASSERT_FALSE(fileSystem.closeWriteStream(f, "/config.json", true));

    const std::string body = ram_fs::read("/config.json");
    TEST_ASSERT_EQUAL_STRING("staroe", body.c_str());
    TEST_ASSERT_FALSE(ram_fs::exists("/config.json.tmp"));
    TEST_ASSERT_FALSE(ram_fs::exists("/config.json.bak"));

    const auto& tr = ram_fs::trace();
    TEST_ASSERT_EQUAL_UINT(4, (unsigned)tr.size());
    TEST_ASSERT_EQUAL_STRING("/config.json", tr[0].from.c_str());
    TEST_ASSERT_EQUAL_STRING("/config.json.bak", tr[0].to.c_str());
    TEST_ASSERT_TRUE(tr[0].ok);
    TEST_ASSERT_EQUAL_STRING("/config.json.tmp", tr[1].from.c_str());
    TEST_ASSERT_EQUAL_STRING("/config.json", tr[1].to.c_str());
    TEST_ASSERT_FALSE(tr[1].ok);
    TEST_ASSERT_EQUAL_UINT8((uint8_t)ram_fs::RamOpKind::Remove, (uint8_t)tr[2].kind);
    TEST_ASSERT_EQUAL_STRING("/config.json.tmp", tr[2].from.c_str());
    TEST_ASSERT_TRUE(tr[2].ok);
    TEST_ASSERT_EQUAL_STRING("/config.json.bak", tr[3].from.c_str());
    TEST_ASSERT_EQUAL_STRING("/config.json", tr[3].to.c_str());
    TEST_ASSERT_TRUE(tr[3].ok);
}

static void test_read_file_guards_and_metadata_clamp() {
    char buf[6000];
    size_t len = 0;

    fileSystem.end();
    TEST_ASSERT_FALSE(fileSystem.readFile("/x", buf, len, sizeof(buf)));
    TEST_ASSERT_TRUE(fileSystem.begin());

    TEST_ASSERT_FALSE(fileSystem.readFile("/x", nullptr, len, sizeof(buf)));
    TEST_ASSERT_FALSE(fileSystem.readFile("/x", buf, len, 0));

    ram_fs::put("/plain.txt", "abc");
    len = 0;
    TEST_ASSERT_TRUE(fileSystem.readFile("/plain.txt", buf, len, sizeof(buf)));
    TEST_ASSERT_EQUAL_UINT(3, (unsigned)len);
    TEST_ASSERT_EQUAL_MEMORY("abc", buf, 3);

    ram_fs::put("/empty.txt", "");
    TEST_ASSERT_FALSE(fileSystem.readFile("/empty.txt", buf, len, sizeof(buf)));
    TEST_ASSERT_FALSE(fileSystem.readFile("/missing.txt", buf, len, sizeof(buf)));

    const std::string big(Limits::CONFIG_JSON_SIZE + 100, 'A');
    ram_fs::put("/config.json", big.c_str());
    len = 0;
    TEST_ASSERT_TRUE(fileSystem.readFile("/config.json", buf, len, sizeof(buf)));
    TEST_ASSERT_EQUAL_UINT(Limits::CONFIG_JSON_SIZE, (unsigned)len);
}

static void test_atomic_write_guards_and_success() {
    TEST_ASSERT_FALSE(fileSystem.atomicWrite("/config.json", nullptr, Limits::CONFIG_JSON_SIZE + 1));
    TEST_ASSERT_FALSE(ram_fs::exists("/config.json"));

    TEST_ASSERT_TRUE(fileSystem.atomicWrite("/plain.txt", "abc", 3));
    TEST_ASSERT_EQUAL_STRING("abc", ram_fs::read("/plain.txt").c_str());
    TEST_ASSERT_FALSE(ram_fs::exists("/plain.txt.tmp"));
    TEST_ASSERT_FALSE(ram_fs::exists("/plain.txt.bak"));

    ram_fs::put("/plain.txt", "old");
    ram_fs::put("/plain.txt.bak", "stale");
    TEST_ASSERT_TRUE(fileSystem.atomicWrite("/plain.txt", "new", 3));
    TEST_ASSERT_EQUAL_STRING("new", ram_fs::read("/plain.txt").c_str());
    TEST_ASSERT_FALSE(ram_fs::exists("/plain.txt.bak"));
}

static void test_atomic_write_rename_failures() {
    ram_fs::put("/restore.txt", "old");
    ram_fs::failNextRenameTo("/restore.txt");
    TEST_ASSERT_FALSE(fileSystem.atomicWrite("/restore.txt", "new", 3));
    TEST_ASSERT_EQUAL_STRING("old", ram_fs::read("/restore.txt").c_str());
    TEST_ASSERT_FALSE(ram_fs::exists("/restore.txt.tmp"));
    TEST_ASSERT_FALSE(ram_fs::exists("/restore.txt.bak"));

    ram_fs::put("/nobak.txt", "old");
    ram_fs::failNextRenameTo("/nobak.txt.bak");
    TEST_ASSERT_TRUE(fileSystem.atomicWrite("/nobak.txt", "new", 3));
    TEST_ASSERT_EQUAL_STRING("new", ram_fs::read("/nobak.txt").c_str());
    TEST_ASSERT_FALSE(ram_fs::exists("/nobak.txt.bak"));

    ram_fs::failNextRenameTo("/absent.txt");
    TEST_ASSERT_FALSE(fileSystem.atomicWrite("/absent.txt", "new", 3));
    TEST_ASSERT_FALSE(ram_fs::exists("/absent.txt"));
    TEST_ASSERT_FALSE(ram_fs::exists("/absent.txt.tmp"));
}

static void test_atomic_write_low_space_gc_path() {
    const std::string fill(1047600, 'x');
    ram_fs::put("/fill.bin", fill.c_str());
    TEST_ASSERT_TRUE(fileSystem.atomicWrite("/small.txt", "x", 1));
    TEST_ASSERT_EQUAL_STRING("x", ram_fs::read("/small.txt").c_str());
}

static void test_delete_and_open_read_guards() {
    fileSystem.end();
    TEST_ASSERT_FALSE(fileSystem.deleteFile("/x"));
    File r = fileSystem.openRead("/x");
    TEST_ASSERT_FALSE(r);
    TEST_ASSERT_TRUE(fileSystem.begin());

    ram_fs::put("/index.html", "x");
    TEST_ASSERT_FALSE(fileSystem.deleteFile("/index.html"));
    ram_fs::put("/plain.txt", "x");
    TEST_ASSERT_TRUE(fileSystem.deleteFile("/plain.txt"));
    TEST_ASSERT_FALSE(fileSystem.deleteFile("/plain.txt"));

    ram_fs::put("/read.txt", "abc");
    File f = fileSystem.openRead("/read.txt");
    TEST_ASSERT_TRUE(f);
    char buf[4]{};
    TEST_ASSERT_EQUAL_UINT(3, (unsigned)f.readBytes(buf, 3));
    TEST_ASSERT_EQUAL_MEMORY("abc", buf, 3);
    f.close();
}

static void test_open_write_stream_success_and_low_space() {
    File f = fileSystem.openWriteStream("/nested/dir/file.txt", 3);
    TEST_ASSERT_TRUE(f);
    TEST_ASSERT_EQUAL_UINT(3, (unsigned)f.write((const uint8_t*)"abc", 3));
    TEST_ASSERT_TRUE(fileSystem.closeWriteStream(f, "/nested/dir/file.txt", true));
    TEST_ASSERT_EQUAL_STRING("abc", ram_fs::read("/nested/dir/file.txt").c_str());

    ram_fs::put("/nested/dir/file.txt.tmp", "stale");
    f = fileSystem.openWriteStream("/nested/dir/file.txt", 2);
    TEST_ASSERT_TRUE(f);
    TEST_ASSERT_EQUAL_UINT(2, (unsigned)f.write((const uint8_t*)"xy", 2));
    TEST_ASSERT_TRUE(fileSystem.closeWriteStream(f, "/nested/dir/file.txt", true));
    TEST_ASSERT_EQUAL_STRING("xy", ram_fs::read("/nested/dir/file.txt").c_str());

    f = fileSystem.openWriteStream("/huge.bin", 2u * 1024u * 1024u);
    TEST_ASSERT_FALSE(f);

    fileSystem.end();
    f = fileSystem.openWriteStream("/x", 1);
    TEST_ASSERT_FALSE(f);
    TEST_ASSERT_TRUE(fileSystem.begin());
}

static void test_open_direct_write_success_and_guards() {
    TEST_ASSERT_FALSE(fileSystem.openDirectWrite("", 1));

    ram_fs::put("/direct.bin", "old");
    File f = fileSystem.openDirectWrite("/direct.bin", 10);
    TEST_ASSERT_TRUE(f);
    TEST_ASSERT_EQUAL_UINT(3, (unsigned)f.write((const uint8_t*)"new", 3));
    f.close();
    TEST_ASSERT_EQUAL_STRING("new", ram_fs::read("/direct.bin").c_str());

    f = fileSystem.openDirectWrite("/huge.bin", 2u * 1024u * 1024u);
    TEST_ASSERT_FALSE(f);

    fileSystem.end();
    f = fileSystem.openDirectWrite("/x", 1);
    TEST_ASSERT_FALSE(f);
    TEST_ASSERT_TRUE(fileSystem.begin());
}

static void test_close_write_stream_guards_and_discard() {
    File bad;
    TEST_ASSERT_FALSE(fileSystem.closeWriteStream(bad, "/x", true));

    ram_fs::put("/discard.txt.tmp", "data");
    File f = openTmp("/discard.txt.tmp");
    TEST_ASSERT_TRUE(fileSystem.closeWriteStream(f, "/discard.txt", false));
    TEST_ASSERT_FALSE(ram_fs::exists("/discard.txt.tmp"));
    TEST_ASSERT_FALSE(ram_fs::exists("/discard.txt"));

    ram_fs::put("/gone.txt.tmp", "data");
    f = openTmp("/gone.txt.tmp");
    ram_fs::remove("/gone.txt.tmp");
    TEST_ASSERT_FALSE(fileSystem.closeWriteStream(f, "/gone.txt", false));

    ram_fs::put(".tmp", "data");
    f = ram_fs::open(".tmp", "r");
    TEST_ASSERT_TRUE(f);
    TEST_ASSERT_FALSE(fileSystem.closeWriteStream(f, nullptr, true));
    TEST_ASSERT_FALSE(ram_fs::exists(".tmp"));

    ram_fs::put(".tmp", "data");
    f = ram_fs::open(".tmp", "r");
    TEST_ASSERT_TRUE(f);
    TEST_ASSERT_FALSE(fileSystem.closeWriteStream(f, "", true));
    TEST_ASSERT_FALSE(ram_fs::exists(".tmp"));
}

static void test_close_write_stream_program_backup_policy() {
    ram_fs::put("/programs/foo.json", "old");
    ram_fs::put("/programs/foo.json.tmp", "new");
    File f = openTmp("/programs/foo.json.tmp");
    TEST_ASSERT_TRUE(fileSystem.closeWriteStream(f, "/programs/foo.json", true));
    TEST_ASSERT_EQUAL_STRING("new", ram_fs::read("/programs/foo.json").c_str());
    TEST_ASSERT_EQUAL_STRING("old", ram_fs::read("/programs/foo.json.bak").c_str());

    ram_fs::put("/programs/index.json", "old");
    ram_fs::put("/programs/index.json.tmp", "new");
    f = openTmp("/programs/index.json.tmp");
    TEST_ASSERT_TRUE(fileSystem.closeWriteStream(f, "/programs/index.json", true));
    TEST_ASSERT_EQUAL_STRING("new", ram_fs::read("/programs/index.json").c_str());
    TEST_ASSERT_FALSE(ram_fs::exists("/programs/index.json.bak"));

    ram_fs::put("/config.json", "old");
    ram_fs::put("/config.json.bak", "stale");
    ram_fs::put("/config.json.tmp", "new");
    f = openTmp("/config.json.tmp");
    TEST_ASSERT_TRUE(fileSystem.closeWriteStream(f, "/config.json", true));
    TEST_ASSERT_EQUAL_STRING("new", ram_fs::read("/config.json").c_str());
    TEST_ASSERT_FALSE(ram_fs::exists("/config.json.bak"));

    ram_fs::put("/fresh.txt.tmp", "new");
    f = openTmp("/fresh.txt.tmp");
    TEST_ASSERT_TRUE(fileSystem.closeWriteStream(f, "/fresh.txt", true));
    TEST_ASSERT_EQUAL_STRING("new", ram_fs::read("/fresh.txt").c_str());
    TEST_ASSERT_FALSE(ram_fs::exists("/fresh.txt.bak"));

    ram_fs::put("/nobak.txt.tmp", "new");
    ram_fs::failNextRenameTo("/nobak.txt");
    f = openTmp("/nobak.txt.tmp");
    TEST_ASSERT_FALSE(fileSystem.closeWriteStream(f, "/nobak.txt", true));
    TEST_ASSERT_FALSE(ram_fs::exists("/nobak.txt"));
    TEST_ASSERT_FALSE(ram_fs::exists("/nobak.txt.tmp"));
}

static void test_health_check_missing_and_readable() {
    TEST_ASSERT_FALSE(fileSystem.healthCheck());

    ram_fs::put("/config.json", "");
    TEST_ASSERT_TRUE(fileSystem.healthCheck());

    ram_fs::put("/config.json", "{}");
    TEST_ASSERT_TRUE(fileSystem.healthCheck());

    fileSystem.end();
    TEST_ASSERT_FALSE(fileSystem.healthCheck());
    TEST_ASSERT_TRUE(fileSystem.begin());
}

static void test_health_check_restores_config_from_bak() {
    ram_fs::put("/config.json", "");
    ram_fs::put("/config.bak", "backup");
    ram_fs::put("/config.json.tmp", "stale");

    TEST_ASSERT_TRUE(fileSystem.healthCheck());
    TEST_ASSERT_EQUAL_STRING("backup", ram_fs::read("/config.json").c_str());
    TEST_ASSERT_FALSE(ram_fs::exists("/config.json.tmp"));
}

static void test_health_check_copy_failures() {
    ram_fs::put("/config.json", "");
    ram_fs::put("/config.bak", std::string(Limits::CONFIG_JSON_SIZE + 1, 'x').c_str());
    TEST_ASSERT_FALSE(fileSystem.healthCheck());

    ram_fs::reset();
    ram_fs::put("/config.json", "");
    ram_fs::put("/config.bak", "");
    TEST_ASSERT_FALSE(fileSystem.healthCheck());

    ram_fs::reset();
    ram_fs::put("/config.json", "");
    ram_fs::put("/config.bak", "backup");
    ram_fs::failNextRenameTo("/config.json");
    TEST_ASSERT_FALSE(fileSystem.healthCheck());

    ram_fs::reset();
    ram_fs::put("/config.json", "");
    ram_fs::mkdir("/config.bak");
    TEST_ASSERT_FALSE(fileSystem.healthCheck());
}

static void test_reclaim_orphans_and_gc() {
    ram_fs::put(HttpPostJson::TMP_CONFIG, "a");
    ram_fs::put(HttpPostJson::TMP_PROGRAM, "b");
    TEST_ASSERT_EQUAL_UINT(2, (unsigned)fileSystem.reclaimOrphans());
    TEST_ASSERT_FALSE(ram_fs::exists(HttpPostJson::TMP_CONFIG));
    TEST_ASSERT_FALSE(ram_fs::exists(HttpPostJson::TMP_PROGRAM));
    TEST_ASSERT_EQUAL_UINT(0, (unsigned)fileSystem.reclaimOrphans());

    ram_fs::put("/plain.txt", "abc");
    TEST_ASSERT_TRUE(fileSystem.gc());
    TEST_ASSERT_EQUAL_UINT(3, (unsigned)fileSystem.getInfo().usedBytes);

    fileSystem.end();
    TEST_ASSERT_FALSE(fileSystem.gc());
    TEST_ASSERT_EQUAL_UINT(0, (unsigned)fileSystem.reclaimOrphans());
    TEST_ASSERT_TRUE(fileSystem.begin());
}

static void test_refresh_free_space_and_stats() {
    ram_fs::put("/plain.txt", "abc");
    TEST_ASSERT_TRUE(fileSystem.refreshFsInfo());
    TEST_ASSERT_EQUAL_UINT(3, (unsigned)fileSystem.getInfo().usedBytes);
    TEST_ASSERT_EQUAL_UINT(fileSystem.getInfo().totalBytes - 3, (unsigned)fileSystem.getFreeSpace());
    fileSystem.printStats();

    fileSystem.end();
    TEST_ASSERT_FALSE(fileSystem.refreshFsInfo());
    TEST_ASSERT_EQUAL_UINT(0, (unsigned)fileSystem.getFreeSpace());
    TEST_ASSERT_TRUE(fileSystem.begin());
}

static void test_fault_injection_atomic_and_stream_failures() {
    {
        ram_fs::reset();
        ram_fs::failNextMkdir("/blocked");
        TEST_ASSERT_FALSE(fileSystem.atomicWrite("/blocked/file", "x", 1));
        TEST_ASSERT_TRUE(test_log::contains("failed to create parent dir"));
        TEST_ASSERT_FALSE(ram_fs::exists("/blocked/file"));
    }

    {
        ram_fs::reset();
        ram_fs::failNextOpenWrite("/open-fail.tmp");
        TEST_ASSERT_FALSE(fileSystem.atomicWrite("/open-fail", "x", 1));
        TEST_ASSERT_TRUE(test_log::contains("failed to create tmp file"));
        TEST_ASSERT_FALSE(ram_fs::exists("/open-fail.tmp"));
    }

    {
        ram_fs::reset();
        ram_fs::failNextShortWrite();
        TEST_ASSERT_FALSE(fileSystem.atomicWrite("/short", "abc", 3));
        TEST_ASSERT_TRUE(test_log::contains("short write"));
        TEST_ASSERT_FALSE(ram_fs::exists("/short"));
        TEST_ASSERT_FALSE(ram_fs::exists("/short.tmp"));
    }

    {
        ram_fs::reset();
        ram_fs::put("/target", "old");
        ram_fs::failNextRenameTo("/target.bak");
        ram_fs::failNextRemove("/target");
        TEST_ASSERT_FALSE(fileSystem.atomicWrite("/target", "new", 3));
        TEST_ASSERT_TRUE(test_log::contains("cannot free target"));
        TEST_ASSERT_EQUAL_STRING("old", ram_fs::read("/target").c_str());
        TEST_ASSERT_FALSE(ram_fs::exists("/target.tmp"));
    }

    {
        ram_fs::reset();
        ram_fs::failNextMkdir("/wdir");
        File f = fileSystem.openWriteStream("/wdir/file", 1);
        TEST_ASSERT_FALSE(f);
        TEST_ASSERT_TRUE(test_log::contains("failed to create parent dir"));
    }

    {
        ram_fs::reset();
        ram_fs::failNextOpenWrite("/wfile.tmp");
        File f = fileSystem.openWriteStream("/wfile", 1);
        TEST_ASSERT_FALSE(f);
        TEST_ASSERT_TRUE(test_log::contains("failed to open"));
    }

    {
        ram_fs::reset();
        ram_fs::failNextMkdir("/ddir");
        File f = fileSystem.openDirectWrite("/ddir/file", 1);
        TEST_ASSERT_FALSE(f);
        TEST_ASSERT_TRUE(test_log::contains("failed to create parent dir"));
    }

    {
        ram_fs::reset();
        ram_fs::failNextOpenWrite("/dfile");
        File f = fileSystem.openDirectWrite("/dfile", 1);
        TEST_ASSERT_FALSE(f);
        TEST_ASSERT_TRUE(test_log::contains("failed to open"));
    }

    {
        ram_fs::reset();
        ram_fs::put("/cft", "old");
        ram_fs::put("/cft.tmp", "new");
        File f = openTmp("/cft.tmp");
        ram_fs::failNextRenameTo("/cft.bak");
        ram_fs::failNextRemove("/cft");
        TEST_ASSERT_FALSE(fileSystem.closeWriteStream(f, "/cft", true));
        TEST_ASSERT_TRUE(test_log::contains("cannot free target"));
        TEST_ASSERT_EQUAL_STRING("old", ram_fs::read("/cft").c_str());
        TEST_ASSERT_FALSE(ram_fs::exists("/cft.tmp"));
    }
}

static void test_fault_injection_copy_failures() {
    {
        ram_fs::reset();
        ram_fs::put("/config.json", "");
        ram_fs::put("/config.bak", "backup");
        ram_fs::failNextOpenWrite("/config.json.tmp");
        TEST_ASSERT_FALSE(fileSystem.healthCheck());
        TEST_ASSERT_FALSE(ram_fs::exists("/config.json.tmp"));
    }

    {
        ram_fs::reset();
        ram_fs::put("/config.json", "");
        ram_fs::put("/config.bak", "backup");
        ram_fs::failNextShortWrite();
        TEST_ASSERT_FALSE(fileSystem.healthCheck());
        TEST_ASSERT_FALSE(ram_fs::exists("/config.json.tmp"));
    }

    {
        ram_fs::reset();
        ram_fs::put("/config.json", "");
        ram_fs::put("/config.bak", "backup");
        ram_fs::failNextRemove("/config.json");
        TEST_ASSERT_FALSE(fileSystem.healthCheck());
        TEST_ASSERT_TRUE(ram_fs::exists("/config.json"));
    }
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_commit_renames_target_to_bak_then_tmp);
    RUN_TEST(test_failed_tmp_rename_restores_bak);
    RUN_TEST(test_read_file_guards_and_metadata_clamp);
    RUN_TEST(test_atomic_write_guards_and_success);
    RUN_TEST(test_atomic_write_rename_failures);
    RUN_TEST(test_atomic_write_low_space_gc_path);
    RUN_TEST(test_delete_and_open_read_guards);
    RUN_TEST(test_open_write_stream_success_and_low_space);
    RUN_TEST(test_open_direct_write_success_and_guards);
    RUN_TEST(test_close_write_stream_guards_and_discard);
    RUN_TEST(test_close_write_stream_program_backup_policy);
    RUN_TEST(test_health_check_missing_and_readable);
    RUN_TEST(test_health_check_restores_config_from_bak);
    RUN_TEST(test_health_check_copy_failures);
    RUN_TEST(test_reclaim_orphans_and_gc);
    RUN_TEST(test_refresh_free_space_and_stats);
    RUN_TEST(test_fault_injection_atomic_and_stream_failures);
    RUN_TEST(test_fault_injection_copy_failures);
    return UNITY_END();
}
