#include <unity.h>

#include <stdio.h>
#include <string.h>

#include <deque>
#include <string>
#include <vector>

#include "Client.h"
#include "HostFakes.h"
#include "LogSink.h"
#include "app/AppPorts.h"
#include "mqtt/MqttClient.h"

namespace {

class FakeClient : public Client {
public:
    bool up = false;
    std::vector<uint8_t> tx;
    std::deque<uint8_t> rx;

    int connect(IPAddress, uint16_t) override { return connect("", 0); }
    int connect(const char*, uint16_t) override {
        up = true;
        return 1;
    }
    size_t write(uint8_t b) override {
        tx.push_back(b);
        return 1;
    }
    size_t write(const uint8_t* b, size_t n) override {
        tx.insert(tx.end(), b, b + n);
        return n;
    }
    int available() override { return (int)rx.size(); }
    int read() override {
        if (rx.empty()) return -1;
        const uint8_t b = rx.front();
        rx.pop_front();
        return b;
    }
    int read(uint8_t* buf, size_t size) override {
        size_t n = 0;
        while (n < size && !rx.empty()) {
            buf[n++] = rx.front();
            rx.pop_front();
        }
        return (int)n;
    }
    int peek() override { return rx.empty() ? -1 : (int)rx.front(); }
    void flush() override {}
    void stop() override { up = false; }
    uint8_t connected() override { return up ? 1 : 0; }
    operator bool() override { return up; }

    void inject(std::initializer_list<uint8_t> bytes) { rx.insert(rx.end(), bytes.begin(), bytes.end()); }
    void injectStr(const std::string& s) { rx.insert(rx.end(), s.begin(), s.end()); }
};

FakeClient* g_net = nullptr;
MqttClient* g_mqtt = nullptr;
AppPorts g_ports{};
int g_starts = 0;
int g_stops = 0;
uint16_t g_pid = 1;

struct SetProbe {
    int calls = 0;
    int which = 0;
    uint16_t ref = 0;
    bool enabled = false;
    bool result = true;
    void reset() {
        calls = 0;
        which = 0;
        ref = 0;
        enabled = false;
        result = true;
    }
};

SetProbe g_set;

bool startProgram(void*, uint8_t) {
    g_starts++;
    ProgramExecutorTestFlags::set(true, false);
    return true;
}

bool startProgramFail(void*, uint8_t) {
    g_starts++;
    return false;
}

bool startProgramNoRun(void*, uint8_t) {
    g_starts++;
    return true;
}

void stopProgram(void*) {
    g_stops++;
    ProgramExecutorTestFlags::set(false, false);
}

bool setBoolCb(void*, bool en) {
    g_set.calls++;
    g_set.enabled = en;
    return g_set.result;
}

bool setRefCb(void*, uint16_t ref, bool en) {
    g_set.calls++;
    g_set.ref = ref;
    g_set.enabled = en;
    return g_set.result;
}

bool setThermostatCb(void* ctx, bool en) {
    g_set.which = 1;
    return setBoolCb(ctx, en);
}
bool setBatterySaverCb(void* ctx, bool en) {
    g_set.which = 2;
    return setBoolCb(ctx, en);
}
bool setInputCb(void* ctx, uint16_t ref, bool en) {
    g_set.which = 3;
    return setRefCb(ctx, ref, en);
}
bool setTriggerCb(void* ctx, uint16_t ref, bool en) {
    g_set.which = 4;
    return setRefCb(ctx, ref, en);
}
bool setTempTriggerCb(void* ctx, uint16_t ref, bool en) {
    g_set.which = 5;
    return setRefCb(ctx, ref, en);
}
bool setWifiApCb(void* ctx, bool en) {
    g_set.which = 6;
    return setBoolCb(ctx, en);
}

MqttFsmClient::Budgets budgets() {
    MqttFsmClient::Budgets b;
    b.maxReadBytesPerTick = 512;
    b.maxWriteBytesPerTick = 1024;
    b.maxParseFramesPerTick = 8;
    b.maxMsPerTick = 0;
    return b;
}

bool txHas(const char* needle) {
    const std::string tx(g_net->tx.begin(), g_net->tx.end());
    return tx.find(needle) != std::string::npos;
}

std::string thin(const char* id, unsigned code) {
    char buf[64];
    snprintf(buf, sizeof(buf), "{\"id\":\"%s\",\"code\":%u}", id, code);
    return buf;
}

std::string thinSeq(const char* id, unsigned code, unsigned long seq) {
    char buf[80];
    snprintf(buf, sizeof(buf), "{\"id\":\"%s\",\"code\":%u,\"seq\":%lu}", id, code, seq);
    return buf;
}

} // namespace

struct MqttClientTestAccess {
    static void armTopics(MqttClient& m) {
        snprintf(m._topicCmd, sizeof(m._topicCmd), "dev/cmd");
        snprintf(m._topicReply, sizeof(m._topicReply), "dev/reply");
        snprintf(m._topicOnline, sizeof(m._topicOnline), "dev/online");
    }
    static void setTopicCmd(MqttClient& m, const char* topic) {
        snprintf(m._topicCmd, sizeof(m._topicCmd), "%s", topic ? topic : "");
    }
    static void setTopicReply(MqttClient& m, const char* topic) {
        snprintf(m._topicReply, sizeof(m._topicReply), "%s", topic ? topic : "");
    }
    static void tick(MqttClient& m) { m._fsm.tick(budgets()); }
    static void drain(MqttClient& m) { m.drainInbound_(); }
    static bool inFlight(MqttClient& m, const char* id) {
        const MqttClient::IdRingEntry* hit = m.findIdRing_(id);
        return hit && hit->inFlight;
    }
    static bool ringUsed(MqttClient& m, const char* id) { return m.findIdRing_(id) != nullptr; }
    static uint16_t ringCode(MqttClient& m, const char* id) {
        const MqttClient::IdRingEntry* hit = m.findIdRing_(id);
        return hit ? hit->code : 0;
    }
    static bool activeIs(const MqttClient& m, const char* id) {
        return m._hasActiveRun && strcmp(m._activeRunId, id) == 0;
    }
    static MqttFsmClient& fsm(MqttClient& m) { return m._fsm; }

    static void handle(MqttClient& m, const char* topic, const char* payload, bool retained = false) {
        m.handlePublish(topic, reinterpret_cast<const uint8_t*>(payload),
                        payload ? (uint16_t)strlen(payload) : 0, retained);
    }
    static void handleBytes(MqttClient& m, const char* topic, const uint8_t* payload, uint16_t len,
                            bool retained = false) {
        m.handlePublish(topic, payload, len, retained);
    }
    static bool validate(const MqttClient& m, const MqttCommand& cmd, MqttCmdErr& err) {
        return m.validateArgs_(cmd, err);
    }
    static void dispatch(MqttClient& m, const MqttCommand& cmd) { m.dispatchCommand_(cmd); }

