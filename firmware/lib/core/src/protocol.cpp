#include "protocol.h"

#include <ArduinoJson.h>
#include <string.h>

namespace deck {

bool LineReader::feed(char c) {
    if (done_) {
        done_ = false;
        len_ = 0;
    }
    if (c == '\n') {
        bool ok = !overflow_ && len_ > 0;
        overflow_ = false;
        if (ok && buf_[len_ - 1] == '\r') --len_;
        if (!ok || len_ == 0) {
            len_ = 0;
            return false;
        }
        buf_[len_] = '\0';
        done_ = true;
        return true;
    }
    if (overflow_) return false;
    if (len_ >= kMaxLine) {
        overflow_ = true;
        len_ = 0;
        return false;
    }
    buf_[len_++] = c;
    return false;
}

namespace {

// Tracks how far the parser read, so trailing garbage can be rejected.
struct CountingReader {
    const char* data;
    size_t length;
    size_t pos;
    int read() { return pos < length ? static_cast<unsigned char>(data[pos++]) : -1; }
    size_t readBytes(char* out, size_t n) {
        size_t i = 0;
        for (; i < n && pos < length; ++i) out[i] = data[pos++];
        return i;
    }
};

// Printable ASCII and the degree sign; anything else becomes '?' or is dropped.
template <size_t N>
void copyText(char (&dst)[N], const char* src) {
    size_t n = 0;
    while (src && *src && n + 1 < N) {
        unsigned char c = static_cast<unsigned char>(*src++);
        if (c >= 32 && c < 127) {
            dst[n++] = char(c);
        } else if (c >= 0x80) {
            if (c == 0xC2 && static_cast<unsigned char>(*src) == 0xB0) {
                dst[n++] = kDegree;
            } else {
                dst[n++] = '?';
            }
            while ((static_cast<unsigned char>(*src) & 0xC0) == 0x80) ++src;
        }
    }
    dst[n] = '\0';
}

// Ids are echoed back to the PC, so they are taken exactly or not at all.
bool copyId(char (&dst)[kIdLen + 1], JsonVariantConst v) {
    const char* s = v.as<const char*>();
    if (!s) return false;
    size_t n = strlen(s);
    if (n == 0 || n > kIdLen) return false;
    for (size_t i = 0; i < n; ++i)
        if (s[i] < 32 || s[i] > 126) return false;
    memcpy(dst, s, n + 1);
    return true;
}

int16_t reading(JsonVariantConst v) {
    if (!v.is<long>()) return -1;
    long n = v.as<long>();
    return n < 0 ? -1 : n > 999 ? 999 : int16_t(n);
}

int8_t flag(JsonVariantConst v) { return v.is<bool>() ? int8_t(v.as<bool>()) : int8_t(-1); }

InfoIcon iconOf(const char* key) {
    for (size_t i = 0; key && i < sizeof kInfoIconKeys / sizeof *kInfoIconKeys; ++i)
        if (!strcmp(key, kInfoIconKeys[i])) return InfoIcon(i + 1);
    return InfoIcon::None;
}

Page pageOf(const char* key) {
    static const char* const names[kPages] = {"ai", "home", "buttons", "pc", "more"};
    for (int i = 0; key && i < kPages; ++i)
        if (!strcmp(key, names[i])) return Page(i);
    return Page::None;
}

// A whole number within [0, max], else -1.
long within(JsonVariantConst v, long max) {
    if (!v.is<long>()) return -1;
    long n = v.as<long>();
    return n < 0 ? -1 : n > max ? max : n;
}

constexpr const char* kButtonKeys[kButtons] = {"mic",     "all",  "task", "play",   "snip",
                                                "screens", "back", "skip", "hotkey"};

State stateOf(const char* s) {
    if (!s) return State::Idle;
    if (!strcmp(s, "need")) return State::Need;
    if (!strcmp(s, "fail")) return State::Fail;
    if (!strcmp(s, "work")) return State::Work;
    if (!strcmp(s, "done")) return State::Done;
    if (!strcmp(s, "wait")) return State::Wait;
    if (!strcmp(s, "maybe")) return State::Maybe;
    if (!strcmp(s, "odd")) return State::Odd;
    return State::Idle;
}

size_t finish(const JsonDocument& doc, char* out, size_t cap) {
    return serializeJson(doc, out, cap);
}

}  // namespace

bool parseLine(const char* line, size_t length, Message& out) {
    if (length == 0 || length > kMaxLine) return false;
    JsonDocument doc;
    CountingReader reader{line, length, 0};
    if (deserializeJson(doc, reader)) return false;
    for (size_t i = reader.pos; i < length; ++i)
        if (line[i] != ' ' && line[i] != '\t' && line[i] != '\r') return false;

    const char* t = doc["t"].as<const char*>();
    if (!t) return false;
    memset(&out, 0, sizeof out);

    if (!strcmp(t, "hi")) {
        out.type = MsgType::Hi;
    } else if (!strcmp(t, "stats")) {
        out.type = MsgType::Stats;
        out.stats = {reading(doc["cpu"]), reading(doc["temp"]), reading(doc["ram"]),
                     reading(doc["gpu"])};
    } else if (!strcmp(t, "audio")) {
        out.type = MsgType::Audio;
        out.audio = {flag(doc["mic"]), flag(doc["all"]), int8_t(within(doc["vol"], 100))};
    } else if (!strcmp(t, "media")) {
        out.type = MsgType::Media;
        out.playing = doc["on"] == true;
        copyText(out.song, doc["title"].as<const char*>());
        copyText(out.artist, doc["artist"].as<const char*>());
    } else if (!strcmp(t, "ai")) {
        out.type = MsgType::Ai;
        JsonArrayConst list = doc["s"].as<JsonArrayConst>();
        if (list.isNull()) return false;
        for (JsonVariantConst row : list) {
            if (out.count >= kMaxRows) break;
            Session& s = out.rows[out.count];
            if (!copyId(s.id, row[0])) continue;
            copyText(s.name, row[1].as<const char*>());
            s.state = stateOf(row[2].as<const char*>());
            s.minutes = int16_t(within(row[3], 30000));
            s.icon = iconOf(row[4].as<const char*>());
            s.opens = row[5] | false;
            s.cleared = (row[6] | 0) == 1;
            ++out.count;
        }
        copyText(out.lost, doc["lost"].as<const char*>());
        long n = doc["n"] | 0L;
        out.total = n < out.count ? out.count : n > 999 ? 999 : int(n);
    } else if (!strcmp(t, "alert") || !strcmp(t, "clear")) {
        out.type = t[0] == 'a' ? MsgType::Alert : MsgType::Clear;
        if (!copyId(out.alert.id, doc["id"])) return false;
        copyText(out.alert.name, doc["name"].as<const char*>());
        out.alert.opens = doc["opens"] | false;
    } else if (!strcmp(t, "flip")) {
        out.type = MsgType::Flip;
        if (!doc["on"].is<bool>()) return false;
        out.on = doc["on"].as<bool>();
    } else if (!strcmp(t, "note")) {
        out.type = MsgType::Note;
        Note& n = out.note;
        copyText(n.name, doc["name"].as<const char*>());
        copyText(n.line, doc["line"].as<const char*>());
        if (!n.name[0]) return false;
        n.icon = iconOf(doc["icon"].as<const char*>());
        n.go = pageOf(doc["go"].as<const char*>());
        n.warn = doc["warn"] | false;
        n.hot = doc["hot"] | false;
    } else if (!strcmp(t, "time")) {
        out.type = MsgType::Time;
        if (!doc["epoch"].is<uint32_t>()) return false;
        out.epoch = doc["epoch"].as<uint32_t>();
        long off = doc["off"] | 0L;
        out.offset = int16_t(off < -1440 ? -1440 : off > 1440 ? 1440 : off);
    } else if (!strcmp(t, "game")) {
        out.type = MsgType::Game;
        const char* g = doc["s"] | "";
        out.game = !strcmp(g, "free") ? Game::Free : !strcmp(g, "busy") ? Game::Busy : Game::Unknown;
        copyText(out.why.reason, doc["why"].as<const char*>());
        copyText(out.why.last, doc["last"].as<const char*>());
        for (int i = 0; i < kUses; ++i) out.why.use[i] = reading(doc["use"][i]);
        out.why.tuned = doc["tuned"] | false;
    } else if (!strcmp(t, "fit")) {
        out.type = MsgType::Fit;
        copyText(out.why.reason, doc["line"].as<const char*>());
        if (!out.why.reason[0]) return false;
        out.on = doc["undo"] | false;
    } else if (!strcmp(t, "trace")) {
        out.type = MsgType::Trace;
        out.on = doc["on"] | false;
    } else if (!strcmp(t, "did")) {
        out.type = MsgType::Did;
        const char* k = doc["k"] | "";
        int key = 0;
        while (key < kButtons && strcmp(k, kButtonKeys[key])) ++key;
        if (key == kButtons) return false;
        out.key = Button(key);
        out.on = doc["ok"] | false;
    } else if (!strcmp(t, "info")) {
        out.type = MsgType::Info;
        JsonArrayConst list = doc["s"].as<JsonArrayConst>();
        if (list.isNull()) return false;
        for (JsonVariantConst row : list) {
            if (out.infoCount >= kInfoRows) break;
            InfoRow& r = out.info[out.infoCount];
            copyText(r.label, row[0].as<const char*>());
            copyText(r.value, row[1].as<const char*>());
            r.level = (row[2] | 0) == 1;
            r.icon = iconOf(row[3].as<const char*>());
            r.opens = row[4] | false;
            if (r.label[0]) ++out.infoCount;
        }
    } else {
        return false;
    }
    return true;
}

size_t encodeHello(char* out, size_t cap, const char* fw, const char* panel) {
    JsonDocument doc;
    doc["t"] = "hello";
    doc["v"] = 1;
    doc["fw"] = fw;
    doc["panel"] = panel;
    return finish(doc, out, cap);
}

size_t encodeButton(char* out, size_t cap, Button key) {
    JsonDocument doc;
    doc["t"] = "btn";
    doc["k"] = kButtonKeys[int(key)];
    return finish(doc, out, cap);
}

size_t encodeId(char* out, size_t cap, const char* type, const char* id) {
    JsonDocument doc;
    doc["t"] = type;
    doc["id"] = id;
    return finish(doc, out, cap);
}

size_t encodeBare(char* out, size_t cap, const char* type) {
    JsonDocument doc;
    doc["t"] = type;
    return finish(doc, out, cap);
}

// A label as the PC wrote it.
static void utf8(char (&text)[2 * kLabelLen + 1], const char* key) {
    size_t n = 0;
    for (; *key && n + 2 < sizeof text; ++key) {
        if (*key == kDegree)
            text[n++] = '\xc2', text[n++] = '\xb0';
        else
            text[n++] = *key;
    }
    text[n] = '\0';
}

size_t encodePage(char* out, size_t cap, const char* label) {
    char text[2 * kLabelLen + 1];
    utf8(text, label);
    JsonDocument doc;
    doc["t"] = "page";
    doc["k"] = text;
    return finish(doc, out, cap);
}

size_t encodeClear(char* out, size_t cap, const char* page, const char* key) {
    char text[2 * kLabelLen + 1];
    utf8(text, key);
    JsonDocument doc;
    doc["t"] = "clear";
    doc["p"] = page;
    doc["k"] = text;
    return finish(doc, out, cap);
}

size_t encodeFit(char* out, size_t cap, const char* verdict) {
    JsonDocument doc;
    doc["t"] = "fit";
    doc["v"] = verdict;
    return finish(doc, out, cap);
}

size_t encodeVolume(char* out, size_t cap, int volume, bool end) {
    JsonDocument doc;
    doc["t"] = "vol";
    doc["v"] = volume;
    if (end) doc["end"] = true;
    return finish(doc, out, cap);
}

}  // namespace deck
