#include <unity.h>

#include <stdio.h>
#include <string.h>

#include "LogSink.h"
#include "common/Constants.h"
#include "modem/AtSession.h"
#include "modem/ModemUart.h"
#include "modem/Sim800TcpTransport.h"

namespace {

HardwareSerial g_serial;
ModemUart g_uart(g_serial);
AtSession g_at(g_uart);
Sim800TcpTransport g_tcp(g_at);

constexpr uint8_t kOk = (uint8_t)AtSession::Expect::Ok;

void onLine(void*, const char* line) {
    g_at.onLine(line);
    g_tcp.onLine(line);
}

void onByte(void*, char c) {
    // Как в GsmController: в data mode AtSession не должен видеть бинарную нагрузку.
    if (!g_uart.isDataMode()) g_at.onByte(c);
    g_tcp.onByte(c);
}

void resetAll() {
    g_at.reset();
    g_tcp.reset();
    g_uart.setDataMode(false);
    g_uart.clearPartialLine();
    g_uart.flushInput();
    g_serial.clearTx();
}

void pump() {
    g_tcp.tick((uint32_t)millis());
}

void feedLine(const char* s) {
    g_serial.injectRx(s);
    g_uart.pollRx();
}

/// Прямая подача байтов в TCP-транспорт: +IPD удобнее проверять без кадрирования UART.
void feedTcp(const char* s) {
    for (size_t i = 0; s[i]; ++i) g_tcp.onByte(s[i]);
}

AtSession::Request req(const char* cmd, uint8_t expect = kOk, uint32_t timeoutMs = 1000) {
    AtSession::Request r{};
    r.cmd = cmd;
    r.expectMask = expect;
    r.timeoutMs = timeoutMs;
    return r;
}

AtSession::Result result(const char* tag, bool ok = false, bool error = false, bool timedOut = false,
                         bool gotPrompt = false) {
    AtSession::Result r{};
    r.tag = tag;
    r.ok = ok;
    r.error = error;
    r.timedOut = timedOut;
    r.gotPrompt = gotPrompt;
    return r;
}

bool takeAndConsume() {
    if (!g_at.hasResult()) return false;
    const AtSession::Result r = g_at.takeResult();
    return g_tcp.consumeAtResult(r);
}

void fillNormal(uint8_t n) {
    for (uint8_t i = 0; i < n; ++i) TEST_ASSERT_TRUE(g_at.enqueue(req("AT+NOOP")));
}

void fillHigh(uint8_t n) {
    for (uint8_t i = 0; i < n; ++i) TEST_ASSERT_TRUE(g_at.enqueueHigh(req("AT+NOOP")));
}

/// Полный путь первого подключения: CIPSHUT → CIPRXGET/CIPHEAD/CIPMUX → CIPSTART → CONNECT OK.
void connectEstablished() {
    resetAll();
    TEST_ASSERT_TRUE(g_tcp.connectStart("broker", 1883));
    TEST_ASSERT_TRUE(g_tcp.isConnecting());
    pump();
    TEST_ASSERT_EQUAL_STRING("AT+CIPSHUT\r\n", g_serial.tx());
    g_serial.clearTx();
    feedLine("SHUT OK\r\n");
    TEST_ASSERT_TRUE(takeAndConsume());

    pump();
    TEST_ASSERT_EQUAL_STRING("AT+CIPRXGET=0\r\n", g_serial.tx());
    g_serial.clearTx();
    feedLine("OK\r\n");
    TEST_ASSERT_TRUE(takeAndConsume());

    pump();
    TEST_ASSERT_EQUAL_STRING("AT+CIPHEAD=1\r\n", g_serial.tx());
    g_serial.clearTx();
    feedLine("OK\r\n");
    TEST_ASSERT_TRUE(takeAndConsume());

    pump();
    TEST_ASSERT_EQUAL_STRING("AT+CIPMUX=0\r\n", g_serial.tx());
    g_serial.clearTx();
    feedLine("OK\r\n");
    TEST_ASSERT_TRUE(takeAndConsume());

    pump();
    TEST_ASSERT_EQUAL_STRING("AT+CIPSTART=\"TCP\",\"broker\",1883\r\n", g_serial.tx());
    g_serial.clearTx();
    feedLine("OK\r\n");
    TEST_ASSERT_TRUE(takeAndConsume());

    feedLine("CONNECT OK\r\n");
    TEST_ASSERT_TRUE(g_tcp.isConnected());
    TEST_ASSERT_FALSE(g_tcp.isConnecting());
    TEST_ASSERT_FALSE(g_tcp.isTcpEpochBusy());
}

} // пространство имён

void setUp() {
    test_clock::set(1000);
    g_uart.setLineHandler(onLine, nullptr);
    g_uart.setByteHandler(onByte, nullptr);
    resetAll();
    test_log::clear();
}

void tearDown() {}

