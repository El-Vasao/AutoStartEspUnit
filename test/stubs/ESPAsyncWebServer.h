#pragma once

#include <Arduino.h>
#include <stddef.h>
#include <stdint.h>

// Минимальные типы для линковки FlashCommit / WebServer native stub без SoftAP стека.
class AsyncWebServerRequest;
class AsyncEventSourceResponse;

class AsyncWebServer {
public:
    explicit AsyncWebServer(uint16_t = 80) {}
};

class AsyncEventSource {
public:
    explicit AsyncEventSource(const char* = nullptr) {}
};
