#include "mqtt/TeleStore.h"

#include <string.h>
#include <math.h>

#include "common/Crc16.h"
#include "common/EspHal.h"
#include "common/Logger.h"
#include "fs/FsManager.h"
#if !defined(UNIT_TEST)
    #include <Preferences.h>
#endif

namespace {

struct SegHeader {
    uint16_t magic;
    uint8_t version;
    uint8_t reserved;
    uint16_t count;
    uint16_t crc; ///< CRC16 over events only
} __attribute__((packed));

/// Shared FS scratch (one active spill/load/pack path at a time on main tick).
alignas(4) static uint8_t s_fsScratch[sizeof(SegHeader) + Tele::RAM_CAP * sizeof(TeleEventFlash)];
static TeleEventFlash s_evScratch[Tele::RAM_CAP];

static bool pathForSlot(uint8_t slot, char* out, size_t cap) {
    if (!out || cap < 16) return false;
    snprintf(out, cap, "%s%u.bin", Tele::FLASH_SEG_PREFIX, (unsigned)slot);
    return true;
}

} // namespace

void TeleStore::begin() {
    memset(_bank, 0, sizeof(_bank));
    memset(_bankLen, 0, sizeof(_bankLen));
    _activeBank = 0;
    _segCount = 0;
    _segHead = 0;
    _segTail = 0;
    for (uint8_t i = 0; i < Tele::FLASH_SEGMENTS_MAX; i++) {
        _segs[i] = SegMeta{};
    }
    _dropped = 0;
    _spillCount = 0;
    _spillFail = 0;
    _lastSpillMs = 0;
    _dirty = false;
    _reclaimThrough = 0;
    memset(_haveLast, 0, sizeof(_haveLast));
    _packInFlight = false;
    _pack = PackCursor{};
    if (fileSystem.isInitialized()) {
        (void)fileSystem.mkdir(Tele::FLASH_DIR);
    }
    scanSegments_();
#if !defined(UNIT_TEST)
    {
        Preferences prefs;
        if (prefs.begin("tele", true)) {
            const uint32_t seed = prefs.getUInt("epoch", 0);
            prefs.end();
            if (seed != 0) {
                _nvsSeedEpoch = seed;
                restoreAnchorFromSeed(seed, millis());
                logger.log(LogModule::TeleStore, "nvs seed epoch=%lu\n", (unsigned long)seed);
            }
        }
    }
#endif
}

void TeleStore::setAnchor(uint32_t epoch, uint32_t uptimeMs) {
    _anchor.valid = true;
    _anchor.epoch = epoch;
    _anchor.uptimeMs = uptimeMs;
}

void TeleStore::invalidateUptimeHalf() {
    _anchor.valid = false;
    _anchor.uptimeMs = 0;
}

void TeleStore::restoreAnchorFromSeed(uint32_t epochSeed, uint32_t uptimeMs) {
    if (epochSeed == 0) return;
    setAnchor(epochSeed, uptimeMs);
    _nvsSeedEpoch = epochSeed;
}

void TeleStore::noteEpochSynced(uint32_t epoch, uint32_t uptimeMs, uint32_t nowMs) {
    setAnchor(epoch, uptimeMs);
    if (_nvsSeedEpoch == 0 ||
        (nowMs - _lastNvsSeedMs) >= Tele::NVS_SEED_MIN_INTERVAL_MS ||
        _lastNvsSeedMs == 0) {
        _nvsSeedEpoch = epoch;
        _lastNvsSeedMs = nowMs;
#if !defined(UNIT_TEST)
        Preferences prefs;
        if (prefs.begin("tele", false)) {
            prefs.putUInt("epoch", epoch);
            prefs.end();
        }
#endif
    }
}

int32_t TeleStore::epochFromUptime(uint32_t uptimeMs) const {
    if (!_anchor.valid) return 0;
    const int32_t dMs = (int32_t)(uptimeMs - _anchor.uptimeMs);
    return (int32_t)_anchor.epoch + (dMs / 1000);
}

void TeleStore::noteMqttOnline(bool online) {
    (void)online;
}

