#pragma once

#include <stdint.h>

#include "common/Constants.h"
#include "OneWire.h"

// Хост-заглушка DallasTemperature: конверсия «готова», датчиков нет.
class DallasTemperature {
public:
    explicit DallasTemperature(OneWire*) {}

    void begin() {}
    void setWaitForConversion(bool) {}
    void setResolution(const uint8_t*, uint8_t) {}
    void requestTemperatures() {}
    bool isConversionComplete() { return true; }
    float getTempC(const uint8_t*) { return DS18B20::DISCONNECTED; }
};
