// Символы WebServer, которые FlashCommitCoordinator / ModeManager тянут без полного SoftAP стека.
#include "HostFakes.h"
#include "web/WebServer.h"

WebServer webServer;

WebServer::WebServer() = default;

void WebServer::broadcastStatusForce() {}

void WebServer::broadcastStatus() {}

void WebServer::broadcastLog(const char*) {}

bool WebServer::isFlashBusy() const { return false; }

void WebServer::start(CoreMode mode) {
    WebServerModeProbe::starts++;
    WebServerModeProbe::lastStartMode = mode;
}

void WebServer::stop() { WebServerModeProbe::stops++; }