    static bool stageKind(MqttClient& m, MqttClient::PendingKind kind, const char* id, uint16_t code,
                          uint32_t seq = 0) {
        MqttClient::PendingReply pr{};
        pr.kind = kind;
        snprintf(pr.id, sizeof(pr.id), "%s", id ? id : "");
        pr.code = code;
        pr.statusSeq = seq;
        return m.stageReply_(pr);
    }
    static bool stageThin(MqttClient& m, const char* id, uint16_t code) {
        return stageKind(m, MqttClient::PendingKind::Thin, id, code);
    }
    static bool stageStatus(MqttClient& m, const char* id, uint16_t code, uint32_t seq) {
        return stageKind(m, MqttClient::PendingKind::Status, id, code, seq);
    }
    static bool stageList(MqttClient& m, const char* id, uint16_t code) {
        return stageKind(m, MqttClient::PendingKind::List, id, code);
    }
    static bool stageHwMap(MqttClient& m, const char* id, uint16_t code) {
        return stageKind(m, MqttClient::PendingKind::HwMap, id, code);
    }
    static bool stageTrigMap(MqttClient& m, const char* id, uint16_t code) {
        return stageKind(m, MqttClient::PendingKind::TrigMap, id, code);
    }
    static uint8_t pendingCount(const MqttClient& m) { return m._pendingCount; }
    static const char* pendingId(const MqttClient& m) { return m._pending[0].id; }
    static uint16_t pendingCode(const MqttClient& m) { return m._pending[0].code; }
    static void flush(MqttClient& m) { m.flushPending_(); }
    static bool ctrlBlocked(const MqttClient& m) { return m.ctrlPlaneBlocked_(); }
    static bool publishThin(MqttClient& m, const char* id, uint16_t code, uint32_t seq = 0) {
        return m.publishThinReply_(id, code, seq);
    }

    static bool reserve(MqttClient& m, const char* id, uint16_t* code, bool* inFlightOut, bool* noSlot) {
        return m.reserveIdRing_(id, code, inFlightOut, noSlot);
    }
    static void release(MqttClient& m, const char* id) { m.releaseIdRing_(id); }
    static void finalize(MqttClient& m, const char* id, uint16_t code) { m.finalizeIdRing_(id, code); }
    static void clearPending(MqttClient& m) { m.clearPending_(); }
    static void clearInbound(MqttClient& m) { m.clearInbound_(); }
    static void clearIdRing(MqttClient& m) { m.clearIdRing_(); }
    static uint8_t inboundCount(const MqttClient& m) { return m._inboundCount; }
    static void setCmdBusy(MqttClient& m, bool busy) { m._cmdBusy = busy; }
    static void setStatusSeq(MqttClient& m, bool have, uint32_t seq) {
        m._haveSeq = have;
        m._statusSeq = seq;
    }
    static void setDeliveredSeq(MqttClient& m, bool have, uint32_t seq) {
        m._haveDeliveredSeq = have;
        m._deliveredSeq = seq;
    }
    static void replyFinal(MqttClient& m, const char* id, bool ok) { m.replyRunFinal_(id, ok); }
};

namespace {

size_t countNeedle(const std::vector<uint8_t>& hay, const char* needle) {
    if (!needle || !needle[0] || hay.empty()) return 0;
    const size_t nlen = strlen(needle);
    size_t hits = 0;
    for (size_t i = 0; i + nlen <= hay.size(); i++) {
        if (memcmp(hay.data() + i, needle, nlen) == 0) hits++;
    }
    return hits;
}

void connectMqtt() {
    MqttFsmClient::Config cfg;
    cfg.host = "broker";
    cfg.port = 1883;
    cfg.clientId = "dev1";
    cfg.keepAliveSec = 30;
    MqttFsmClient& fsm = MqttClientTestAccess::fsm(*g_mqtt);
    fsm.begin(cfg);
    fsm.requestConnect();
    MqttClientTestAccess::tick(*g_mqtt);
    MqttClientTestAccess::tick(*g_mqtt);
    g_net->inject({0x20, 0x02, 0x00, 0x00});
    MqttClientTestAccess::tick(*g_mqtt);
    TEST_ASSERT_TRUE(fsm.isConnected());
}

void ingest(const char* payload) {
    const char* topic = "dev/cmd";
    const uint16_t topicLen = (uint16_t)strlen(topic);
    const uint16_t payloadLen = (uint16_t)strlen(payload);
    const uint16_t rem = (uint16_t)(2 + topicLen + payloadLen);
    TEST_ASSERT_LESS_THAN(128, rem);
    std::string frame;
    frame.push_back((char)0x30);
    frame.push_back((char)rem);
    frame.push_back(0);
    frame.push_back((char)topicLen);
    frame.append(topic, topicLen);
    frame.append(payload, payloadLen);
    g_net->injectStr(frame);
    MqttClientTestAccess::tick(*g_mqtt);
}

void runCmd(const char* id, unsigned program) {
    char json[80];
    snprintf(json, sizeof(json), "{\"id\":\"%s\",\"cmd\":\"run\",\"program\":%u}", id, program);
    ingest(json);
}

void ackReply() {
    const uint8_t frame[] = {0x40, 0x02, (uint8_t)(g_pid >> 8), (uint8_t)(g_pid & 0xFF)};
    g_pid++;
    g_net->inject({frame[0], frame[1], frame[2], frame[3]});
    MqttClientTestAccess::tick(*g_mqtt);
}

void acceptRun(const char* id, unsigned program) {
    runCmd(id, program);
    TEST_ASSERT_TRUE_MESSAGE(txHas(thin(id, MqttCmd::CODE_ACCEPTED).c_str()), id);
    ackReply();
    TEST_ASSERT_TRUE(MqttClientTestAccess::inFlight(*g_mqtt, id));
}

void dispatch() {
    MqttClientTestAccess::drain(*g_mqtt);
    MqttClientTestAccess::tick(*g_mqtt);
}

void clearTx() { g_net->tx.clear(); }

void ingestDirect(const char* payload, const char* topic = "dev/cmd", bool retained = false) {
    MqttClientTestAccess::handle(*g_mqtt, topic, payload, retained);
    MqttClientTestAccess::tick(*g_mqtt);
}

} // namespace

void setUp() {
    test_clock::set(100000);
    test_log::clear();
    ProgramExecutorTestFlags::set(false, false);
    MqttClientTestProbe::reset();
    g_starts = 0;
    g_stops = 0;
    g_pid = 1;
    g_set.reset();
    g_net = new FakeClient();
    g_mqtt = new MqttClient(*g_net);
    MqttClientTestAccess::armTopics(*g_mqtt);
    g_ports = AppPorts{};
    g_ports.control.startProgram = startProgram;
    g_ports.control.stopProgram = stopProgram;
    g_ports.control.setThermostat = setThermostatCb;
    g_ports.control.setBatterySaver = setBatterySaverCb;
    g_ports.control.setInputRuntime = setInputCb;
    g_ports.control.setInputTrigger = setTriggerCb;
    g_ports.control.setTempTrigger = setTempTriggerCb;
    g_ports.control.wakeWifiAp = setWifiApCb;
    g_mqtt->setAppPorts(&g_ports);
    connectMqtt();
}

void tearDown() {
    delete g_mqtt;
    g_mqtt = nullptr;
    delete g_net;
    g_net = nullptr;
}