static void test_reset_clears_all_public_state_and_forensics() {
    g_tcp.testSetConnected(true);
    const uint8_t data[] = "abc";
    TEST_ASSERT_EQUAL_UINT32(3, (uint32_t)g_tcp.write(data, 3));
    feedTcp("+IPD,2:xy");
    TEST_ASSERT_TRUE(g_tcp.available() > 0);
    TEST_ASSERT_TRUE(g_tcp.hasBufferedTx());

    g_tcp.reset();
    TEST_ASSERT_FALSE(g_tcp.isConnected());
    TEST_ASSERT_FALSE(g_tcp.isConnecting());
    TEST_ASSERT_FALSE(g_tcp.hasBufferedTx());
    TEST_ASSERT_FALSE(g_tcp.isTcpEpochBusy());
    TEST_ASSERT_EQUAL_INT(0, g_tcp.available());
    TEST_ASSERT_EQUAL_INT(-1, g_tcp.read());
    TEST_ASSERT_EQUAL_INT(-1, g_tcp.peek());
    TEST_ASSERT_FALSE(g_tcp.takeRxOverflow());
    TEST_ASSERT_FALSE(g_tcp.consumeNeedsBearerReattach());

    Sim800TcpTransport::RxForensic f;
    g_tcp.fillRxForensic(f);
    TEST_ASSERT_EQUAL_UINT8((uint8_t)sim800_lines::IpdFramer::State::Idle, f.ipState);
    TEST_ASSERT_EQUAL_UINT16(0, f.ipLen);
    TEST_ASSERT_EQUAL_UINT16(0, f.ipRead);
    TEST_ASSERT_EQUAL_UINT16(0, f.rxCount);
    TEST_ASSERT_FALSE(f.sendInProgress);
    TEST_ASSERT_FALSE(f.modemTxLocked);
    TEST_ASSERT_FALSE(f.connected);
    TEST_ASSERT_FALSE(f.ipConfigDone);

    g_tcp.logRxForensic("empty");
    TEST_ASSERT_TRUE(test_log::contains("RX parse (empty)"));
    g_tcp.logRxForensic(nullptr);
    TEST_ASSERT_TRUE(test_log::contains("RX parse (?)"));
}

static void test_connect_start_rejects_bad_host_and_busy_states() {
    TEST_ASSERT_FALSE(g_tcp.connectStart(nullptr, 1883));
    TEST_ASSERT_FALSE(g_tcp.connectStart("", 1883));
    TEST_ASSERT_FALSE(g_tcp.connectStart("bad\"host", 1883));
    TEST_ASSERT_FALSE(g_tcp.isConnecting());
    TEST_ASSERT_TRUE(test_log::contains("connectStart: bad host"));

    g_tcp.testSetConnected(true);
    TEST_ASSERT_FALSE(g_tcp.connectStart("broker", 1883));
    resetAll();

    g_tcp.testSetConnected(true);
    g_tcp.stop("close");
    TEST_ASSERT_FALSE(g_tcp.connectStart("broker", 1883));
    resetAll();

    g_tcp.onLine("CONNECT FAIL");
    TEST_ASSERT_FALSE(g_tcp.connectStart("broker", 1883));
    resetAll();

    TEST_ASSERT_TRUE(g_at.enqueue(req("AT+CSQ")));
    pump();
    TEST_ASSERT_TRUE(g_at.isBusy());
    TEST_ASSERT_FALSE(g_tcp.connectStart("broker", 1883));
    resetAll();

    TEST_ASSERT_TRUE(g_at.enqueue(req("AT+CSQ")));
    pump();
    feedLine("OK\r\n");
    TEST_ASSERT_TRUE(g_at.hasResult());
    TEST_ASSERT_FALSE(g_tcp.connectStart("broker", 1883));
    resetAll();

    const uint8_t one = 1;
    TEST_ASSERT_EQUAL_UINT32(1, (uint32_t)g_tcp.write(&one, 1));
    TEST_ASSERT_FALSE(g_tcp.connectStart("broker", 1883));
    resetAll();

    g_tcp.testSetConnected(true);
    TEST_ASSERT_EQUAL_UINT32(1, (uint32_t)g_tcp.write(&one, 1));
    TEST_ASSERT_TRUE(g_tcp.flushSend());
    TEST_ASSERT_FALSE(g_tcp.connectStart("broker", 1883)); // эпоха CIPSEND
    resetAll();

    fillNormal(Gsm::AT_QSIZE);
    TEST_ASSERT_FALSE(g_tcp.connectStart("broker", 1883));
    TEST_ASSERT_FALSE(g_tcp.isConnecting());
    TEST_ASSERT_TRUE(test_log::contains("connectStart not queued"));
}

static void test_connect_cooldown_and_stop_close() {
    resetAll();
    TEST_ASSERT_TRUE(g_tcp.connectStart("broker", 1883));
    g_at.reset(); // начальный CIPSHUT не должен мешать проверке CIPCLOSE
    g_tcp.stop("user");
    TEST_ASSERT_FALSE(g_tcp.isConnected());
    TEST_ASSERT_FALSE(g_tcp.isConnecting());
    TEST_ASSERT_TRUE(g_tcp.isTcpEpochBusy()); // CIPCLOSE ещё в очереди

    pump();
    TEST_ASSERT_EQUAL_STRING("AT+CIPCLOSE\r\n", g_serial.tx());
    g_serial.clearTx();
    feedLine("CLOSE OK\r\n");
    TEST_ASSERT_TRUE(takeAndConsume());
    TEST_ASSERT_FALSE(g_tcp.isTcpEpochBusy());

    TEST_ASSERT_FALSE(g_tcp.connectStart("broker", 1883)); // cooldown после stop()
    test_clock::advance(Sim800Tcp::CONNECT_RETRY_COOLDOWN_MS + 1);
    TEST_ASSERT_TRUE(g_tcp.connectStart("broker", 1883));
    TEST_ASSERT_TRUE(g_tcp.isConnecting());
    g_tcp.reset();
}

static void test_initial_connect_sequence_and_connected_urc() {
    connectEstablished();

    TEST_ASSERT_TRUE(test_log::contains("TCP connected"));
    Sim800TcpTransport::RxForensic f;
    g_tcp.fillRxForensic(f);
    TEST_ASSERT_TRUE(f.ipConfigDone);
    TEST_ASSERT_TRUE(f.connected);
    TEST_ASSERT_FALSE(f.sendInProgress);
    TEST_ASSERT_FALSE(f.modemTxLocked);
    TEST_ASSERT_EQUAL_INT(0, g_tcp.available());
}