void TeleStore::noteTelePuback(uint32_t nowMs) {
    (void)nowMs;
}

bool TeleStore::kindCoalesces_(TeleKindId kind) {
    switch (kind) {
        case TeleKindId::Voltage:
        case TeleKindId::T1:
        case TeleKindId::T2:
        case TeleKindId::T3:
            return true;
        default:
            return false;
    }
}

bool TeleStore::kindDiscrete_(TeleKindId kind) {
    return kind == TeleKindId::Engine;
}

int16_t TeleStore::scaleValue_(TeleKindId kind, float value) {
    if (kind == TeleKindId::Engine) {
        return value >= 0.5f ? 100 : 0;
    }
    if (!isfinite(value)) return 0;
    const float scaled = value * 100.0f;
    if (scaled > 32767.0f) return 32767;
    if (scaled < -32768.0f) return -32768;
    return (int16_t)lroundf(scaled);
}

const char* TeleStore::kindWire_(TeleKindId kind) {
    switch (kind) {
        case TeleKindId::Voltage: return "v";
        case TeleKindId::Engine: return "eng";
        case TeleKindId::T1: return "t1";
        case TeleKindId::T2: return "t2";
        case TeleKindId::T3: return "t3";
        default: return "?";
    }
}

void TeleStore::emitSampleValue_(Print& p, uint8_t kind, int16_t valueX100) {
    if (kind == static_cast<uint8_t>(TeleKindId::Engine)) {
        p.print(valueX100 >= 50 ? "true" : "false");
        return;
    }
    const int32_t v = valueX100;
    const int32_t whole = v / 100;
    int32_t frac = v % 100;
    if (frac < 0) frac = -frac;
    p.print(static_cast<long>(whole));
    p.print('.');
    if (frac < 10) p.print('0');
    p.print(static_cast<long>(frac));
}

bool TeleStore::eventPassesAfter_(int32_t epoch, int32_t afterEpoch) const {
    if (afterEpoch == 0) return true;
    return epoch > afterEpoch;
}

bool TeleStore::shouldAccept_(TeleKindId kind, int16_t valueX100, uint32_t uptimeMs) const {
    (void)uptimeMs;
    const uint8_t k = static_cast<uint8_t>(kind);
    if (k >= static_cast<uint8_t>(TeleKindId::Count)) return false;
    if (!_haveLast[k]) return true;

    if (kindDiscrete_(kind)) {
        return valueX100 != _lastValX100[k];
    }

    float eps = (kind == TeleKindId::Voltage) ? Tele::VOLTAGE_EPS_V : Tele::TEMP_EPS_C;
    const int16_t epsX100 = (int16_t)lroundf(eps * 100.0f);
    const int16_t d = (int16_t)(valueX100 - _lastValX100[k]);
    const int16_t ad = (d < 0) ? (int16_t)(-d) : d;
    return ad >= epsX100;
}

bool TeleStore::pushRam_(TeleKindId kind, int16_t valueX100, uint32_t uptimeMs) {
    uint16_t& len = _bankLen[_activeBank];
    TeleEventRam* bank = _bank[_activeBank];

    if (kindCoalesces_(kind) && len > 0) {
        for (int i = (int)len - 1; i >= 0; i--) {
            TeleEventRam& slot = bank[i];
            if (slot.kind != static_cast<uint8_t>(kind)) continue;
            const uint32_t dt = (uptimeMs >= slot.uptimeMs) ? (uptimeMs - slot.uptimeMs)
                                                           : (slot.uptimeMs - uptimeMs);
            if (dt <= Tele::COALESCE_MS) {
                slot.valueX100 = valueX100;
                slot.uptimeMs = uptimeMs;
                _haveLast[static_cast<uint8_t>(kind)] = true;
                _lastValX100[static_cast<uint8_t>(kind)] = valueX100;
                _lastUptimeMs[static_cast<uint8_t>(kind)] = uptimeMs;
                _dirty = true;
                return true;
            }
            break;
        }
    }

    if (len >= Tele::RAM_CAP) {
        const uint8_t other = (uint8_t)(1u - _activeBank);
        if (_bankLen[other] == 0) {
            _activeBank = other;
            len = _bankLen[_activeBank];
            bank = _bank[_activeBank];
        }
        if (len >= Tele::RAM_CAP) {
            memmove(&bank[0], &bank[1], (size_t)(Tele::RAM_CAP - 1) * sizeof(TeleEventRam));
            len = Tele::RAM_CAP - 1;
            _dropped++;
            logger.log(LogModule::TeleStore, "ingest drop fifo dropped=%lu\n", (unsigned long)_dropped);
        }
    }

    bank[len].uptimeMs = uptimeMs;
    bank[len].kind = static_cast<uint8_t>(kind);
    bank[len].valueX100 = valueX100;
    len++;
    _bankLen[_activeBank] = len;

    _haveLast[static_cast<uint8_t>(kind)] = true;
    _lastValX100[static_cast<uint8_t>(kind)] = valueX100;
    _lastUptimeMs[static_cast<uint8_t>(kind)] = uptimeMs;
    _dirty = true;
    return true;
}