static void test_preempt_run_final_reply_uses_old_id() {
    acceptRun("old1", 2);
    dispatch();
    TEST_ASSERT_EQUAL_INT(1, g_starts);
    TEST_ASSERT_TRUE(MqttClientTestAccess::activeIs(*g_mqtt, "old1"));

    acceptRun("new1", 2);
    dispatch();
    TEST_ASSERT_EQUAL_INT(2, g_starts);
    TEST_ASSERT_TRUE(MqttClientTestAccess::activeIs(*g_mqtt, "new1"));
    TEST_ASSERT_FALSE(txHas(thin("old1", MqttCmd::CODE_INTERNAL).c_str()));
    TEST_ASSERT_FALSE(txHas(thin("new1", MqttCmd::CODE_INTERNAL).c_str()));

    g_mqtt->onProgramLifecycle(2, false);
    MqttClientTestAccess::tick(*g_mqtt);

    TEST_ASSERT_TRUE(txHas(thin("old1", MqttCmd::CODE_INTERNAL).c_str()));
    TEST_ASSERT_FALSE(txHas(thin("new1", MqttCmd::CODE_INTERNAL).c_str()));
    TEST_ASSERT_FALSE(MqttClientTestAccess::inFlight(*g_mqtt, "old1"));
    TEST_ASSERT_EQUAL_UINT16(MqttCmd::CODE_INTERNAL, MqttClientTestAccess::ringCode(*g_mqtt, "old1"));
    TEST_ASSERT_TRUE(MqttClientTestAccess::inFlight(*g_mqtt, "new1"));
    TEST_ASSERT_TRUE(MqttClientTestAccess::activeIs(*g_mqtt, "new1"));
}

static void test_failed_stage_ack_releases_id_ring() {
    g_mqtt->setCtrlPlaneBusy([](void*) { return true; }, nullptr);
    for (int i = 0; i < MqttCmd::PENDING_REPLY_DEPTH; i++) {
        char id[8];
        snprintf(id, sizeof(id), "k%d", i);
        runCmd(id, 1);
        TEST_ASSERT_TRUE(MqttClientTestAccess::inFlight(*g_mqtt, id));
    }
    runCmd("kdrop", 1);
    TEST_ASSERT_FALSE(MqttClientTestAccess::ringUsed(*g_mqtt, "kdrop"));
    TEST_ASSERT_FALSE(MqttClientTestAccess::inFlight(*g_mqtt, "kdrop"));
    TEST_ASSERT_TRUE(MqttClientTestAccess::inFlight(*g_mqtt, "k0"));
    TEST_ASSERT_EQUAL_INT(0, g_starts);
}

static void test_full_inbound_releases_id_ring() {
    for (int i = 0; i < MqttCmd::INBOUND_DEPTH; i++) {
        char id[8];
        snprintf(id, sizeof(id), "r%d", i);
        acceptRun(id, 1);
    }
    runCmd("rfull", 1);
    TEST_ASSERT_FALSE(MqttClientTestAccess::ringUsed(*g_mqtt, "rfull"));
    TEST_ASSERT_FALSE(MqttClientTestAccess::inFlight(*g_mqtt, "rfull"));
    TEST_ASSERT_TRUE(txHas(thin("rfull", MqttCmd::CODE_UNAVAILABLE).c_str()));
    TEST_ASSERT_TRUE(MqttClientTestAccess::inFlight(*g_mqtt, "r0"));
    TEST_ASSERT_EQUAL_INT(0, g_starts);
}

static void test_run_during_starter_handoff_preempts() {
    acceptRun("keep", 2);
    dispatch();
    TEST_ASSERT_EQUAL_INT(1, g_starts);
    TEST_ASSERT_TRUE(MqttClientTestAccess::activeIs(*g_mqtt, "keep"));

    // Передача управления разрешена и на шаге стартера (гасится только стартер).
    ProgramExecutorTestFlags::set(true, true);
    acceptRun("late", 2);
    dispatch();

    TEST_ASSERT_EQUAL_INT(2, g_starts);
    TEST_ASSERT_TRUE(MqttClientTestAccess::activeIs(*g_mqtt, "late"));
    TEST_ASSERT_TRUE(MqttClientTestAccess::inFlight(*g_mqtt, "late"));
    TEST_ASSERT_FALSE(txHas(thin("keep", MqttCmd::CODE_CONFLICT).c_str()));
    TEST_ASSERT_FALSE(txHas(thin("late", MqttCmd::CODE_UNPROCESSABLE).c_str()));

    g_mqtt->onProgramLifecycle(2, false);
    MqttClientTestAccess::tick(*g_mqtt);
    TEST_ASSERT_TRUE(txHas(thin("keep", MqttCmd::CODE_INTERNAL).c_str()));
}

static void test_disconnect_publishes_online_false_once() {
    g_mqtt->setReconnectEnabled(false);
    g_net->tx.clear();

    g_mqtt->disconnect();
    g_mqtt->disconnect();
    TEST_ASSERT_TRUE(MqttClientTestAccess::fsm(*g_mqtt).isDisconnectPending());

    for (int i = 0; i < 8; i++) {
        g_mqtt->loop();
        if (MqttClientTestAccess::fsm(*g_mqtt).state() == MqttFsmClient::State::Idle) break;
    }
    TEST_ASSERT_EQUAL_INT((int)MqttFsmClient::State::Idle, (int)MqttClientTestAccess::fsm(*g_mqtt).state());
    TEST_ASSERT_FALSE(MqttClientTestAccess::fsm(*g_mqtt).isDisconnectPending());
    TEST_ASSERT_EQUAL(1u, countNeedle(g_net->tx, "false"));
    TEST_ASSERT_TRUE(txHas("dev/online"));

    const size_t txBefore = g_net->tx.size();
    for (int i = 0; i < 4; i++) g_mqtt->loop();
    TEST_ASSERT_EQUAL(txBefore, g_net->tx.size());
    TEST_ASSERT_EQUAL(1u, countNeedle(g_net->tx, "false"));
}

static void test_handle_publish_guards() {
    clearTx();
    MqttClientTestAccess::setTopicCmd(*g_mqtt, "");
    ingestDirect("{\"id\":\"a\",\"cmd\":\"stop\"}");
    TEST_ASSERT_TRUE(g_net->tx.empty());
    MqttClientTestAccess::armTopics(*g_mqtt);

    clearTx();
    ingestDirect("{\"id\":\"a\",\"cmd\":\"stop\"}", nullptr);
    TEST_ASSERT_TRUE(g_net->tx.empty());

    clearTx();
    ingestDirect("{\"id\":\"a\",\"cmd\":\"stop\"}", "other/cmd");
    TEST_ASSERT_TRUE(g_net->tx.empty());

    clearTx();
    ingestDirect("{\"id\":\"a\",\"cmd\":\"stop\"}", "dev/cmd", true);
    TEST_ASSERT_TRUE(g_net->tx.empty());

    clearTx();
    ingestDirect("");
    TEST_ASSERT_TRUE(g_net->tx.empty());

    clearTx();
    std::string big(JsonBytes::Mqtt::CMD_JSON_MAX, 'x');
    MqttClientTestAccess::handle(*g_mqtt, "dev/cmd", big.c_str());
    MqttClientTestAccess::tick(*g_mqtt);
    TEST_ASSERT_TRUE(g_net->tx.empty());

    clearTx();
    MqttClientTestAccess::handleBytes(*g_mqtt, "dev/cmd", nullptr, 5);
    MqttClientTestAccess::tick(*g_mqtt);
    TEST_ASSERT_TRUE(g_net->tx.empty());
}