static void test_warm_start_skips_cipshut_and_ip_config() {
    connectEstablished();
    g_tcp.stop("warm");
    pump();
    TEST_ASSERT_EQUAL_STRING("AT+CIPCLOSE\r\n", g_serial.tx());
    g_serial.clearTx();
    feedLine("CLOSE OK\r\n");
    TEST_ASSERT_TRUE(takeAndConsume());

    test_clock::advance(Sim800Tcp::CONNECT_RETRY_COOLDOWN_MS + 1);
    TEST_ASSERT_TRUE(g_tcp.connectStart("broker", 1883));
    pump();
    TEST_ASSERT_EQUAL_STRING("AT+CIPSTART=\"TCP\",\"broker\",1883\r\n", g_serial.tx());
    TEST_ASSERT_FALSE(strstr(g_serial.tx(), "CIPSHUT") != nullptr);
    g_serial.clearTx();
    feedLine("OK\r\n");
    TEST_ASSERT_TRUE(takeAndConsume());
    feedLine("ALREADY CONNECT\r\n");
    TEST_ASSERT_TRUE(g_tcp.isConnected());
    TEST_ASSERT_FALSE(g_tcp.isConnecting());
}

static void test_cipshut_result_enqueues_config_only_when_connecting() {
    resetAll();
    TEST_ASSERT_TRUE(g_tcp.consumeAtResult(result("CIPSHUT")));
    pump();
    TEST_ASSERT_EQUAL_STRING("", g_serial.tx());

    TEST_ASSERT_TRUE(g_tcp.connectStart("broker", 1883));
    g_at.reset();
    TEST_ASSERT_TRUE(g_tcp.consumeAtResult(result("CIPSHUT")));
    TEST_ASSERT_TRUE(g_tcp.isConnecting());
    pump();
    TEST_ASSERT_EQUAL_STRING("AT+CIPRXGET=0\r\n", g_serial.tx());
    TEST_ASSERT_FALSE(takeAndConsume()); // результата ещё нет, только проверка состояния
}

static void test_ip_config_mask_success_and_failure() {
    resetAll();
    TEST_ASSERT_TRUE(g_tcp.connectStart("broker", 1883));
    g_at.reset(); // очередь CIPSHUT не нужна для проверки чистого consumeAtResult
    TEST_ASSERT_TRUE(g_tcp.consumeAtResult(result("CIPRXGET0", true)));
    TEST_ASSERT_TRUE(g_tcp.consumeAtResult(result("CIPHEAD1", true)));
    TEST_ASSERT_TRUE(g_tcp.consumeAtResult(result("CIPMUX0", true)));
    pump();
    TEST_ASSERT_EQUAL_STRING("AT+CIPSTART=\"TCP\",\"broker\",1883\r\n", g_serial.tx());
    g_serial.clearTx();

    resetAll();
    TEST_ASSERT_TRUE(g_tcp.connectStart("broker", 1883));
    g_at.reset();
    TEST_ASSERT_TRUE(g_tcp.consumeAtResult(result("CIPHEAD1", false, true)));
    TEST_ASSERT_FALSE(g_tcp.isConnecting());
    TEST_ASSERT_TRUE(g_tcp.isTcpEpochBusy());
    TEST_ASSERT_TRUE(test_log::contains("IP config failed label=CIPHEAD1"));
}

static void test_ip_config_queue_full_after_cipshut() {
    resetAll();
    TEST_ASSERT_TRUE(g_tcp.connectStart("broker", 1883));
    g_at.reset();
    fillNormal(Gsm::AT_QSIZE - 2); // остаётся меньше трёх мест
    TEST_ASSERT_TRUE(g_tcp.consumeAtResult(result("CIPSHUT")));
    TEST_ASSERT_FALSE(g_tcp.isConnecting());
    TEST_ASSERT_TRUE(test_log::contains("IP config not queued after CIPSHUT"));
}

static void test_cipstart_accept_result_paths() {
    resetAll();
    TEST_ASSERT_TRUE(g_tcp.connectStart("broker", 1883));
    TEST_ASSERT_TRUE(g_tcp.consumeAtResult(result("CIPSTART", true)));
    TEST_ASSERT_TRUE(g_tcp.isConnecting());

    resetAll();
    TEST_ASSERT_TRUE(g_tcp.connectStart("broker", 1883));
    TEST_ASSERT_TRUE(g_tcp.consumeAtResult(result("CIPSTART", false, false, true)));
    TEST_ASSERT_FALSE(g_tcp.isConnecting());
    TEST_ASSERT_TRUE(g_tcp.isTcpEpochBusy());
    TEST_ASSERT_TRUE(test_log::contains("CIPSTART not accepted (timeout=1 error=0)"));

    resetAll();
    TEST_ASSERT_TRUE(g_tcp.connectStart("broker", 1883));
    TEST_ASSERT_TRUE(g_tcp.consumeAtResult(result("CIPSTART", false, true)));
    TEST_ASSERT_FALSE(g_tcp.isConnecting());
    TEST_ASSERT_TRUE(test_log::contains("CIPSTART not accepted (timeout=0 error=1)"));

    resetAll();
    TEST_ASSERT_FALSE(g_tcp.consumeAtResult(result("UNKNOWN")));
    TEST_ASSERT_FALSE(g_tcp.consumeAtResult(AtSession::Result{}));
}

static void test_cipstart_queue_full_after_ip_config() {
    resetAll();
    TEST_ASSERT_TRUE(g_tcp.connectStart("broker", 1883));
    g_at.reset();
    TEST_ASSERT_TRUE(g_tcp.consumeAtResult(result("CIPRXGET0", true)));
    TEST_ASSERT_TRUE(g_tcp.consumeAtResult(result("CIPHEAD1", true)));
    fillNormal(Gsm::AT_QSIZE);
    TEST_ASSERT_TRUE(g_tcp.consumeAtResult(result("CIPMUX0", true)));
    TEST_ASSERT_FALSE(g_tcp.isConnecting());
    TEST_ASSERT_TRUE(g_tcp.isTcpEpochBusy());
    TEST_ASSERT_TRUE(test_log::contains("CIPSTART not queued after IP config"));
}