bool TeleStore::ingest(TeleKindId kind, float value, uint32_t uptimeMs, bool mqttOnline) {
    (void)mqttOnline;
    const int16_t vx = scaleValue_(kind, value);
    if (!shouldAccept_(kind, vx, uptimeMs)) return false;
    if (!pushRam_(kind, vx, uptimeMs)) {
        _dropped++;
        return false;
    }
    return true;
}

uint16_t TeleStore::ramUsed() const {
    return (uint16_t)(_bankLen[0] + _bankLen[1]);
}

bool TeleStore::hasPending() const {
    if (_packInFlight) return true;
    if (_segCount > 0) return true;
    if (_bankLen[0] > 0 || _bankLen[1] > 0) return true;
    return false;
}

bool TeleStore::hasPendingAfter(int32_t afterEpoch) const {
    if (!_anchor.valid && _segCount == 0) return false;

    for (uint8_t i = 0; i < Tele::FLASH_SEGMENTS_MAX; i++) {
        const uint8_t idx = (uint8_t)((_segHead + i) % Tele::FLASH_SEGMENTS_MAX);
        if (!_segs[idx].used) continue;
        uint16_t n = 0;
        if (!loadSegmentEvents_(idx, s_evScratch, Tele::RAM_CAP, &n)) continue;
        for (uint16_t j = 0; j < n; j++) {
            if (eventPassesAfter_(s_evScratch[j].epoch, afterEpoch)) return true;
        }
    }

    if (!_anchor.valid) return false;

    for (uint8_t b = 0; b < Tele::RAM_BANKS; b++) {
        const uint16_t len = _bankLen[b];
        for (uint16_t i = 0; i < len; i++) {
            const int32_t t = epochFromUptime(_bank[b][i].uptimeMs);
            if (t != 0 && eventPassesAfter_(t, afterEpoch)) return true;
        }
    }
    return false;
}

void TeleStore::scanSegments_() {
    _segCount = 0;
    _segHead = 0;
    _segTail = 0;
    for (uint8_t i = 0; i < Tele::FLASH_SEGMENTS_MAX; i++) {
        _segs[i] = SegMeta{};
        char path[24];
        if (!pathForSlot(i, path, sizeof(path))) continue;
        if (!fileSystem.exists(path)) continue;
        char buf[sizeof(SegHeader)];
        size_t len = 0;
        if (!fileSystem.readFile(path, buf, len, sizeof(buf))) continue;
        if (len < sizeof(SegHeader)) {
            fileSystem.deleteFile(path);
            continue;
        }
        SegHeader hdr{};
        memcpy(&hdr, buf, sizeof(hdr));
        if (hdr.magic != Tele::FLASH_MAGIC || hdr.version != Tele::FLASH_VERSION) {
            fileSystem.deleteFile(path);
            continue;
        }
        _segs[i].used = true;
        _segs[i].count = hdr.count;
        strlcpy(_segs[i].path, path, sizeof(_segs[i].path));
        _segCount++;
    }
    _segHead = 0;
    _segTail = 0;
    bool found = false;
    for (uint8_t i = 0; i < Tele::FLASH_SEGMENTS_MAX; i++) {
        if (!_segs[i].used) continue;
        if (!found) {
            _segHead = i;
            found = true;
        }
        _segTail = (uint8_t)((i + 1u) % Tele::FLASH_SEGMENTS_MAX);
    }
}