static void test_ingress_parse_and_validation_acks() {
    clearTx();
    ingestDirect("{\"cmd\":\"nope\"}");
    TEST_ASSERT_TRUE(g_net->tx.empty());

    clearTx();
    ingestDirect("{\"id\":\"bad\",\"cmd\":\"nope\"}");
    TEST_ASSERT_TRUE(txHas(thin("bad", MqttCmd::CODE_BAD_REQUEST).c_str()));
    ackReply();

    clearTx();
    ingestDirect("{\"id\":\"r0\",\"cmd\":\"run\",\"program\":0}");
    TEST_ASSERT_TRUE(txHas(thin("r0", MqttCmd::CODE_BAD_REQUEST).c_str()));
    ackReply();

    clearTx();
    ingestDirect("{\"id\":\"s0\",\"cmd\":\"set\",\"name\":\"thermostat\"}");
    TEST_ASSERT_TRUE(txHas(thin("s0", MqttCmd::CODE_BAD_REQUEST).c_str()));
    ackReply();

    clearTx();
    ingestDirect("{\"id\":\"s1\",\"cmd\":\"set\",\"name\":\"input\",\"enabled\":true}");
    TEST_ASSERT_TRUE(txHas(thin("s1", MqttCmd::CODE_BAD_REQUEST).c_str()));
    ackReply();

    clearTx();
    ingestDirect("{\"id\":\"t0\",\"cmd\":\"set_time\",\"epoch\":123}");
    TEST_ASSERT_TRUE(txHas(thin("t0", MqttCmd::CODE_BAD_REQUEST).c_str()));
    ackReply();

    clearTx();
    ingestDirect("{\"id\":\"c0\",\"cmd\":\"cfg\",\"op\":\"get\"}");
    TEST_ASSERT_TRUE(txHas(thin("c0", MqttCmd::CODE_BAD_REQUEST).c_str()));
    ackReply();

    clearTx();
    ingestDirect("{\"id\":\"u0\",\"cmd\":\"set\",\"name\":\"bogus\",\"enabled\":true}");
    TEST_ASSERT_TRUE(txHas(thin("u0", MqttCmd::CODE_BAD_REQUEST).c_str()));
    ackReply();

    TEST_ASSERT_EQUAL_INT(0, g_starts);
}

static void test_validate_args_matrix() {
    MqttCmdErr err = MqttCmdErr::None;
    MqttCommand c;

    c = MqttCommand{};
    TEST_ASSERT_FALSE(MqttClientTestAccess::validate(*g_mqtt, c, err));
    TEST_ASSERT_EQUAL_INT((int)MqttCmdErr::Args, (int)err);

    c = MqttCommand{};
    strcpy(c.id, "x");
    c.kind = MqttCommandKind::Run;
    c.programId = 0;
    TEST_ASSERT_FALSE(MqttClientTestAccess::validate(*g_mqtt, c, err));
    TEST_ASSERT_EQUAL_INT((int)MqttCmdErr::Args, (int)err);
    c.programId = 1;
    TEST_ASSERT_TRUE(MqttClientTestAccess::validate(*g_mqtt, c, err));

    const MqttCommandKind simpleKinds[] = {
        MqttCommandKind::Stop, MqttCommandKind::List, MqttCommandKind::Status,
        MqttCommandKind::Seq, MqttCommandKind::HwMap, MqttCommandKind::TrigMap,
        MqttCommandKind::Reboot,
    };
    for (MqttCommandKind kind : simpleKinds) {
        c = MqttCommand{};
        strcpy(c.id, "x");
        c.kind = kind;
        TEST_ASSERT_TRUE(MqttClientTestAccess::validate(*g_mqtt, c, err));
        TEST_ASSERT_EQUAL_INT((int)MqttCmdErr::None, (int)err);
    }

    c = MqttCommand{};
    strcpy(c.id, "x");
    c.kind = MqttCommandKind::Set;
    c.setName = MqttSetName::None;
    c.hasEnabled = true;
    TEST_ASSERT_FALSE(MqttClientTestAccess::validate(*g_mqtt, c, err));
    TEST_ASSERT_EQUAL_INT((int)MqttCmdErr::Args, (int)err);

    c.setName = MqttSetName::Thermostat;
    c.hasEnabled = false;
    TEST_ASSERT_FALSE(MqttClientTestAccess::validate(*g_mqtt, c, err));
    c.hasEnabled = true;
    TEST_ASSERT_TRUE(MqttClientTestAccess::validate(*g_mqtt, c, err));

    c.setName = MqttSetName::Input;
    c.ref = 0;
    TEST_ASSERT_FALSE(MqttClientTestAccess::validate(*g_mqtt, c, err));
    c.ref = 1;
    TEST_ASSERT_TRUE(MqttClientTestAccess::validate(*g_mqtt, c, err));

    c.setName = MqttSetName::Trigger;
    c.ref = 0;
    TEST_ASSERT_FALSE(MqttClientTestAccess::validate(*g_mqtt, c, err));
    c.setName = MqttSetName::TempTrigger;
    TEST_ASSERT_FALSE(MqttClientTestAccess::validate(*g_mqtt, c, err));

    c = MqttCommand{};
    strcpy(c.id, "x");
    c.kind = MqttCommandKind::SetTime;
    c.hasEpoch = false;
    TEST_ASSERT_FALSE(MqttClientTestAccess::validate(*g_mqtt, c, err));
    c.hasEpoch = true;
    c.epoch = 123;
    TEST_ASSERT_FALSE(MqttClientTestAccess::validate(*g_mqtt, c, err));
    c.epoch = 1700000000u;
    TEST_ASSERT_TRUE(MqttClientTestAccess::validate(*g_mqtt, c, err));

    const MqttCommandKind debugKinds[] = {
        MqttCommandKind::Cfg, MqttCommandKind::Prg, MqttCommandKind::ModemReboot,
    };
    for (MqttCommandKind kind : debugKinds) {
        c = MqttCommand{};
        strcpy(c.id, "x");
        c.kind = kind;
        TEST_ASSERT_FALSE(MqttClientTestAccess::validate(*g_mqtt, c, err));
        TEST_ASSERT_EQUAL_INT((int)MqttCmdErr::Unknown, (int)err);
    }

    c = MqttCommand{};
    strcpy(c.id, "x");
    c.kind = static_cast<MqttCommandKind>(255);
    TEST_ASSERT_FALSE(MqttClientTestAccess::validate(*g_mqtt, c, err));
    TEST_ASSERT_EQUAL_INT((int)MqttCmdErr::Unknown, (int)err);
}