static void test_ip_config_without_connecting_does_not_start_tcp() {
    resetAll();
    TEST_ASSERT_TRUE(g_tcp.consumeAtResult(result("CIPRXGET0", true)));
    TEST_ASSERT_TRUE(g_tcp.consumeAtResult(result("CIPHEAD1", true)));
    TEST_ASSERT_TRUE(g_tcp.consumeAtResult(result("CIPMUX0", true)));
    pump();
    TEST_ASSERT_EQUAL_STRING("", g_serial.tx());
    TEST_ASSERT_FALSE(g_tcp.isConnecting());
    Sim800TcpTransport::RxForensic f;
    g_tcp.fillRxForensic(f);
    TEST_ASSERT_TRUE(f.ipConfigDone);
}

static void test_cipclose_result_clears_queue_flag() {
    resetAll();
    g_tcp.testSetConnected(true);
    g_tcp.stop("close");
    TEST_ASSERT_TRUE(g_tcp.isTcpEpochBusy());
    TEST_ASSERT_TRUE(g_tcp.consumeAtResult(result("CIPCLOSE")));
    TEST_ASSERT_FALSE(g_tcp.isTcpEpochBusy());
}

static void test_write_flush_cipsend_prompt_and_send_ok() {
    resetAll();
    g_tcp.testSetConnected(true);
    const uint8_t payload[] = "hello";
    TEST_ASSERT_EQUAL_UINT32(0, (uint32_t)g_tcp.write(nullptr, 5));
    TEST_ASSERT_EQUAL_UINT32(0, (uint32_t)g_tcp.write(payload, 0));
    TEST_ASSERT_EQUAL_UINT32(5, (uint32_t)g_tcp.write(payload, 5));
    TEST_ASSERT_TRUE(g_tcp.hasBufferedTx());
    TEST_ASSERT_TRUE(g_tcp.flushSend());
    TEST_ASSERT_TRUE(g_tcp.flushSend()); // flush снова допустим, пока буфер не отправлен
    TEST_ASSERT_TRUE(g_tcp.isTcpEpochBusy());
    TEST_ASSERT_EQUAL_UINT32(0, (uint32_t)g_tcp.write(payload, 5)); // буфер запечатан
    pump();
    TEST_ASSERT_EQUAL_STRING("AT+CIPSEND=5\r\n", g_serial.tx());
    g_serial.clearTx();

    feedLine(">");
    TEST_ASSERT_TRUE(g_at.hasResult());
    TEST_ASSERT_TRUE(takeAndConsume());
    TEST_ASSERT_EQUAL_STRING("hello", g_serial.tx());
    TEST_ASSERT_TRUE(g_tcp.hasBufferedTx());

    feedLine("SEND OK\r\n");
    TEST_ASSERT_FALSE(g_tcp.hasBufferedTx());
    TEST_ASSERT_FALSE(g_tcp.isTcpEpochBusy());
    TEST_ASSERT_TRUE(g_tcp.isConnected());
}

static void test_flush_without_connection_starts_after_connect() {
    resetAll();
    const uint8_t payload[] = "ab";
    TEST_ASSERT_EQUAL_UINT32(2, (uint32_t)g_tcp.write(payload, 2));
    TEST_ASSERT_TRUE(g_tcp.flushSend());
    TEST_ASSERT_TRUE(g_tcp.isTcpEpochBusy());
    pump();
    TEST_ASSERT_EQUAL_STRING("", g_serial.tx());

    g_tcp.testSetConnected(true);
    pump();
    pump();
    TEST_ASSERT_EQUAL_STRING("AT+CIPSEND=2\r\n", g_serial.tx());
}

static void test_start_send_waits_for_ipd_idle() {
    resetAll();
    g_tcp.testSetConnected(true);
    const uint8_t payload[] = "x";
    TEST_ASSERT_EQUAL_UINT32(1, (uint32_t)g_tcp.write(payload, 1));
    feedTcp("+IPD,3:a");
    TEST_ASSERT_TRUE(g_tcp.flushSend());
    pump();
    TEST_ASSERT_EQUAL_STRING("", g_serial.tx()); // +IPD ещё не закончился

    feedTcp("bc");
    pump();
    pump();
    TEST_ASSERT_EQUAL_STRING("AT+CIPSEND=1\r\n", g_serial.tx());
}

static void test_cipsend_timeout_and_error_recover() {
    resetAll();
    g_tcp.testSetConnected(true);
    const uint8_t payload[] = "x";
    TEST_ASSERT_EQUAL_UINT32(1, (uint32_t)g_tcp.write(payload, 1));
    TEST_ASSERT_TRUE(g_tcp.flushSend());
    pump();
    TEST_ASSERT_EQUAL_STRING("AT+CIPSEND=1\r\n", g_serial.tx());
    test_clock::advance(Sim800Tcp::CIPSEND_PROMPT_TIMEOUT_MS + 1);
    pump();
    TEST_ASSERT_TRUE(g_at.hasResult());
    TEST_ASSERT_TRUE(takeAndConsume());
    TEST_ASSERT_FALSE(g_tcp.isConnected());
    TEST_ASSERT_TRUE(g_tcp.isTcpEpochBusy());
    TEST_ASSERT_TRUE(test_log::contains("CIPSEND not accepted (timeout=1 error=0)"));

    resetAll();
    g_tcp.testSetConnected(true);
    TEST_ASSERT_EQUAL_UINT32(1, (uint32_t)g_tcp.write(payload, 1));
    TEST_ASSERT_TRUE(g_tcp.flushSend());
    TEST_ASSERT_TRUE(g_tcp.consumeAtResult(result("CIPSEND", false, true)));
    TEST_ASSERT_FALSE(g_tcp.isConnected());
    TEST_ASSERT_TRUE(test_log::contains("CIPSEND not accepted (timeout=0 error=1)"));
}

