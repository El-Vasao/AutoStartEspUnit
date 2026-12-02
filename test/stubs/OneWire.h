#pragma once

#include <stdint.h>

using DeviceAddress = uint8_t[8];

// Хост-заглушка OneWire: шина «молчит», чтобы SensorsController.cpp линковался без железа.
class OneWire {
public:
    explicit OneWire(uint8_t) {}

    uint8_t reset() { return 0; }
    void select(const uint8_t*) {}
    void skip() {}
    void write(uint8_t, uint8_t = 0) {}
    uint8_t read() { return 0; }
    void reset_search() {}
    uint8_t search(uint8_t*, bool = true) { return 0; }

    static uint8_t crc8(const uint8_t*, uint8_t) { return 0; }
};