bool TeleStore::writeSegment_(const TeleEventFlash* ev, uint16_t n, char* pathOut, size_t pathCap) {
    if (!ev || n == 0) return false;
    if (!fileSystem.isInitialized()) return false;
    (void)fileSystem.mkdir(Tele::FLASH_DIR);
    if (_segCount >= Tele::FLASH_SEGMENTS_MAX) {
        deleteSegment_(_segHead);
    }

    uint8_t slot = 0;
    bool got = false;
    for (uint8_t i = 0; i < Tele::FLASH_SEGMENTS_MAX; i++) {
        const uint8_t idx = (uint8_t)((_segTail + i) % Tele::FLASH_SEGMENTS_MAX);
        if (!_segs[idx].used) {
            slot = idx;
            got = true;
            break;
        }
    }
    if (!got) {
        deleteSegment_(_segHead);
        slot = _segHead;
    }

    char path[24];
    if (!pathForSlot(slot, path, sizeof(path))) return false;

    SegHeader hdr{};
    hdr.magic = Tele::FLASH_MAGIC;
    hdr.version = Tele::FLASH_VERSION;
    hdr.reserved = 0;
    hdr.count = n;
    hdr.crc = calculateCRC16(reinterpret_cast<const uint8_t*>(ev), (size_t)n * sizeof(TeleEventFlash));

    const size_t total = sizeof(hdr) + (size_t)n * sizeof(TeleEventFlash);
    if (total > sizeof(s_fsScratch)) return false;
    memcpy(s_fsScratch, &hdr, sizeof(hdr));
    memcpy(s_fsScratch + sizeof(hdr), ev, (size_t)n * sizeof(TeleEventFlash));

    if (!fileSystem.atomicWrite(path, reinterpret_cast<const char*>(s_fsScratch), total)) {
        logger.log(LogModule::TeleStore, "spill_fail path=%s n=%u\n", path, (unsigned)n);
        _spillFail++;
        return false;
    }

    _segs[slot].used = true;
    _segs[slot].count = n;
    strlcpy(_segs[slot].path, path, sizeof(_segs[slot].path));
    if (_segCount == 0) _segHead = slot;
    _segTail = (uint8_t)((slot + 1u) % Tele::FLASH_SEGMENTS_MAX);
    _segCount++;
    if (pathOut && pathCap) strlcpy(pathOut, path, pathCap);
    return true;
}

bool TeleStore::loadSegmentEvents_(uint8_t segIdx, TeleEventFlash* out, uint16_t cap, uint16_t* nOut) const {
    if (nOut) *nOut = 0;
    if (segIdx >= Tele::FLASH_SEGMENTS_MAX || !_segs[segIdx].used || !out || cap == 0) return false;

    size_t len = 0;
    if (!fileSystem.readFile(_segs[segIdx].path, reinterpret_cast<char*>(s_fsScratch), len, sizeof(s_fsScratch))) {
        return false;
    }
    if (len < sizeof(SegHeader)) return false;
    SegHeader hdr{};
    memcpy(&hdr, s_fsScratch, sizeof(hdr));
    if (hdr.magic != Tele::FLASH_MAGIC || hdr.version != Tele::FLASH_VERSION) return false;
    const size_t need = sizeof(hdr) + (size_t)hdr.count * sizeof(TeleEventFlash);
    if (len < need) return false;
    const uint16_t crc = calculateCRC16(s_fsScratch + sizeof(hdr), (size_t)hdr.count * sizeof(TeleEventFlash));
    if (crc != hdr.crc) {
        logger.log(LogModule::TeleStore, "seg crc fail %s — discard\n", _segs[segIdx].path);
        return false;
    }
    const uint16_t n = (hdr.count <= cap) ? hdr.count : cap;
    memcpy(out, s_fsScratch + sizeof(hdr), (size_t)n * sizeof(TeleEventFlash));
    if (nOut) *nOut = n;
    return true;
}