static void test_send_queue_full_keeps_buffer() {
    resetAll();
    g_tcp.testSetConnected(true);
    const uint8_t payload[] = "x";
    TEST_ASSERT_EQUAL_UINT32(1, (uint32_t)g_tcp.write(payload, 1));
    fillNormal(Gsm::AT_QSIZE);
    TEST_ASSERT_TRUE(g_tcp.flushSend());
    TEST_ASSERT_TRUE(g_tcp.hasBufferedTx());
    TEST_ASSERT_TRUE(g_tcp.isTcpEpochBusy());
    TEST_ASSERT_TRUE(test_log::contains("CIPSEND not queued"));
}

static void test_connect_and_send_watchdogs() {
    resetAll();
    TEST_ASSERT_TRUE(g_tcp.connectStart("broker", 1883));
    pump();
    test_clock::advance(Sim800Tcp::CONNECT_WATCHDOG_MS + 1);
    pump();
    TEST_ASSERT_FALSE(g_tcp.isConnecting());
    TEST_ASSERT_FALSE(g_tcp.isConnected());
    TEST_ASSERT_TRUE(g_tcp.isTcpEpochBusy());
    TEST_ASSERT_TRUE(test_log::contains("connect watchdog"));

    resetAll();
    g_tcp.testSetConnected(true);
    const uint8_t payload[] = "x";
    TEST_ASSERT_EQUAL_UINT32(1, (uint32_t)g_tcp.write(payload, 1));
    TEST_ASSERT_TRUE(g_tcp.flushSend());
    pump();
    test_clock::advance(Sim800Tcp::SEND_WATCHDOG_MS + 1);
    pump();
    TEST_ASSERT_FALSE(g_tcp.isConnected());
    TEST_ASSERT_FALSE(g_tcp.hasBufferedTx());
    TEST_ASSERT_TRUE(g_tcp.isTcpEpochBusy());
    TEST_ASSERT_TRUE(test_log::contains("send watchdog"));
}

static void test_stop_with_full_queue_retries_close() {
    resetAll();
    g_tcp.testSetConnected(true);
    fillNormal(Gsm::AT_QSIZE);
    g_tcp.stop("full");
    // CIPCLOSE не влез — _closeNeeded держит эпоху; _closeQueued только после успешной постановки.
    TEST_ASSERT_TRUE(g_tcp.isTcpEpochBusy());
    TEST_ASSERT_TRUE(test_log::contains("CIPCLOSE not queued"));
    g_at.reset(); // освободить слоты (в проде — drain OK)
    pump();
    TEST_ASSERT_TRUE(g_tcp.isTcpEpochBusy()); // повторная постановка → _closeQueued
}

static void test_stack_recovery_threshold_and_cooldown() {
    resetAll();
    pump(); // зафиксировать _lastNowMs после reset, иначе cooldown считает по старому тику
    g_tcp.onLine("CONNECT FAIL");
    TEST_ASSERT_FALSE(g_tcp.consumeNeedsBearerReattach());
    g_tcp.onLine("CONNECT FAIL"); // cooldown: счётчик не растёт
    TEST_ASSERT_FALSE(g_tcp.consumeNeedsBearerReattach());

    test_clock::advance(Sim800Tcp::STACK_RECOVER_COOLDOWN_MS + 1);
    pump(); // обновить _lastNowMs: cooldown считается по нему
    g_tcp.onLine("CONNECT FAIL");
    TEST_ASSERT_FALSE(g_tcp.consumeNeedsBearerReattach());
    test_clock::advance(Sim800Tcp::STACK_RECOVER_COOLDOWN_MS + 1);
    pump();
    g_tcp.onLine("CONNECT FAIL");
    TEST_ASSERT_TRUE(g_tcp.consumeNeedsBearerReattach());
    TEST_ASSERT_FALSE(g_tcp.consumeNeedsBearerReattach());
    TEST_ASSERT_TRUE(test_log::contains("stack recovery threshold -> bearer reconnect"));

    g_tcp.onLine("CONNECT OK");
    TEST_ASSERT_FALSE(g_tcp.consumeNeedsBearerReattach());
    TEST_ASSERT_TRUE(g_tcp.isConnected());
}

static void test_stack_recovery_when_high_queue_full() {
    resetAll();
    fillHigh(Gsm::AT_HQSIZE);
    g_tcp.onLine("CONNECT FAIL");
    TEST_ASSERT_TRUE(test_log::contains("stack recovery: CIPSHUT not queued"));
    TEST_ASSERT_FALSE(g_tcp.consumeNeedsBearerReattach());
}

