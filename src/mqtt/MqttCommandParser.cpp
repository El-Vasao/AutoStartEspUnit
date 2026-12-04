#include "mqtt/MqttCommandParser.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

namespace {

void copyTo(char* dst, size_t dstCap, const char* src) {
    if (!dst || dstCap == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t i = 0;
    while (src[i] && i + 1 < dstCap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

uint8_t parseU8(const char* v) {
    if (!v || !*v) return 0;
    char* end = nullptr;
    unsigned long n = strtoul(v, &end, 10);
    if (!end || *end != '\0' || n > 255u) return 0;
    return static_cast<uint8_t>(n);
}

uint16_t parseU16(const char* v) {
    if (!v || !*v) return 0;
    char* end = nullptr;
    unsigned long n = strtoul(v, &end, 10);
    if (!end || *end != '\0' || n > 65535u) return 0;
    return static_cast<uint16_t>(n);
}

uint32_t parseU32(const char* v) {
    if (!v || !*v) return 0;
    char* end = nullptr;
    unsigned long n = strtoul(v, &end, 10);
    if (!end || *end != '\0') return 0;
    return static_cast<uint32_t>(n);
}

bool parseBoolToken(const char* v, bool* out) {
    if (!v || !out) return false;
    if (strcmp(v, "true") == 0 || strcmp(v, "1") == 0) {
        *out = true;
        return true;
    }
    if (strcmp(v, "false") == 0 || strcmp(v, "0") == 0) {
        *out = false;
        return true;
    }
    return false;
}

void skipWs(const char*& p) {
    while (*p && isspace((unsigned char)*p)) p++;
}

bool idCharsetOk(const char* s) {
    if (!s || !*s) return false;
    for (const char* p = s; *p; ++p) {
        const unsigned char c = (unsigned char)*p;
        if (!(isalnum(c) || c == '_' || c == '-')) return false;
    }
    return true;
}

bool readJsonStringContent(const char*& p, char* out, size_t outCap) {
    if (!out || outCap == 0) return false;
    size_t w = 0;
    while (*p && *p != '"') {
        if (*p == '\\') {
            p++;
            if (!*p) return false;
            if (w + 1 >= outCap) return false;
            out[w++] = *p++;
        } else {
            if (w + 1 >= outCap) return false;
            out[w++] = *p++;
        }
    }
    if (*p != '"') return false;
    p++;
    out[w] = '\0';
    return true;
}

enum class Key : uint8_t {
    None,
    Id,
    Cmd,
    Program,
    Name,
    Ref,
    Enabled,
    Epoch,
    After,
    Op,
    Bytes,
    Crc,
    I,
    N,
    Path,
    Value,
    Data,
};

Key keyFrom(const char* k) {
    if (strcmp(k, "id") == 0) return Key::Id;
    if (strcmp(k, "cmd") == 0) return Key::Cmd;
    if (strcmp(k, "program") == 0) return Key::Program;
    if (strcmp(k, "name") == 0) return Key::Name;
    if (strcmp(k, "ref") == 0) return Key::Ref;
    if (strcmp(k, "enabled") == 0) return Key::Enabled;
    if (strcmp(k, "epoch") == 0) return Key::Epoch;
    if (strcmp(k, "after") == 0) return Key::After;
    if (strcmp(k, "op") == 0) return Key::Op;
    if (strcmp(k, "bytes") == 0) return Key::Bytes;
    if (strcmp(k, "crc") == 0) return Key::Crc;
    if (strcmp(k, "i") == 0) return Key::I;
    if (strcmp(k, "n") == 0) return Key::N;
    if (strcmp(k, "path") == 0) return Key::Path;
    if (strcmp(k, "value") == 0) return Key::Value;
    if (strcmp(k, "data") == 0) return Key::Data;
    return Key::None;
}

MqttSetName setNameFrom(const char* n) {
    if (strcmp(n, "thermostat") == 0) return MqttSetName::Thermostat;
    if (strcmp(n, "battery_saver") == 0) return MqttSetName::BatterySaver;
    if (strcmp(n, "input") == 0) return MqttSetName::Input;
    if (strcmp(n, "trigger") == 0) return MqttSetName::Trigger;
    if (strcmp(n, "temp_trigger") == 0) return MqttSetName::TempTrigger;
    if (strcmp(n, "wifi_ap") == 0) return MqttSetName::WifiAp;
    return MqttSetName::None;
}

MqttDebugOp debugOpFrom(const char* o) {
    if (strcmp(o, "begin") == 0) return MqttDebugOp::Begin;
    if (strcmp(o, "put") == 0) return MqttDebugOp::Put;
    if (strcmp(o, "commit") == 0) return MqttDebugOp::Commit;
    if (strcmp(o, "abort") == 0) return MqttDebugOp::Abort;
    if (strcmp(o, "get") == 0) return MqttDebugOp::Get;
    if (strcmp(o, "set") == 0) return MqttDebugOp::Set;
    if (strcmp(o, "reset") == 0) return MqttDebugOp::Reset;
    if (strcmp(o, "delete") == 0) return MqttDebugOp::Delete;
    return MqttDebugOp::None;
}

MqttCommandKind cmdFrom(const char* c) {
    // Byte-exact lower-case command names (no aliases).
    if (strcmp(c, "run") == 0) return MqttCommandKind::Run;
    if (strcmp(c, "stop") == 0) return MqttCommandKind::Stop;
    if (strcmp(c, "prglist") == 0) return MqttCommandKind::List;
    if (strcmp(c, "status") == 0) return MqttCommandKind::Status;
    if (strcmp(c, "seq") == 0) return MqttCommandKind::Seq;
    if (strcmp(c, "set") == 0) return MqttCommandKind::Set;
    if (strcmp(c, "set_time") == 0) return MqttCommandKind::SetTime;
    if (strcmp(c, "hwmap") == 0) return MqttCommandKind::HwMap;
    if (strcmp(c, "trigmap") == 0) return MqttCommandKind::TrigMap;
    if (strcmp(c, "telemetry") == 0) return MqttCommandKind::Telemetry;
    if (strcmp(c, "reboot") == 0) return MqttCommandKind::Reboot;
    if (strcmp(c, "cfg") == 0) return MqttCommandKind::Cfg;
    if (strcmp(c, "prg") == 0) return MqttCommandKind::Prg;
    if (strcmp(c, "modem_reboot") == 0) return MqttCommandKind::ModemReboot;
    return MqttCommandKind::None;
}

} // namespace

bool mqttExtractReqId(const char* json, char* out, size_t outCap) {
    if (!json || !out || outCap < 2) return false;
    out[0] = '\0';
    const char* p = strstr(json, "\"id\"");
    if (!p) return false;
    p += 4;
    skipWs(p);
    if (*p != ':') return false;
    p++;
    skipWs(p);
    if (*p != '"') return false;
    p++;
    return readJsonStringContent(p, out, outCap) && out[0] != '\0' && strlen(out) <= MqttCmd::ID_MAX_LEN;
}

bool mqttExtractDebugDataB64(const char* json, char* out, size_t outCap) {
    if (!json || !out || outCap < 2) return false;
    out[0] = '\0';
    const char* p = strstr(json, "\"data\"");
    if (!p) return false;
    p += 6;
    skipWs(p);
    if (*p != ':') return false;
    p++;
    skipWs(p);
    if (*p != '"') return false;
    p++;
    return readJsonStringContent(p, out, outCap);
}

bool parseMqttCommandJson(const char* json, MqttCommand& out) {
    out = MqttCommand{};
    if (!json || !*json) return false;

    const char* p = json;
    skipWs(p);
    if (*p != '{') return false;
    p++;

    char cmdStr[24]{};
    char nameStr[24]{};
    char opStr[16]{};
    bool gotCmd = false;
    bool gotChunkI = false;
    bool gotChunkN = false;

    for (;;) {
        skipWs(p);
        if (*p == '}') {
            p++;
            skipWs(p);
            if (*p != '\0') return false;
            break;
        }
        if (*p != '"') return false;
        p++;

        char keybuf[16];
        if (!readJsonStringContent(p, keybuf, sizeof keybuf)) return false;

        skipWs(p);
        if (*p != ':') return false;
        p++;
        skipWs(p);

        const Key key = keyFrom(keybuf);

        if (*p == '"') {
            p++;
            // data may be long — skip into throwaway if not a small field
            if (key == Key::Data) {
                char skip[MqttDebugLimits::CHUNK_B64_MAX + 1];
                if (!readJsonStringContent(p, skip, sizeof skip)) return false;
            } else {
                char vbuf[48];
                if (!readJsonStringContent(p, vbuf, sizeof vbuf)) return false;
                switch (key) {
                    case Key::Id:
                        if (vbuf[0] == '\0' || strlen(vbuf) > MqttCmd::ID_MAX_LEN || !idCharsetOk(vbuf)) return false;
                        copyTo(out.id, sizeof(out.id), vbuf);
                        break;
                    case Key::Cmd:
                        copyTo(cmdStr, sizeof(cmdStr), vbuf);
                        gotCmd = true;
                        break;
                    case Key::Name:
                        copyTo(nameStr, sizeof(nameStr), vbuf);
                        break;
                    case Key::Op:
                        copyTo(opStr, sizeof(opStr), vbuf);
                        break;
                    case Key::Crc:
                        copyTo(out.debugCrcHex, sizeof(out.debugCrcHex), vbuf);
                        break;
                    case Key::Path:
                        copyTo(out.debugPath, sizeof(out.debugPath), vbuf);
                        break;
                    case Key::Value:
                        copyTo(out.debugValue, sizeof(out.debugValue), vbuf);
                        break;
                    case Key::Program:
                        out.programId = parseU8(vbuf);
                        break;
                    case Key::Ref:
                        out.ref = parseU16(vbuf);
                        break;
                    case Key::Enabled: {
                        bool b = false;
                        if (!parseBoolToken(vbuf, &b)) return false;
                        out.enabled = b;
                        out.hasEnabled = true;
                        break;
                    }
                    default:
                        break;
                }
            }
        } else if (*p == 't' || *p == 'f') {
            char vbuf[8]{};
            size_t i = 0;
            while (*p && isalpha((unsigned char)*p) && i + 1 < sizeof(vbuf)) vbuf[i++] = *p++;
            vbuf[i] = '\0';
            if (key == Key::Enabled) {
                bool b = false;
                if (!parseBoolToken(vbuf, &b)) return false;
                out.enabled = b;
                out.hasEnabled = true;
            }
        } else {
            const char* n0 = p;
            if (*p == '-') p++;
            while (*p && (isdigit((unsigned char)*p))) p++;
            const size_t nlen = static_cast<size_t>(p - n0);
            char nbuf[16];
            if (nlen == 0 || nlen >= sizeof nbuf) return false;
            memcpy(nbuf, n0, nlen);
            nbuf[nlen] = '\0';
            if (key == Key::Program) out.programId = parseU8(nbuf);
            else if (key == Key::Ref) out.ref = parseU16(nbuf);
            else if (key == Key::Epoch) {
                char* end = nullptr;
                unsigned long n = strtoul(nbuf, &end, 10);
                if (end && *end == '\0') {
                    out.epoch = static_cast<uint32_t>(n);
                    out.hasEpoch = true;
                }
            } else if (key == Key::After) {
                char* end = nullptr;
                long n = strtol(nbuf, &end, 10);
                if (end && *end == '\0') {
                    out.after = static_cast<int32_t>(n);
                    out.hasAfter = true;
                }
            } else if (key == Key::Enabled) {
                bool b = false;
                if (!parseBoolToken(nbuf, &b)) return false;
                out.enabled = b;
                out.hasEnabled = true;
            } else if (key == Key::Bytes) {
                out.debugBytes = parseU32(nbuf);
                out.hasDebugBytes = true;
            } else if (key == Key::I) {
                out.debugChunkI = parseU16(nbuf);
                gotChunkI = true;
            } else if (key == Key::N) {
                out.debugChunkN = parseU16(nbuf);
                gotChunkN = true;
            }
        }

        skipWs(p);
        if (*p == ',') {
            p++;
            continue;
        }
        if (*p == '}') {
            p++;
            skipWs(p);
            if (*p != '\0') return false;
            break;
        }
        return false;
    }

    if (!gotCmd || out.id[0] == '\0') return false;
    out.kind = cmdFrom(cmdStr);
    if (out.kind == MqttCommandKind::None) return false;
    if (out.kind == MqttCommandKind::Set) {
        out.setName = setNameFrom(nameStr);
    }
    if (out.kind == MqttCommandKind::Cfg || out.kind == MqttCommandKind::Prg) {
        out.debugOp = debugOpFrom(opStr);
        out.hasDebugChunk = gotChunkI && gotChunkN;
    }
    return true;
}