void TeleStore::deleteSegment_(uint8_t segIdx) {
    if (segIdx >= Tele::FLASH_SEGMENTS_MAX || !_segs[segIdx].used) return;
    fileSystem.deleteFile(_segs[segIdx].path);
    _segs[segIdx] = SegMeta{};
    if (_segCount > 0) _segCount--;
    if (_segHead == segIdx) {
        for (uint8_t i = 0; i < Tele::FLASH_SEGMENTS_MAX; i++) {
            const uint8_t idx = (uint8_t)((segIdx + 1u + i) % Tele::FLASH_SEGMENTS_MAX);
            if (_segs[idx].used) {
                _segHead = idx;
                return;
            }
        }
        _segHead = 0;
        _segTail = 0;
    }
}

bool TeleStore::spillActiveBank_(uint32_t nowMs) {
    if (!_anchor.valid) {
        logger.log(LogModule::TeleStore, "spill skip: no anchor\n");
        return false;
    }
    const uint8_t bank = _activeBank;
    const uint16_t n = _bankLen[bank];
    if (n == 0) return false;

    for (uint16_t i = 0; i < n; i++) {
        s_evScratch[i].epoch = epochFromUptime(_bank[bank][i].uptimeMs);
        s_evScratch[i].kind = _bank[bank][i].kind;
        s_evScratch[i].valueX100 = _bank[bank][i].valueX100;
    }
    if (!writeSegment_(s_evScratch, n, nullptr, 0)) return false;

    _bankLen[bank] = 0;
    _spillCount++;
    _lastSpillMs = nowMs;
    _dirty = (_bankLen[0] > 0 || _bankLen[1] > 0);
    logger.log(LogModule::TeleStore, "spill ok n=%u count=%lu\n", (unsigned)n, (unsigned long)_spillCount);
    if (_bankLen[(uint8_t)(1u - bank)] < Tele::RAM_CAP) {
        _activeBank = (uint8_t)(1u - bank);
    }
    return true;
}

void TeleStore::tickPersist(uint32_t nowMs, bool rebootSpill) {
    if (!_packInFlight && _reclaimThrough > 0) {
        // One flash segment per tick — keeps SIM800 RX drained during large pulls.
        bool more = false;
        (void)discardRamThrough_(_reclaimThrough);
        (void)discardFlashThrough_(_reclaimThrough, 1, &more);
        if (!more) _reclaimThrough = 0;
        espHalFeedWdt();
    }

    if (_packInFlight) return;
    const uint16_t activeLen = _bankLen[_activeBank];
    if (activeLen == 0 && !rebootSpill && _reclaimThrough == 0) return;

    const bool full = activeLen >= Tele::RAM_CAP;
    const bool partialDue =
        _dirty && activeLen > 0 && _anchor.valid &&
        (_lastSpillMs == 0 || (nowMs - _lastSpillMs) >= Tele::SPILL_MIN_INTERVAL_MS);

    if (!_anchor.valid) return;

    if (full || rebootSpill || partialDue) {
        if (activeLen == 0) return;
        (void)spillActiveBank_(nowMs);
    }
}

void TeleStore::requestReclaimThrough(int32_t afterEpoch) {
    if (afterEpoch <= 0) return;
    if (afterEpoch > _reclaimThrough) _reclaimThrough = afterEpoch;
}

void TeleStore::trimOldestSegments(uint8_t keepMax) {
    while (_segCount > keepMax) {
        deleteSegment_(_segHead);
    }
}

uint32_t TeleStore::discardRamThrough_(int32_t afterEpoch) {
    if (afterEpoch == 0 || !_anchor.valid) return 0;

    uint32_t removed = 0;
    for (uint8_t b = 0; b < Tele::RAM_BANKS; b++) {
        TeleEventRam* bank = _bank[b];
        uint16_t len = _bankLen[b];
        uint16_t w = 0;
        for (uint16_t r = 0; r < len; r++) {
            const int32_t t = epochFromUptime(bank[r].uptimeMs);
            if (t > 0 && t <= afterEpoch) {
                removed++;
                continue;
            }
            if (w != r) bank[w] = bank[r];
            w++;
        }
        _bankLen[b] = w;
    }
    _dirty = (_bankLen[0] > 0 || _bankLen[1] > 0);
    return removed;
}