static void test_on_line_connection_and_send_urcs() {
    resetAll();
    g_tcp.onLine(nullptr);
    g_tcp.onLine("");
    g_tcp.onLine("+CSQ: 17,0");
    TEST_ASSERT_FALSE(g_tcp.isConnected());

    pump(); // зафиксировать _lastNowMs до CONNECT OK
    g_tcp.onLine("CONNECT OK");
    TEST_ASSERT_TRUE(g_tcp.isConnected());
    test_clock::advance(1234);
    pump(); // CLOSED считает uptime по _lastNowMs
    g_tcp.onLine("CLOSED");
    TEST_ASSERT_FALSE(g_tcp.isConnected());
    TEST_ASSERT_TRUE(test_log::contains("TCP closed (uptime=1234ms)"));

    resetAll();
    g_tcp.onLine("ALREADY CONNECT");
    TEST_ASSERT_TRUE(g_tcp.isConnected());

    resetAll();
    g_tcp.testSetConnected(true);
    const uint8_t payload[] = "x";
    TEST_ASSERT_EQUAL_UINT32(1, (uint32_t)g_tcp.write(payload, 1));
    TEST_ASSERT_TRUE(g_tcp.flushSend());
    g_tcp.onLine("CLOSED");
    TEST_ASSERT_FALSE(g_tcp.isConnected());
    TEST_ASSERT_TRUE(g_tcp.isTcpEpochBusy()); // замок и recovery после CLOSED посреди send
    g_tcp.onLine("SEND OK");
    TEST_ASSERT_FALSE(g_tcp.hasBufferedTx());
    g_tcp.reset();

    resetAll();
    test_clock::set(1000000); // обойти статический throttle лога CONNECT FAIL из прошлых тестов
    pump();
    g_tcp.onLine("CONNECT FAIL");
    TEST_ASSERT_FALSE(g_tcp.isConnected());
    TEST_ASSERT_TRUE(test_log::contains("TCP connect failed"));
    TEST_ASSERT_TRUE(g_tcp.isTcpEpochBusy());

    resetAll();
    g_tcp.testSetConnected(true);
    TEST_ASSERT_EQUAL_UINT32(1, (uint32_t)g_tcp.write(payload, 1));
    TEST_ASSERT_TRUE(g_tcp.flushSend());
    g_tcp.onLine("SEND FAIL");
    TEST_ASSERT_FALSE(g_tcp.isConnected());
    TEST_ASSERT_TRUE(test_log::contains("SEND FAIL"));
}

static void test_ipd_payload_read_peek_and_wrap() {
    resetAll();
    g_tcp.testSetConnected(true);
    feedTcp("+IPD,5:hello");
    TEST_ASSERT_EQUAL_INT(5, g_tcp.available());
    TEST_ASSERT_EQUAL_INT('h', g_tcp.peek());
    TEST_ASSERT_EQUAL_INT('h', g_tcp.read());
    TEST_ASSERT_EQUAL_INT('e', g_tcp.read());
    TEST_ASSERT_EQUAL_INT(3, g_tcp.available());
    feedTcp("+IPD,2:ij");
    TEST_ASSERT_EQUAL_INT(5, g_tcp.available());
    TEST_ASSERT_EQUAL_INT('l', g_tcp.read());
    TEST_ASSERT_EQUAL_INT('l', g_tcp.read());
    TEST_ASSERT_EQUAL_INT('o', g_tcp.read());
    TEST_ASSERT_EQUAL_INT('i', g_tcp.read());
    TEST_ASSERT_EQUAL_INT('j', g_tcp.read());
    TEST_ASSERT_EQUAL_INT(-1, g_tcp.read());
    TEST_ASSERT_EQUAL_INT(-1, g_tcp.peek());
}

static void test_ipd_zero_length_and_oversize_discard() {
    resetAll();
    g_tcp.testSetConnected(true);
    feedTcp("+IPD,0:");
    TEST_ASSERT_EQUAL_INT(0, g_tcp.available());
    feedTcp("X");
    TEST_ASSERT_EQUAL_INT(1, g_tcp.available());
    TEST_ASSERT_EQUAL_INT('X', g_tcp.read());

    resetAll();
    g_tcp.testSetConnected(true);
    feedTcp("+IPD,99999:");
    TEST_ASSERT_EQUAL_INT(0, g_tcp.available());
    for (uint16_t i = 0; i < sim800_lines::IpdFramer::kMaxIpdLen; ++i) g_tcp.onByte('Z');
    TEST_ASSERT_EQUAL_INT(0, g_tcp.available());
    feedTcp("+IPD,1:Q");
    TEST_ASSERT_EQUAL_INT(1, g_tcp.available());
    TEST_ASSERT_EQUAL_INT('Q', g_tcp.read());
}

static void test_ipd_discard_idle_timeout() {
    resetAll();
    pump();
    g_tcp.testSetConnected(true);
    feedTcp("+IPD,99999:");
    g_tcp.onByte('Z');
    test_clock::advance(Sim800Tcp::IPD_IDLE_TIMEOUT_MS + 1);
    pump();
    Sim800TcpTransport::RxForensic f;
    g_tcp.fillRxForensic(f);
    TEST_ASSERT_EQUAL_UINT8((uint8_t)sim800_lines::IpdFramer::State::Idle, f.ipState);
    TEST_ASSERT_TRUE(test_log::contains("IPD idle timeout"));
}

static void test_ipd_partial_idle_timeout() {
    resetAll();
    pump(); // _ipdLastByteMs берётся из _lastNowMs, а не из test_clock напрямую
    g_tcp.testSetConnected(true);
    feedTcp("+IPD,5:ab");
    TEST_ASSERT_EQUAL_INT(2, g_tcp.available());
    Sim800TcpTransport::RxForensic f;
    g_tcp.fillRxForensic(f);
    TEST_ASSERT_EQUAL_UINT16(5, f.ipLen);
    TEST_ASSERT_EQUAL_UINT16(2, f.ipRead);
    TEST_ASSERT_EQUAL_UINT16(2, f.rxCount);
    TEST_ASSERT_EQUAL_UINT8((uint8_t)sim800_lines::IpdFramer::State::ReadData, f.ipState);

    test_clock::advance(Sim800Tcp::IPD_IDLE_TIMEOUT_MS + 1);
    pump();
    TEST_ASSERT_EQUAL_INT(0, g_tcp.available());
    g_tcp.fillRxForensic(f);
    TEST_ASSERT_EQUAL_UINT8((uint8_t)sim800_lines::IpdFramer::State::Idle, f.ipState);
    TEST_ASSERT_TRUE(test_log::contains("IPD idle timeout"));
}

