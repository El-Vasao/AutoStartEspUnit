#pragma once

#include <stdint.h>
#include <string.h>

// FsManager / Utils подключают <WiFi.h>. На хосте — только MAC для generateUniqueSSID.
class WiFiClass {
public:
    void macAddress(uint8_t* mac) const {
        static const uint8_t kMac[6] = {0xAA, 0xBB, 0xCC, 0x11, 0x22, 0x33};
        if (mac) memcpy(mac, kMac, 6);
    }
};

static WiFiClass WiFi;