uint32_t TeleStore::discardFlashThrough_(int32_t afterEpoch, uint8_t maxSegments, bool* moreOut) {
    if (moreOut) *moreOut = false;
    if (afterEpoch == 0 || maxSegments == 0) return 0;

    uint32_t removed = 0;
    uint8_t processed = 0;
    while (_segCount > 0 && processed < maxSegments) {
        espHalFeedWdt();
        const uint8_t idx = _segHead;
        if (!_segs[idx].used) break;

        uint16_t n = 0;
        if (!loadSegmentEvents_(idx, s_evScratch, Tele::RAM_CAP, &n)) {
            deleteSegment_(idx);
            processed++;
            continue;
        }

        uint16_t keepN = 0;
        uint16_t cutN = 0;
        for (uint16_t i = 0; i < n; i++) {
            if (s_evScratch[i].epoch > 0 && s_evScratch[i].epoch <= afterEpoch) {
                cutN++;
            } else if (s_evScratch[i].epoch > afterEpoch) {
                if (keepN != i) s_evScratch[keepN] = s_evScratch[i];
                keepN++;
            }
            // epoch==0 (unanchored) — drop on reclaim
        }

        // Head is oldest and fully newer than after ⇒ rest of ring is newer. Stop.
        if (cutN == 0 && keepN == n) {
            break;
        }

        removed += cutN;
        deleteSegment_(idx);
        if (keepN > 0) {
            if (!writeSegment_(s_evScratch, keepN, nullptr, 0)) {
                _spillFail++;
            }
        }
        processed++;
    }

    if (moreOut && _segCount > 0) {
        const uint8_t idx = _segHead;
        if (_segs[idx].used) {
            uint16_t n = 0;
            if (loadSegmentEvents_(idx, s_evScratch, Tele::RAM_CAP, &n)) {
                for (uint16_t i = 0; i < n; i++) {
                    if (s_evScratch[i].epoch > 0 && s_evScratch[i].epoch <= afterEpoch) {
                        *moreOut = true;
                        break;
                    }
                }
            } else {
                *moreOut = true; // corrupt head still needs a pass
            }
        }
    }
    return removed;
}

uint32_t TeleStore::discardThrough(int32_t afterEpoch, uint8_t maxFlashSegments) {
    if (afterEpoch == 0) return 0;
    if (_packInFlight) return 0;
    bool more = false;
    const uint32_t r =
        discardRamThrough_(afterEpoch) + discardFlashThrough_(afterEpoch, maxFlashSegments, &more);
    if (more) {
        requestReclaimThrough(afterEpoch);
    } else if (_reclaimThrough > 0 && afterEpoch >= _reclaimThrough) {
        _reclaimThrough = 0;
    }
    return r;
}