static void test_id_ring_replay_and_no_slot() {
    acceptRun("r1", 1);
    clearTx();
    runCmd("r1", 1);
    TEST_ASSERT_TRUE(txHas(thin("r1", MqttCmd::CODE_ACCEPTED).c_str()));
    ackReply();
    TEST_ASSERT_EQUAL_INT(0, g_starts);

    dispatch();
    TEST_ASSERT_EQUAL_INT(1, g_starts);
    TEST_ASSERT_TRUE(MqttClientTestAccess::activeIs(*g_mqtt, "r1"));

    ProgramExecutorTestFlags::set(false, false);
    clearTx();
    g_mqtt->onProgramLifecycle(1, true);
    MqttClientTestAccess::tick(*g_mqtt);
    TEST_ASSERT_TRUE(txHas(thin("r1", MqttCmd::CODE_OK).c_str()));
    ackReply();
    TEST_ASSERT_FALSE(MqttClientTestAccess::inFlight(*g_mqtt, "r1"));
    TEST_ASSERT_EQUAL_UINT16(MqttCmd::CODE_OK, MqttClientTestAccess::ringCode(*g_mqtt, "r1"));

    clearTx();
    runCmd("r1", 1);
    TEST_ASSERT_TRUE(txHas(thin("r1", MqttCmd::CODE_OK).c_str()));
    ackReply();
    TEST_ASSERT_EQUAL_INT(1, g_starts);

    uint16_t code = 0;
    bool inFlight = false;
    bool noSlot = false;
    for (int i = 0; i < MqttCmd::ID_RING_DEPTH; i++) {
        char id[8];
        snprintf(id, sizeof(id), "n%d", i);
        TEST_ASSERT_TRUE(MqttClientTestAccess::reserve(*g_mqtt, id, &code, &inFlight, &noSlot));
    }
    TEST_ASSERT_FALSE(MqttClientTestAccess::reserve(*g_mqtt, "n16", &code, &inFlight, &noSlot));
    TEST_ASSERT_TRUE(noSlot);

    clearTx();
    runCmd("n16", 1);
    TEST_ASSERT_TRUE(txHas(thin("n16", MqttCmd::CODE_UNAVAILABLE).c_str()));
    ackReply();

    MqttClientTestAccess::release(*g_mqtt, "n0");
    TEST_ASSERT_TRUE(MqttClientTestAccess::reserve(*g_mqtt, "n16", &code, &inFlight, &noSlot));
    TEST_ASSERT_FALSE(noSlot);
}

static void test_stage_reply_queue_and_flush() {
    g_mqtt->setCtrlPlaneBusy([](void*) { return true; }, nullptr);
    TEST_ASSERT_TRUE(MqttClientTestAccess::stageThin(*g_mqtt, "q1", MqttCmd::CODE_ACCEPTED));
    TEST_ASSERT_TRUE(MqttClientTestAccess::stageStatus(*g_mqtt, "q2", MqttCmd::CODE_OK, 7));
    TEST_ASSERT_TRUE(MqttClientTestAccess::stageList(*g_mqtt, "q3", MqttCmd::CODE_OK));
    TEST_ASSERT_TRUE(MqttClientTestAccess::stageHwMap(*g_mqtt, "q4", MqttCmd::CODE_OK));
    TEST_ASSERT_FALSE(MqttClientTestAccess::stageTrigMap(*g_mqtt, "q5", MqttCmd::CODE_OK));
    TEST_ASSERT_EQUAL_UINT8(4, MqttClientTestAccess::pendingCount(*g_mqtt));

    g_mqtt->setCtrlPlaneBusy(nullptr, nullptr);
    clearTx();
    MqttClientTestAccess::flush(*g_mqtt);
    TEST_ASSERT_EQUAL_UINT8(3, MqttClientTestAccess::pendingCount(*g_mqtt));
    MqttClientTestAccess::tick(*g_mqtt);
    TEST_ASSERT_TRUE(txHas(thin("q1", MqttCmd::CODE_ACCEPTED).c_str()));
    ackReply();

    MqttClientTestAccess::flush(*g_mqtt);
    TEST_ASSERT_EQUAL_UINT8(2, MqttClientTestAccess::pendingCount(*g_mqtt));
    MqttClientTestAccess::tick(*g_mqtt);
    TEST_ASSERT_TRUE(txHas(thinSeq("q2", MqttCmd::CODE_OK, 7).c_str()));
    ackReply();

    MqttClientTestAccess::flush(*g_mqtt);
    TEST_ASSERT_EQUAL_UINT8(1, MqttClientTestAccess::pendingCount(*g_mqtt));
    MqttClientTestAccess::tick(*g_mqtt);
    TEST_ASSERT_TRUE(txHas(thin("q3", MqttCmd::CODE_UNPROCESSABLE).c_str()));
    ackReply();

    MqttClientTestAccess::flush(*g_mqtt);
    TEST_ASSERT_EQUAL_UINT8(0, MqttClientTestAccess::pendingCount(*g_mqtt));
    MqttClientTestAccess::tick(*g_mqtt);
    TEST_ASSERT_TRUE(txHas(thin("q4", MqttCmd::CODE_UNPROCESSABLE).c_str()));
    ackReply();

    clearTx();
    TEST_ASSERT_TRUE(MqttClientTestAccess::stageTrigMap(*g_mqtt, "q5", MqttCmd::CODE_OK));
    MqttClientTestAccess::tick(*g_mqtt);
    TEST_ASSERT_TRUE(txHas(thin("q5", MqttCmd::CODE_UNPROCESSABLE).c_str()));
    ackReply();
}

static void test_dispatch_maps_and_status() {
    clearTx();
    ingest("{\"id\":\"l1\",\"cmd\":\"prglist\"}");
    TEST_ASSERT_TRUE(txHas(thin("l1", MqttCmd::CODE_ACCEPTED).c_str()));
    ackReply();
    clearTx();
    dispatch();
    TEST_ASSERT_TRUE(txHas(thin("l1", MqttCmd::CODE_UNPROCESSABLE).c_str()));
    ackReply();

    clearTx();
    ingest("{\"id\":\"h1\",\"cmd\":\"hwmap\"}");
    TEST_ASSERT_TRUE(txHas(thin("h1", MqttCmd::CODE_ACCEPTED).c_str()));
    ackReply();
    clearTx();
    dispatch();
    TEST_ASSERT_TRUE(txHas(thin("h1", MqttCmd::CODE_UNPROCESSABLE).c_str()));
    ackReply();

    clearTx();
    ingest("{\"id\":\"g1\",\"cmd\":\"trigmap\"}");
    TEST_ASSERT_TRUE(txHas(thin("g1", MqttCmd::CODE_ACCEPTED).c_str()));
    ackReply();
    clearTx();
    dispatch();
    TEST_ASSERT_TRUE(txHas(thin("g1", MqttCmd::CODE_UNPROCESSABLE).c_str()));
    ackReply();

    clearTx();
    ingest("{\"id\":\"st1\",\"cmd\":\"status\"}");
    TEST_ASSERT_TRUE(txHas(thin("st1", MqttCmd::CODE_ACCEPTED).c_str()));
    ackReply();
    clearTx();
    dispatch();
    TEST_ASSERT_TRUE(txHas(thin("st1", MqttCmd::CODE_UNAVAILABLE).c_str()));
    ackReply();

    MqttClientTestProbe::programsBodyOk = true;
    MqttClientTestProbe::hwMapBodyOk = true;
    MqttClientTestProbe::trigMapBodyOk = true;
    MqttClientTestProbe::statusOk = true;
    MqttClientTestAccess::setStatusSeq(*g_mqtt, true, 5);

    clearTx();
    ingest("{\"id\":\"l2\",\"cmd\":\"prglist\"}");
    ackReply();
    clearTx();
    dispatch();
    TEST_ASSERT_TRUE(txHas(thin("l2", MqttCmd::CODE_OK).c_str()));
    ackReply();

    clearTx();
    ingest("{\"id\":\"h2\",\"cmd\":\"hwmap\"}");
    ackReply();
    clearTx();
    dispatch();
    TEST_ASSERT_TRUE(txHas(thin("h2", MqttCmd::CODE_OK).c_str()));
    ackReply();

    clearTx();
    ingest("{\"id\":\"g2\",\"cmd\":\"trigmap\"}");
    ackReply();
    clearTx();
    dispatch();
    TEST_ASSERT_TRUE(txHas(thin("g2", MqttCmd::CODE_OK).c_str()));
    ackReply();

    clearTx();
    ingest("{\"id\":\"st2\",\"cmd\":\"status\"}");
    ackReply();
    clearTx();
    dispatch();
    TEST_ASSERT_TRUE(txHas(thinSeq("st2", MqttCmd::CODE_OK, 5).c_str()));
    ackReply();

    MqttClientTestAccess::setDeliveredSeq(*g_mqtt, true, 9);
    clearTx();
    ingest("{\"id\":\"sq1\",\"cmd\":\"seq\"}");
    ackReply();
    clearTx();
    dispatch();
    TEST_ASSERT_TRUE(txHas(thinSeq("sq1", MqttCmd::CODE_OK, 9).c_str()));
    ackReply();
}

