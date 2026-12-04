#pragma once

#include <Arduino.h>
#include <stdint.h>

#include "common/Constants.h"

/**
 * Offline telemetry pipeline (TelemetryStore): ingest (uptime) → ping-pong RAM → epoch spill (LittleFS) → MQTT packs.
 * Host-testable core; flash I/O via fileSystem. No malloc on ingest.
 */
struct TimeAnchor {
    bool valid{false};
    uint32_t epoch{0};     ///< wall clock at anchor
    uint32_t uptimeMs{0};  ///< millis() (or synthetic) at anchor
};

enum class TeleKindId : uint8_t {
    Voltage = 0,
    Engine = 1,
    T1 = 2,
    T2 = 3,
    T3 = 4,
    Count = 5,
};

struct TeleEventRam {
    uint32_t uptimeMs{0};
    uint8_t kind{0};
    int16_t valueX100{0}; ///< V×100, °C×100, engine 0/100
};

struct TeleEventFlash {
    int32_t epoch{0};
    uint8_t kind{0};
    int16_t valueX100{0};
} __attribute__((packed));

/// Primary name TelemetryStore; TeleStore kept for call-site churn.
class TeleStore {
public:
    void begin();

    void setAnchor(uint32_t epoch, uint32_t uptimeMs);
    void invalidateUptimeHalf();
    bool anchorValid() const { return _anchor.valid; }
    const TimeAnchor& anchor() const { return _anchor; }
    int32_t epochFromUptime(uint32_t uptimeMs) const;

    /// Soft/hard restore helpers (RTC / NVS seed). No network required.
    void restoreAnchorFromSeed(uint32_t epochSeed, uint32_t uptimeMs);
    void noteEpochSynced(uint32_t epoch, uint32_t uptimeMs, uint32_t nowMs);
    uint32_t nvsSeedEpoch() const { return _nvsSeedEpoch; }

    bool ingest(TeleKindId kind, float value, uint32_t uptimeMs, bool mqttOnline);

    /// QoS1 in-flight cursor only (ring cut is discardThrough).
    void noteTelePuback(uint32_t nowMs);
    void noteMqttOnline(bool online);

    /// Deferred FS: full bank / partial interval / controlled reboot.
    void tickPersist(uint32_t nowMs, bool rebootSpill = false);
    /// OTA / FS pressure: drop oldest flash segments.
    void trimOldestSegments(uint8_t keepMax);

    bool hasPending() const;
    /// True if any sample with resolvable epoch > afterEpoch is available to encode.
    bool hasPendingAfter(int32_t afterEpoch) const;
    uint32_t dropped() const { return _dropped; }
    uint32_t spillCount() const { return _spillCount; }
    uint32_t spillFail() const { return _spillFail; }
    uint16_t ramUsed() const;
    uint8_t flashSegmentCount() const { return _segCount; }

    /// Discard events with epoch ≤ afterEpoch. afterEpoch==0 discards nothing. Returns events removed.
    /// Flash work is paced: at most `maxFlashSegments` LittleFS segment rewrites/deletes per call
    /// (remainder via `tickPersist` reclaim). Oldest-first early-out when head has nothing to cut.
    uint32_t discardThrough(int32_t afterEpoch, uint8_t maxFlashSegments = 255);

    /// Queue watermark reclaim for `tickPersist` (merges with a higher existing watermark).
    void requestReclaimThrough(int32_t afterEpoch);

    /// `{dropped?,samples:[{t,v|eng|t1|t2|t3}]}`. afterEpoch==0 includes all encodable samples.
    uint8_t encodePackJsonAfter(Print& p, int32_t afterEpoch, uint8_t maxEvents);
    uint8_t encodePackJson(Print& p, uint8_t maxEvents);
    void markPackDelivered();
    void abandonPack();
    bool packInFlight() const { return _packInFlight; }
    /// Max sample epoch from the current in-flight pack (0 if none).
    int32_t packMaxEpoch() const { return _packInFlight ? _pack.maxEpoch : 0; }

#ifdef UNIT_TEST
    void testSetDropped(uint32_t n) { _dropped = n; }
    TeleEventRam* testBank(uint8_t bank) { return _bank[bank]; }
    uint16_t testBankLen(uint8_t bank) const { return _bankLen[bank]; }
    uint8_t testActiveBank() const { return _activeBank; }
#endif

private:
    struct SegMeta {
        bool used{false};
        uint16_t count{0};
        char path[24]{};
    };

    struct PackCursor {
        bool fromFlash{false};
        uint8_t segIdx{0};
        uint16_t flashOff{0};
        uint8_t bank{0};
        uint16_t ramOff{0};
        uint8_t packed{0};
        uint32_t droppedAtEncode{0};
        int32_t maxEpoch{0}; ///< highest sample t in the in-flight pack
    };

    TimeAnchor _anchor{};
    uint32_t _nvsSeedEpoch{0};
    uint32_t _lastNvsSeedMs{0};

    TeleEventRam _bank[Tele::RAM_BANKS][Tele::RAM_CAP]{};
    uint16_t _bankLen[Tele::RAM_BANKS]{};
    uint8_t _activeBank{0};

    SegMeta _segs[Tele::FLASH_SEGMENTS_MAX]{};
    uint8_t _segCount{0};
    uint8_t _segHead{0}; ///< oldest
    uint8_t _segTail{0}; ///< next free

    uint32_t _dropped{0};
    uint32_t _spillCount{0};
    uint32_t _spillFail{0};
    uint32_t _lastSpillMs{0};
    bool _dirty{false};
    int32_t _reclaimThrough{0}; ///< pending flash/RAM cut watermark (0 = idle)

    bool _haveLast[static_cast<uint8_t>(TeleKindId::Count)]{};
    int16_t _lastValX100[static_cast<uint8_t>(TeleKindId::Count)]{};
    uint32_t _lastUptimeMs[static_cast<uint8_t>(TeleKindId::Count)]{};

    bool _packInFlight{false};
    PackCursor _pack{};

    static bool kindCoalesces_(TeleKindId kind);
    static bool kindDiscrete_(TeleKindId kind);
    bool shouldAccept_(TeleKindId kind, int16_t valueX100, uint32_t uptimeMs) const;
    bool pushRam_(TeleKindId kind, int16_t valueX100, uint32_t uptimeMs);
    bool spillActiveBank_(uint32_t nowMs);
    bool writeSegment_(const TeleEventFlash* ev, uint16_t n, char* pathOut, size_t pathCap);
    bool loadSegmentEvents_(uint8_t segIdx, TeleEventFlash* out, uint16_t cap, uint16_t* nOut) const;
    void deleteSegment_(uint8_t segIdx);
    void scanSegments_();
    uint32_t discardRamThrough_(int32_t afterEpoch);
    /// Process up to `maxSegments` head flash segments. Sets `*moreOut` if reclaim remains.
    uint32_t discardFlashThrough_(int32_t afterEpoch, uint8_t maxSegments, bool* moreOut);
    bool eventPassesAfter_(int32_t epoch, int32_t afterEpoch) const;
    static int16_t scaleValue_(TeleKindId kind, float value);
    static const char* kindWire_(TeleKindId kind);
    static void emitSampleValue_(Print& p, uint8_t kind, int16_t valueX100);
};

using TelemetryStore = TeleStore;