uint8_t TeleStore::encodePackJsonAfter(Print& p, int32_t afterEpoch, uint8_t maxEvents) {
    if (_packInFlight) return 0;
    if (maxEvents < Tele::PACK_EVENTS_MIN) maxEvents = Tele::PACK_EVENTS_MIN;
    if (maxEvents > Tele::PACK_EVENTS_MAX) maxEvents = Tele::PACK_EVENTS_MAX;

    struct WireEv {
        int32_t epoch;
        uint8_t kind;
        int16_t valueX100;
        bool fromFlash{false};
        uint8_t segIdx{0};
        uint16_t evOff{0};
        uint8_t bank{0};
        uint16_t ramOff{0};
    };
    WireEv wire[Tele::PACK_EVENTS_MAX];
    uint8_t packed = 0;

    PackCursor cur{};
    cur.droppedAtEncode = _dropped;

    auto tryAddFlash = [&](uint8_t segIdx, uint16_t off, const TeleEventFlash& e) -> bool {
        if (packed >= maxEvents) return false;
        if (!eventPassesAfter_(e.epoch, afterEpoch)) return false;
        wire[packed].epoch = e.epoch;
        wire[packed].kind = e.kind;
        wire[packed].valueX100 = e.valueX100;
        wire[packed].fromFlash = true;
        wire[packed].segIdx = segIdx;
        wire[packed].evOff = off;
        packed++;
        return true;
    };

    auto tryAddRam = [&](uint8_t bank, uint16_t off, const TeleEventRam& e) -> bool {
        if (packed >= maxEvents) return false;
        if (!_anchor.valid) return false;
        const int32_t t = epochFromUptime(e.uptimeMs);
        if (t == 0) return false;
        if (!eventPassesAfter_(t, afterEpoch)) return false;
        wire[packed].epoch = t;
        wire[packed].kind = e.kind;
        wire[packed].valueX100 = e.valueX100;
        wire[packed].fromFlash = false;
        wire[packed].bank = bank;
        wire[packed].ramOff = off;
        packed++;
        return true;
    };

    for (uint8_t i = 0; i < Tele::FLASH_SEGMENTS_MAX && packed < maxEvents; i++) {
        const uint8_t idx = (uint8_t)((_segHead + i) % Tele::FLASH_SEGMENTS_MAX);
        if (!_segs[idx].used) continue;
        uint16_t n = 0;
        if (!loadSegmentEvents_(idx, s_evScratch, Tele::RAM_CAP, &n)) {
            deleteSegment_(idx);
            continue;
        }
        for (uint16_t j = 0; j < n && packed < maxEvents; j++) {
            (void)tryAddFlash(idx, j, s_evScratch[j]);
        }
        if (packed >= maxEvents) {
            cur.fromFlash = true;
            cur.segIdx = idx;
            cur.flashOff = wire[packed - 1].evOff + 1;
            break;
        }
    }

    if (packed < maxEvents) {
        const uint8_t order[2] = {(uint8_t)(1u - _activeBank), _activeBank};
        for (uint8_t oi = 0; oi < 2 && packed < maxEvents; oi++) {
            const uint8_t b = order[oi];
            const uint16_t len = _bankLen[b];
            for (uint16_t j = 0; j < len && packed < maxEvents; j++) {
                (void)tryAddRam(b, j, _bank[b][j]);
            }
        }
        if (packed > 0 && !wire[packed - 1].fromFlash) {
            cur.fromFlash = false;
            cur.bank = wire[packed - 1].bank;
            cur.ramOff = (uint16_t)(wire[packed - 1].ramOff + 1u);
        }
    }

    if (packed == 0) return 0;

    bool c = false;
    p.print('{');
    if (cur.droppedAtEncode > 0) {
        p.print("\"dropped\":");
        p.print(static_cast<unsigned long>(cur.droppedAtEncode));
        c = true;
    }
    if (c) p.print(',');
    p.print("\"samples\":[");
    for (uint8_t i = 0; i < packed; i++) {
        if (i) p.print(',');
        p.print('{');
        p.print("\"t\":");
        p.print(static_cast<long>(wire[i].epoch));
        p.print(",\"");
        p.print(kindWire_(static_cast<TeleKindId>(wire[i].kind)));
        p.print("\":");
        emitSampleValue_(p, wire[i].kind, wire[i].valueX100);
        p.print('}');
    }
    p.print("]}");

    cur.packed = packed;
    for (uint8_t i = 0; i < packed; i++) {
        if (wire[i].epoch > cur.maxEpoch) cur.maxEpoch = wire[i].epoch;
    }
    _pack = cur;
    _packInFlight = true;
    return packed;
}

uint8_t TeleStore::encodePackJson(Print& p, uint8_t maxEvents) {
    return encodePackJsonAfter(p, 0, maxEvents);
}

void TeleStore::markPackDelivered() {
    if (!_packInFlight) return;
    if (_pack.droppedAtEncode > 0) {
        if (_dropped >= _pack.droppedAtEncode) {
            _dropped -= _pack.droppedAtEncode;
        } else {
            _dropped = 0;
        }
    }
    _packInFlight = false;
    _pack = PackCursor{};
}

void TeleStore::abandonPack() {
    _packInFlight = false;
    _pack = PackCursor{};
}