static void test_dispatch_set_commands() {
    auto runSet = [&](const char* json, const char* id, unsigned code) {
        clearTx();
        ingest(json);
        TEST_ASSERT_TRUE(txHas(thin(id, MqttCmd::CODE_ACCEPTED).c_str()));
        ackReply();
        clearTx();
        dispatch();
        TEST_ASSERT_TRUE(txHas(thin(id, code).c_str()));
        ackReply();
    };

    g_set.reset();
    runSet("{\"id\":\"th1\",\"cmd\":\"set\",\"name\":\"thermostat\",\"enabled\":true}",
           "th1", MqttCmd::CODE_OK);
    TEST_ASSERT_EQUAL_INT(1, g_set.calls);
    TEST_ASSERT_EQUAL_INT(1, g_set.which);
    TEST_ASSERT_TRUE(g_set.enabled);

    g_set.reset();
    runSet("{\"id\":\"bs1\",\"cmd\":\"set\",\"name\":\"battery_saver\",\"enabled\":false}",
           "bs1", MqttCmd::CODE_OK);
    TEST_ASSERT_EQUAL_INT(2, g_set.which);
    TEST_ASSERT_FALSE(g_set.enabled);

    g_set.reset();
    runSet("{\"id\":\"in1\",\"cmd\":\"set\",\"name\":\"input\",\"ref\":2,\"enabled\":true}",
           "in1", MqttCmd::CODE_OK);
    TEST_ASSERT_EQUAL_INT(3, g_set.which);
    TEST_ASSERT_EQUAL_UINT16(2, g_set.ref);
    TEST_ASSERT_TRUE(g_set.enabled);

    g_set.reset();
    runSet("{\"id\":\"tr1\",\"cmd\":\"set\",\"name\":\"trigger\",\"ref\":3,\"enabled\":false}",
           "tr1", MqttCmd::CODE_OK);
    TEST_ASSERT_EQUAL_INT(4, g_set.which);
    TEST_ASSERT_EQUAL_UINT16(3, g_set.ref);
    TEST_ASSERT_FALSE(g_set.enabled);

    g_set.reset();
    runSet("{\"id\":\"tt1\",\"cmd\":\"set\",\"name\":\"temp_trigger\",\"ref\":4,\"enabled\":true}",
           "tt1", MqttCmd::CODE_OK);
    TEST_ASSERT_EQUAL_INT(5, g_set.which);
    TEST_ASSERT_EQUAL_UINT16(4, g_set.ref);
    TEST_ASSERT_TRUE(g_set.enabled);

    g_set.reset();
    runSet("{\"id\":\"wa1\",\"cmd\":\"set\",\"name\":\"wifi_ap\",\"enabled\":true}",
           "wa1", MqttCmd::CODE_OK);
    TEST_ASSERT_EQUAL_INT(6, g_set.which);
    TEST_ASSERT_TRUE(g_set.enabled);

    g_set.reset();
    g_set.result = false;
    runSet("{\"id\":\"in2\",\"cmd\":\"set\",\"name\":\"input\",\"ref\":2,\"enabled\":true}",
           "in2", MqttCmd::CODE_NOT_FOUND);
    g_set.reset();

    g_ports.control.setThermostat = nullptr;
    runSet("{\"id\":\"th2\",\"cmd\":\"set\",\"name\":\"thermostat\",\"enabled\":true}",
           "th2", MqttCmd::CODE_UNPROCESSABLE);
    g_ports.control.setThermostat = setThermostatCb;

    g_mqtt->setAppPorts(nullptr);
    runSet("{\"id\":\"bs2\",\"cmd\":\"set\",\"name\":\"battery_saver\",\"enabled\":true}",
           "bs2", MqttCmd::CODE_UNPROCESSABLE);
    g_mqtt->setAppPorts(&g_ports);

    clearTx();
    ingest("{\"id\":\"u1\",\"cmd\":\"set\",\"name\":\"bogus\",\"enabled\":true}");
    TEST_ASSERT_TRUE(txHas(thin("u1", MqttCmd::CODE_BAD_REQUEST).c_str()));
    ackReply();
}

static void test_dispatch_stop_run_failure_settime_reboot() {
    g_ports.control.startProgram = startProgramFail;
    g_starts = 0;
    clearTx();
    ingest("{\"id\":\"f1\",\"cmd\":\"run\",\"program\":1}");
    TEST_ASSERT_TRUE(txHas(thin("f1", MqttCmd::CODE_ACCEPTED).c_str()));
    ackReply();
    clearTx();
    dispatch();
    TEST_ASSERT_TRUE(txHas(thin("f1", MqttCmd::CODE_UNPROCESSABLE).c_str()));
    ackReply();
    TEST_ASSERT_EQUAL_INT(1, g_starts);
    TEST_ASSERT_FALSE(MqttClientTestAccess::inFlight(*g_mqtt, "f1"));
    TEST_ASSERT_EQUAL_UINT16(MqttCmd::CODE_UNPROCESSABLE, MqttClientTestAccess::ringCode(*g_mqtt, "f1"));
    g_ports.control.startProgram = startProgram;

    g_starts = 0;
    acceptRun("run1", 1);
    dispatch();
    TEST_ASSERT_EQUAL_INT(1, g_starts);
    TEST_ASSERT_TRUE(MqttClientTestAccess::activeIs(*g_mqtt, "run1"));

    clearTx();
    ingest("{\"id\":\"sp1\",\"cmd\":\"stop\"}");
    TEST_ASSERT_TRUE(txHas(thin("sp1", MqttCmd::CODE_ACCEPTED).c_str()));
    ackReply();
    clearTx();
    dispatch();
    TEST_ASSERT_EQUAL_INT(1, g_stops);
    TEST_ASSERT_FALSE(MqttClientTestAccess::activeIs(*g_mqtt, "run1"));
    TEST_ASSERT_TRUE(txHas(thin("sp1", MqttCmd::CODE_OK).c_str()));
    ackReply();

    clearTx();
    ingest("{\"id\":\"sp2\",\"cmd\":\"stop\"}");
    ackReply();
    clearTx();
    dispatch();
    TEST_ASSERT_EQUAL_INT(2, g_stops);
    TEST_ASSERT_TRUE(txHas(thin("sp2", MqttCmd::CODE_OK).c_str()));
    ackReply();

    clearTx();
    ingest("{\"id\":\"tm1\",\"cmd\":\"set_time\",\"epoch\":1700000000}");
    ackReply();
    clearTx();
    dispatch();
    TEST_ASSERT_TRUE(txHas(thin("tm1", MqttCmd::CODE_OK).c_str()));
    ackReply();

    clearTx();
    ingest("{\"id\":\"rb1\",\"cmd\":\"reboot\"}");
    ackReply();
    clearTx();
    dispatch();
    TEST_ASSERT_TRUE(g_net->tx.empty());
}