static void test_rx_overflow_sticks_until_taken() {
    resetAll();
    g_tcp.testSetConnected(true);
    feedTcp("+IPD,3072:");
    for (uint16_t i = 0; i < Sim800Tcp::TCP_BUF_SIZE; ++i) g_tcp.onByte('A');
    TEST_ASSERT_EQUAL_INT((int)Sim800Tcp::TCP_BUF_SIZE, g_tcp.available());
    TEST_ASSERT_FALSE(g_tcp.takeRxOverflow());
    feedTcp("+IPD,1:B");
    TEST_ASSERT_EQUAL_INT((int)Sim800Tcp::TCP_BUF_SIZE, g_tcp.available());
    TEST_ASSERT_TRUE(g_tcp.takeRxOverflow());
    TEST_ASSERT_FALSE(g_tcp.takeRxOverflow());
    TEST_ASSERT_TRUE(test_log::contains("RX overflow"));
    for (uint16_t i = 0; i < Sim800Tcp::TCP_BUF_SIZE; ++i) TEST_ASSERT_EQUAL_INT('A', g_tcp.read());
    TEST_ASSERT_EQUAL_INT(0, g_tcp.available());
}

static void test_raw_text_filtering_binary_and_prompt_leak() {
    resetAll();
    g_tcp.testSetConnected(true);
    feedTcp("OK\r\n");
    TEST_ASSERT_EQUAL_INT(0, g_tcp.available());
    feedTcp("hello\r\n");
    TEST_ASSERT_EQUAL_INT(5, g_tcp.available());
    TEST_ASSERT_EQUAL_INT('h', g_tcp.read());

    resetAll();
    g_tcp.testSetConnected(true);
    feedTcp("AB");
    g_tcp.onByte((char)0x01);
    TEST_ASSERT_EQUAL_INT(3, g_tcp.available());
    TEST_ASSERT_EQUAL_INT('A', g_tcp.read());
    TEST_ASSERT_EQUAL_INT('B', g_tcp.read());
    TEST_ASSERT_EQUAL_INT(0x01, g_tcp.read());

    resetAll();
    g_tcp.testSetConnected(true);
    feedTcp(">");
    TEST_ASSERT_EQUAL_INT(0, g_tcp.available());
    feedTcp("AB\r\n");
    TEST_ASSERT_EQUAL_INT(4, g_tcp.available());
    TEST_ASSERT_EQUAL_INT('A', g_tcp.read());

    resetAll();
    g_tcp.testSetConnected(true);
    feedTcp(">\r\nAB\r\n");
    TEST_ASSERT_EQUAL_INT(4, g_tcp.available());
    TEST_ASSERT_EQUAL_INT('A', g_tcp.read());
}

static void test_prompt_leak_lf_and_cr_variants() {
    resetAll();
    g_tcp.testSetConnected(true);
    feedTcp(">\nAB\r\n");
    TEST_ASSERT_EQUAL_INT(4, g_tcp.available());
    TEST_ASSERT_EQUAL_INT('A', g_tcp.read());

    resetAll();
    g_tcp.testSetConnected(true);
    feedTcp(">\rAB\r\n");
    TEST_ASSERT_EQUAL_INT(4, g_tcp.available());
    TEST_ASSERT_EQUAL_INT('A', g_tcp.read());
}

static void test_aborted_ipd_header_replays_without_corruption() {
    resetAll();
    g_tcp.testSetConnected(true);
    feedTcp("+IPD,12x\r\n");
    // Повторённый заголовок начинается с '+', поэтому остаётся управляющей строкой URC.
    TEST_ASSERT_EQUAL_INT(0, g_tcp.available());
    Sim800TcpTransport::RxForensic f;
    g_tcp.fillRxForensic(f);
    TEST_ASSERT_EQUAL_UINT8((uint8_t)sim800_lines::IpdFramer::State::Idle, f.ipState);
}

static void test_raw_text_long_line_and_disconnected_drop() {
    resetAll();
    g_tcp.testSetConnected(true);
    for (uint8_t i = 0; i < 63; ++i) g_tcp.onByte('A');
    g_tcp.onByte('B');
    TEST_ASSERT_EQUAL_INT(64, g_tcp.available());
    for (uint8_t i = 0; i < 63; ++i) TEST_ASSERT_EQUAL_INT('A', g_tcp.read());
    TEST_ASSERT_EQUAL_INT('B', g_tcp.read());

    resetAll();
    feedTcp("hello\r\n");
    g_tcp.onByte((char)0x01);
    TEST_ASSERT_EQUAL_INT(0, g_tcp.available());
}

static void test_raw_payload_discarded_during_send_but_ipd_kept() {
    resetAll();
    g_tcp.testSetConnected(true);
    const uint8_t payload[] = "x";
    TEST_ASSERT_EQUAL_UINT32(1, (uint32_t)g_tcp.write(payload, 1));
    TEST_ASSERT_TRUE(g_tcp.flushSend());
    feedTcp("hello\r\n");
    TEST_ASSERT_EQUAL_INT(0, g_tcp.available());
    feedTcp("+IPD,2:xy");
    TEST_ASSERT_EQUAL_INT(2, g_tcp.available());
    TEST_ASSERT_EQUAL_INT('x', g_tcp.read());
    TEST_ASSERT_EQUAL_INT('y', g_tcp.read());
}

static void test_tx_capacity_and_send_epoch_cleanup() {
    resetAll();
    static uint8_t big[Sim800Tcp::TCP_BUF_SIZE];
    memset(big, 0xA5, sizeof(big));
    TEST_ASSERT_EQUAL_UINT32(Sim800Tcp::TCP_BUF_SIZE, (uint32_t)g_tcp.write(big, sizeof(big)));
    const uint8_t one = 1;
    TEST_ASSERT_EQUAL_UINT32(0, (uint32_t)g_tcp.write(&one, 1));
    TEST_ASSERT_TRUE(g_tcp.flushSend());
    g_tcp.onLine("SEND OK"); // без соединения просто завершает эпоху
    TEST_ASSERT_FALSE(g_tcp.hasBufferedTx());
    TEST_ASSERT_FALSE(g_tcp.isTcpEpochBusy());
}