static void test_program_lifecycle_replies() {
    acceptRun("act1", 1);
    dispatch();
    ProgramExecutorTestFlags::set(false, false);
    clearTx();
    g_mqtt->onProgramLifecycle(1, true);
    MqttClientTestAccess::tick(*g_mqtt);
    TEST_ASSERT_TRUE(txHas(thin("act1", MqttCmd::CODE_OK).c_str()));
    ackReply();
    TEST_ASSERT_FALSE(MqttClientTestAccess::activeIs(*g_mqtt, "act1"));
    TEST_ASSERT_EQUAL_UINT16(MqttCmd::CODE_OK, MqttClientTestAccess::ringCode(*g_mqtt, "act1"));

    clearTx();
    g_mqtt->onProgramLifecycle(1, true);
    MqttClientTestAccess::tick(*g_mqtt);
    TEST_ASSERT_TRUE(g_net->tx.empty());

    clearTx();
    MqttClientTestAccess::replyFinal(*g_mqtt, nullptr, true);
    MqttClientTestAccess::replyFinal(*g_mqtt, "", true);
    MqttClientTestAccess::tick(*g_mqtt);
    TEST_ASSERT_TRUE(g_net->tx.empty());
    MqttClient::onProgramLifecycleThunk(nullptr, 1, true);
    MqttClient::onProgramLifecycleThunk(g_mqtt, 99, true);

    acceptRun("act2", 1);
    dispatch();
    ProgramExecutorTestFlags::set(false, false);
    clearTx();
    g_mqtt->onProgramLifecycle(1, false);
    MqttClientTestAccess::tick(*g_mqtt);
    TEST_ASSERT_TRUE(txHas(thin("act2", MqttCmd::CODE_INTERNAL).c_str()));
    ackReply();
}

static void test_publish_thin_reply_queue_guard() {
    MqttClientTestAccess::setTopicReply(*g_mqtt, "");
    clearTx();
    TEST_ASSERT_FALSE(MqttClientTestAccess::publishThin(*g_mqtt, "p1", MqttCmd::CODE_OK));
    TEST_ASSERT_TRUE(MqttClientTestAccess::stageThin(*g_mqtt, "p1", MqttCmd::CODE_OK));
    TEST_ASSERT_EQUAL_UINT8(1, MqttClientTestAccess::pendingCount(*g_mqtt));
    MqttClientTestAccess::flush(*g_mqtt);
    TEST_ASSERT_EQUAL_UINT8(1, MqttClientTestAccess::pendingCount(*g_mqtt));

    MqttClientTestAccess::setTopicReply(*g_mqtt, "dev/reply");
    MqttClientTestAccess::flush(*g_mqtt);
    TEST_ASSERT_EQUAL_UINT8(0, MqttClientTestAccess::pendingCount(*g_mqtt));
    MqttClientTestAccess::tick(*g_mqtt);
    TEST_ASSERT_TRUE(txHas(thin("p1", MqttCmd::CODE_OK).c_str()));
    TEST_ASSERT_TRUE(MqttClientTestAccess::ctrlBlocked(*g_mqtt));
    ackReply();
    TEST_ASSERT_FALSE(MqttClientTestAccess::ctrlBlocked(*g_mqtt));
}

static void test_flush_pending_body_success() {
    g_mqtt->setCtrlPlaneBusy([](void*) { return true; }, nullptr);
    TEST_ASSERT_TRUE(MqttClientTestAccess::stageList(*g_mqtt, "fl1", MqttCmd::CODE_OK));
    TEST_ASSERT_TRUE(MqttClientTestAccess::stageHwMap(*g_mqtt, "fl2", MqttCmd::CODE_OK));
    TEST_ASSERT_TRUE(MqttClientTestAccess::stageTrigMap(*g_mqtt, "fl3", MqttCmd::CODE_OK));
    g_mqtt->setCtrlPlaneBusy(nullptr, nullptr);
    MqttClientTestProbe::programsBodyOk = true;
    MqttClientTestProbe::hwMapBodyOk = true;
    MqttClientTestProbe::trigMapBodyOk = true;

    clearTx();
    MqttClientTestAccess::flush(*g_mqtt);
    MqttClientTestAccess::tick(*g_mqtt);
    TEST_ASSERT_TRUE(txHas(thin("fl1", MqttCmd::CODE_OK).c_str()));
    ackReply();

    MqttClientTestAccess::flush(*g_mqtt);
    MqttClientTestAccess::tick(*g_mqtt);
    TEST_ASSERT_TRUE(txHas(thin("fl2", MqttCmd::CODE_OK).c_str()));
    ackReply();

    MqttClientTestAccess::flush(*g_mqtt);
    MqttClientTestAccess::tick(*g_mqtt);
    TEST_ASSERT_TRUE(txHas(thin("fl3", MqttCmd::CODE_OK).c_str()));
    ackReply();
    TEST_ASSERT_EQUAL_UINT8(0, MqttClientTestAccess::pendingCount(*g_mqtt));
}

static void test_drain_busy_and_clear_helpers() {
    acceptRun("q1", 1);
    TEST_ASSERT_EQUAL_UINT8(1, MqttClientTestAccess::inboundCount(*g_mqtt));
    MqttClientTestAccess::setCmdBusy(*g_mqtt, true);
    MqttClientTestAccess::drain(*g_mqtt);
    TEST_ASSERT_EQUAL_UINT8(1, MqttClientTestAccess::inboundCount(*g_mqtt));
    MqttClientTestAccess::setCmdBusy(*g_mqtt, false);
    MqttClientTestAccess::drain(*g_mqtt);
    TEST_ASSERT_EQUAL_UINT8(0, MqttClientTestAccess::inboundCount(*g_mqtt));
    TEST_ASSERT_EQUAL_INT(1, g_starts);

    MqttClientTestAccess::clearPending(*g_mqtt);
    MqttClientTestAccess::clearInbound(*g_mqtt);
    MqttClientTestAccess::clearIdRing(*g_mqtt);
    TEST_ASSERT_EQUAL_UINT8(0, MqttClientTestAccess::pendingCount(*g_mqtt));
    TEST_ASSERT_EQUAL_UINT8(0, MqttClientTestAccess::inboundCount(*g_mqtt));
    TEST_ASSERT_FALSE(MqttClientTestAccess::ringUsed(*g_mqtt, "q1"));
}

static void test_lifecycle_preempted_slot_replies_both_ids() {
    acceptRun("old2", 2);
    dispatch();
    acceptRun("mid3", 3);
    dispatch();
    TEST_ASSERT_TRUE(MqttClientTestAccess::activeIs(*g_mqtt, "mid3"));

    clearTx();
    g_mqtt->onProgramLifecycle(3, true);
    MqttClientTestAccess::tick(*g_mqtt);
    TEST_ASSERT_TRUE(txHas(thin("old2", MqttCmd::CODE_INTERNAL).c_str()));
    ackReply();

    MqttClientTestAccess::flush(*g_mqtt);
    MqttClientTestAccess::tick(*g_mqtt);
    TEST_ASSERT_TRUE(txHas(thin("mid3", MqttCmd::CODE_OK).c_str()));
    ackReply();
    TEST_ASSERT_FALSE(MqttClientTestAccess::activeIs(*g_mqtt, "mid3"));
}

static void test_second_preemption_and_stop_preempted() {
    acceptRun("old2", 2);
    dispatch();
    acceptRun("mid3", 3);
    dispatch();
    acceptRun("new4", 4);
    dispatch();
    TEST_ASSERT_TRUE(MqttClientTestAccess::activeIs(*g_mqtt, "new4"));

    MqttClientTestAccess::tick(*g_mqtt);
    TEST_ASSERT_TRUE(txHas(thin("old2", MqttCmd::CODE_INTERNAL).c_str()));
    ackReply();

    clearTx();
    ingest("{\"id\":\"sp3\",\"cmd\":\"stop\"}");
    ackReply();
    clearTx();
    dispatch();
    MqttClientTestAccess::tick(*g_mqtt);
    TEST_ASSERT_TRUE(txHas(thin("mid3", MqttCmd::CODE_INTERNAL).c_str()));
    ackReply();

    MqttClientTestAccess::flush(*g_mqtt);
    MqttClientTestAccess::tick(*g_mqtt);
    TEST_ASSERT_TRUE(txHas(thin("sp3", MqttCmd::CODE_OK).c_str()));
    ackReply();
}

static void test_started_without_executor_run_replies_preempted() {
    g_ports.control.startProgram = startProgramNoRun;
    acceptRun("old2", 2);
    dispatch();
    acceptRun("mid3", 3);
    dispatch();

    MqttClientTestAccess::tick(*g_mqtt);
    TEST_ASSERT_TRUE(txHas(thin("old2", MqttCmd::CODE_INTERNAL).c_str()));
    ackReply();
    TEST_ASSERT_TRUE(MqttClientTestAccess::activeIs(*g_mqtt, "mid3"));
}

static void test_dispatch_default_kinds() {
    MqttCommand c;
    strcpy(c.id, "sd");
    c.kind = MqttCommandKind::Set;
    c.setName = static_cast<MqttSetName>(255);
    c.hasEnabled = true;
    clearTx();
    MqttClientTestAccess::dispatch(*g_mqtt, c);
    MqttClientTestAccess::tick(*g_mqtt);
    TEST_ASSERT_TRUE(txHas(thin("sd", MqttCmd::CODE_BAD_REQUEST).c_str()));
    ackReply();

    c = MqttCommand{};
    strcpy(c.id, "ud");
    c.kind = static_cast<MqttCommandKind>(255);
    clearTx();
    MqttClientTestAccess::dispatch(*g_mqtt, c);
    MqttClientTestAccess::tick(*g_mqtt);
    TEST_ASSERT_TRUE(txHas(thin("ud", MqttCmd::CODE_BAD_REQUEST).c_str()));
    ackReply();
}

static void test_thin_failure_and_stage_queue_full() {
    MqttClientTestAccess::setTopicReply(*g_mqtt, "");
    g_mqtt->setCtrlPlaneBusy([](void*) { return true; }, nullptr);
    for (int i = 0; i < MqttCmd::PENDING_REPLY_DEPTH; i++) {
        char id[8];
        snprintf(id, sizeof(id), "p%d", i);
        TEST_ASSERT_TRUE(MqttClientTestAccess::stageThin(*g_mqtt, id, MqttCmd::CODE_OK));
    }
    g_mqtt->setCtrlPlaneBusy(nullptr, nullptr);
    TEST_ASSERT_FALSE(MqttClientTestAccess::stageThin(*g_mqtt, "p5", MqttCmd::CODE_OK));
    TEST_ASSERT_EQUAL_UINT8(MqttCmd::PENDING_REPLY_DEPTH, MqttClientTestAccess::pendingCount(*g_mqtt));

    MqttClientTestAccess::setTopicReply(*g_mqtt, "dev/reply");
    for (int i = 0; i < MqttCmd::PENDING_REPLY_DEPTH; i++) {
        char id[8];
        snprintf(id, sizeof(id), "p%d", i);
        MqttClientTestAccess::flush(*g_mqtt);
        MqttClientTestAccess::tick(*g_mqtt);
        TEST_ASSERT_TRUE(txHas(thin(id, MqttCmd::CODE_OK).c_str()));
        ackReply();
    }
    TEST_ASSERT_EQUAL_UINT8(0, MqttClientTestAccess::pendingCount(*g_mqtt));

    MqttClientTestAccess::fsm(*g_mqtt).abortLocal("test");
    TEST_ASSERT_FALSE(MqttClientTestAccess::publishThin(*g_mqtt, "z", MqttCmd::CODE_OK));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_preempt_run_final_reply_uses_old_id);
    RUN_TEST(test_failed_stage_ack_releases_id_ring);
    RUN_TEST(test_full_inbound_releases_id_ring);
    RUN_TEST(test_run_during_starter_handoff_preempts);
    RUN_TEST(test_disconnect_publishes_online_false_once);
    RUN_TEST(test_handle_publish_guards);
    RUN_TEST(test_ingress_parse_and_validation_acks);
    RUN_TEST(test_validate_args_matrix);
    RUN_TEST(test_id_ring_replay_and_no_slot);
    RUN_TEST(test_stage_reply_queue_and_flush);
    RUN_TEST(test_dispatch_maps_and_status);
    RUN_TEST(test_dispatch_set_commands);
    RUN_TEST(test_dispatch_stop_run_failure_settime_reboot);
    RUN_TEST(test_program_lifecycle_replies);
    RUN_TEST(test_publish_thin_reply_queue_guard);
    RUN_TEST(test_flush_pending_body_success);
    RUN_TEST(test_drain_busy_and_clear_helpers);
    RUN_TEST(test_lifecycle_preempted_slot_replies_both_ids);
    RUN_TEST(test_second_preemption_and_stop_preempted);
    RUN_TEST(test_started_without_executor_run_replies_preempted);
    RUN_TEST(test_dispatch_default_kinds);
    RUN_TEST(test_thin_failure_and_stage_queue_full);
    return UNITY_END();
}