static void test_note_external_cipshut_clears_cache_and_tx() {
    resetAll();
    g_tcp.testSetConnected(true);
    const uint8_t payload[] = "x";
    TEST_ASSERT_EQUAL_UINT32(1, (uint32_t)g_tcp.write(payload, 1));
    TEST_ASSERT_TRUE(g_tcp.flushSend());
    TEST_ASSERT_TRUE(g_tcp.isTcpEpochBusy());
    g_tcp.noteExternalCipShut();
    TEST_ASSERT_FALSE(g_tcp.isConnected());
    TEST_ASSERT_FALSE(g_tcp.isConnecting());
    TEST_ASSERT_FALSE(g_tcp.hasBufferedTx());
    TEST_ASSERT_FALSE(g_tcp.isTcpEpochBusy());
    TEST_ASSERT_TRUE(test_log::contains("noteExternalCipShut"));
}

static void test_adapter_wraps_transport_and_pumps() {
    resetAll();
    int pumps = 0;
    auto pumpCb = [](void* ctx) { ++*static_cast<int*>(ctx); };
    Sim800ClientAdapter adapter(g_tcp, pumpCb, &pumps);

    TEST_ASSERT_EQUAL_UINT8(0, adapter.connected());
    TEST_ASSERT_TRUE((bool)adapter);
    TEST_ASSERT_EQUAL_INT(0, adapter.connect(IPAddress(1, 2, 3, 4), 1883));
    TEST_ASSERT_TRUE(g_tcp.isConnecting());
    TEST_ASSERT_EQUAL_INT(0, adapter.connect("other", 1883));
    TEST_ASSERT_EQUAL_UINT32(3, (uint32_t)adapter.write(reinterpret_cast<const uint8_t*>("abc"), 3));
    TEST_ASSERT_EQUAL_UINT32(1, (uint32_t)adapter.write((uint8_t)'d'));
    TEST_ASSERT_EQUAL_INT(0, adapter.available());
    TEST_ASSERT_EQUAL_INT(-1, adapter.read());
    TEST_ASSERT_EQUAL_INT(-1, adapter.peek());
    uint8_t buf[4]{};
    TEST_ASSERT_EQUAL_INT(0, adapter.read(buf, 0));
    TEST_ASSERT_EQUAL_INT(0, adapter.read(buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_INT(0, adapter.connected());
    TEST_ASSERT_TRUE(pumps >= 7);

    g_tcp.testSetConnected(true);
    TEST_ASSERT_EQUAL_INT(1, adapter.connect("already", 1883));
    feedTcp("+IPD,3:xyz");
    TEST_ASSERT_EQUAL_INT(3, adapter.available());
    TEST_ASSERT_EQUAL_INT('x', adapter.read());
    TEST_ASSERT_EQUAL_INT('y', adapter.peek());
    TEST_ASSERT_EQUAL_INT(2, adapter.read(buf, 2));
    TEST_ASSERT_EQUAL_INT('y', buf[0]);
    TEST_ASSERT_EQUAL_INT('z', buf[1]);

    adapter.flush();
    adapter.stop("adapter");
    adapter.stop();
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_reset_clears_all_public_state_and_forensics);
    RUN_TEST(test_connect_start_rejects_bad_host_and_busy_states);
    RUN_TEST(test_connect_cooldown_and_stop_close);
    RUN_TEST(test_initial_connect_sequence_and_connected_urc);
    RUN_TEST(test_warm_start_skips_cipshut_and_ip_config);
    RUN_TEST(test_cipshut_result_enqueues_config_only_when_connecting);
    RUN_TEST(test_ip_config_mask_success_and_failure);
    RUN_TEST(test_ip_config_queue_full_after_cipshut);
    RUN_TEST(test_cipstart_queue_full_after_ip_config);
    RUN_TEST(test_ip_config_without_connecting_does_not_start_tcp);
    RUN_TEST(test_cipstart_accept_result_paths);
    RUN_TEST(test_cipclose_result_clears_queue_flag);
    RUN_TEST(test_write_flush_cipsend_prompt_and_send_ok);
    RUN_TEST(test_flush_without_connection_starts_after_connect);
    RUN_TEST(test_start_send_waits_for_ipd_idle);
    RUN_TEST(test_cipsend_timeout_and_error_recover);
    RUN_TEST(test_send_queue_full_keeps_buffer);
    RUN_TEST(test_connect_and_send_watchdogs);
    RUN_TEST(test_stop_with_full_queue_retries_close);
    RUN_TEST(test_stack_recovery_threshold_and_cooldown);
    RUN_TEST(test_stack_recovery_when_high_queue_full);
    RUN_TEST(test_on_line_connection_and_send_urcs);
    RUN_TEST(test_ipd_payload_read_peek_and_wrap);
    RUN_TEST(test_ipd_zero_length_and_oversize_discard);
    RUN_TEST(test_ipd_discard_idle_timeout);
    RUN_TEST(test_ipd_partial_idle_timeout);
    RUN_TEST(test_rx_overflow_sticks_until_taken);
    RUN_TEST(test_raw_text_filtering_binary_and_prompt_leak);
    RUN_TEST(test_prompt_leak_lf_and_cr_variants);
    RUN_TEST(test_aborted_ipd_header_replays_without_corruption);
    RUN_TEST(test_raw_text_long_line_and_disconnected_drop);
    RUN_TEST(test_raw_payload_discarded_during_send_but_ipd_kept);
    RUN_TEST(test_tx_capacity_and_send_epoch_cleanup);
    RUN_TEST(test_note_external_cipshut_clears_cache_and_tx);
    RUN_TEST(test_adapter_wraps_transport_and_pumps);
    return UNITY_END();
}
