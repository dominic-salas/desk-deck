#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace deck {

using namespace colour;

namespace {

void icon(Canvas& c, const Icon& i, int x, int y, uint16_t colour) {
    c.mask(x, y, i.size, i.size, i.bits, colour);
}

int text(Canvas& c, const Font& f, int x, int base, const char* s, uint16_t colour) {
    return drawText(c, f, x, base, s, colour);
}
void right(Canvas& c, const Font& f, int x, int base, const char* s, uint16_t colour) {
    drawText(c, f, x - textWidth(f, s), base, s, colour);
}

void number(char (&out)[12], int value) {
    if (value < 0)
        snprintf(out, sizeof out, "--");
    else
        snprintf(out, sizeof out, "%d", value);
}

void span(char (&out)[24], int minutes) {
    if (minutes < 1)
        snprintf(out, sizeof out, "just now");
    else if (minutes < 60)
        snprintf(out, sizeof out, "%d min", minutes);
    else
        snprintf(out, sizeof out, "%d h", minutes / 60);
}

struct Stat {
    const char* name;
    const char* title;
    const char* unit;
};
const Stat kStat[4] = {{"CPU", "CPU load", "%"},
                       {"Temp", "CPU temperature", "\x7f"},
                       {"RAM", "Memory in use", "%"},
                       {"GPU", "Graphics load", "%"}};

int reading(const Model& m, int i) {
    int v = i == 0 ? m.stats.cpu : i == 1 ? m.stats.temp : i == 2 ? m.stats.ram : m.stats.gpu;
    return v < 0 ? -1 : int(lroundf(m.shown[i]));
}
const Icon& statIcon(int i, int size) {
    if (size == 15) return i == 0 ? iconCpu15 : i == 1 ? iconTemp15 : i == 2 ? iconRam15 : iconGpu15;
    if (size == 16) return i == 0 ? iconCpu16 : i == 1 ? iconTemp16 : i == 2 ? iconRam16 : iconGpu16;
    return i == 0 ? iconCpu18 : i == 1 ? iconTemp18 : i == 2 ? iconRam18 : iconGpu18;
}

// The info and note icons at 19 (rows) or 24 (banner) pixels.
const Icon* infoIcon(InfoIcon key, bool big) {
    switch (key) {
        case InfoIcon::Printer: return big ? &iconPrinter24 : &iconPrinter19;
        case InfoIcon::Globe: return big ? &iconGlobe24 : &iconGlobe21;
        case InfoIcon::App: return big ? &iconApp24 : &iconApp21;
        case InfoIcon::Model: return big ? &iconModel24 : &iconModel19;
        case InfoIcon::Disk: return big ? &iconDisk24 : &iconDisk19;
        case InfoIcon::Server: return big ? &iconServer24 : &iconServer19;
        case InfoIcon::Film: return big ? &iconFilm24 : &iconFilm19;
        case InfoIcon::Warning: return big ? &iconWarning24 : &iconWarning19;
        case InfoIcon::Backup: return big ? &iconBackup24 : &iconBackup19;
        case InfoIcon::Cube: return big ? &iconCube24 : &iconCube19;
        case InfoIcon::Ai: return big ? &iconAi24 : &iconAi20;
        case InfoIcon::Check: return big ? &iconCheck24 : &iconCheck19;
        case InfoIcon::Stop: return big ? &iconStop24 : &iconStop19;
        case InfoIcon::Clock: return big ? &iconClock24 : &iconClock19;
        case InfoIcon::Gpu: return big ? &iconGpu24 : &iconGpu19;
        case InfoIcon::Temp: return big ? &iconTemp24 : &iconTemp18;
        case InfoIcon::None: break;
    }
    return nullptr;
}

// One AI as a bar: a rising light works, full green has output ready, full red
// needs you, split amber stopped, a stub is quiet.
void lane(Canvas& c, State s, int x, int y, int w, int h, uint32_t now, int k) {
    if (!c.touches(x, y, w, h)) return;
    if (s == State::Need) {
        c.fill(x, y, w, h, now % 625 < 312 ? kRed : kRedDeep);
    } else if (s == State::Fail) {
        c.fill(x, y, w, h * 42 / 100, kWarn);
        c.fill(x, y + h * 58 / 100, w, h - h * 58 / 100, kWarn);
    } else if (s == State::Done) {
        c.fill(x, y, w, h, kOk);
    } else if (s == State::Idle) {
        c.fill(x, y + h - 5, w, 5, kTrack);
    } else {
        c.fill(x, y, w, h, kTrack);
        float phase = fmodf(now % 100000 * 0.0007f + k * 0.31f, 1.0f);
        int light = h * 45 / 100, at = y + h - int((h + light) * phase);
        int a = at > y ? at : y, b = at + light < y + h ? at + light : y + h;
        if (b > a) c.fill(x, a, w, b - a, kBright);
    }
}

void thumb(Canvas& c, const Model& m, int page) {
    if (!m.overflow[page]) return;
    int length = kBodyH * kBodyH / (kBodyH + m.overflow[page]);
    c.fill(317, (kBodyH - length) * m.scroll[page] / m.overflow[page], 3, length, grey(0x8a));
}

bool down(const Model& m, Hit kind, int index = 0) {
    return m.pressed.kind == kind && m.pressed.index == index;
}

}  // namespace

void Ui::paintPage(int page, Canvas& c) {
    c.fill(0, 0, kScreenW, kBodyH, kBg);
    switch (Page(page)) {
        case Page::Ai: ai(c); break;
        case Page::Home: home(c); break;
        case Page::Buttons: buttons(c); break;
        case Page::Pc: pc(c); break;
        case Page::More: more(c); break;
        case Page::None: break;
    }
    thumb(c, app_.model(), page);
}

// ---- Home ----

void Ui::home(Canvas& c) {
    const Model& m = app_.model();
    if (m.timeKnown && c.touches(0, 8, 176, 84)) {
        uint32_t minute = m.local / 60 % 1440;
        int hour = int(minute / 60) % 12;
        char clock[8];
        snprintf(clock, sizeof clock, "%d:%02d", hour ? hour : 12, int(minute % 60));
        const Font& f = strlen(clock) > 4 ? fontNum70 : fontNum80;
        text(c, f, 10, 68, clock, kBright);
        // civil date from days since 1970 (Howard Hinnant's algorithm)
        uint32_t days = m.local / 86400, z = days + 719468, era = z / 146097;
        uint32_t doe = z - era * 146097;
        uint32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
        uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
        int day = int(doy - (153 * mp + 2) / 5 + 1), month = int(mp < 10 ? mp + 3 : mp - 9);
        static const char* const weekdays[] = {"Sunday", "Monday", "Tuesday", "Wednesday",
                                               "Thursday", "Friday", "Saturday"};
        static const char* const months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                             "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
        char date[32];
        snprintf(date, sizeof date, "%s, %s %d", weekdays[(days + 4) % 7], months[(month - 1) % 12], day);
        text(c, fontSemi15, 12, 87, date, kDim);
    }

    int work = 0, done = 0, stopped = 0, need = 0, waiting = 0;
    for (int i = 0; i < m.rowCount; ++i) {
        State s = m.rows[i].state;
        work += s == State::Work, done += s == State::Done;
        stopped += s == State::Fail;
        if (s == State::Need) ++(m.rows[i].cleared ? waiting : need);
    }
    const int x0 = geo::kLanesX;
    icon(c, iconAi26, x0, 12, kBright);
    int wide = m.rowCount > 6 ? 8 : 11, gap = m.rowCount > 6 ? 4 : 5;
    for (int i = 0; i < m.rowCount && i < 8; ++i)
        if (m.rows[i].state == State::Need && m.rows[i].cleared)
            c.fill(x0 + 36 + i * (wide + gap), geo::kLanesY, wide, geo::kLaneH, grey(0x77));
        else
            lane(c, m.rows[i].state, x0 + 36 + i * (wide + gap), geo::kLanesY, wide, geo::kLaneH, m.now, i);
    char line[32];
    if (m.total < 0) {
        text(c, fontBold20, x0, 64, "--", kDim);
    } else {
        if (work)
            snprintf(line, sizeof line, "%d working", work);
        else if (done)
            snprintf(line, sizeof line, "%d ready", done);
        else if (waiting)
            snprintf(line, sizeof line, "%d waiting", waiting);
        else
            snprintf(line, sizeof line, "All quiet");
        text(c, fontBold20, x0, 64, line, kBright);
        if (stopped) {
            snprintf(line, sizeof line, "%d stopped", stopped);
            text(c, fontBold16, x0, 84, line, kWarn);
        } else if (work && done) {
            snprintf(line, sizeof line, "%d ready", done);
            text(c, fontBold16, x0, 84, line, kOk);
        } else {
            text(c, fontSemi15, x0, 84, work ? "none need you" : "nothing running", kDim);
        }
    }

    // AIs that wait take the right half and leave the clock alone
    if (m.redShown > 0) {
        int width = int(lroundf(140 * m.redShown)), q = app_.newestNeed();
        Rect old = c.narrow(kScreenW - width, 0, width, 93);
        c.fill(180, 0, 140, 93, down(m, Hit::Hero) ? kRedDown : kRed);
        if (q >= 0) {
            icon(c, iconAi22, 190, 9, kInk);
            if (need > 1)
                snprintf(line, sizeof line, "%d need you", need);
            else
                snprintf(line, sizeof line, "needs you");
            text(c, fontBold17, 218, 26, line, kInk);
            // a long name drops a size before it is cut
            const Font& big = textWidth(fontCond32, m.rows[q].name) > 122 ? fontCond24 : fontCond32;
            drawTextFitted(c, big, 190, 58, m.rows[q].name, 122, kInk);
            int minutes = app_.minutes(q);
            if (need > 1) {
                snprintf(line, sizeof line, "and %d more", need - 1);
                text(c, fontSemi16, 190, 80, line, kInk);
            } else if (minutes >= 0) {
                char age[24];
                span(age, minutes);
                snprintf(line, sizeof line, "for %s", minutes < 1 ? "a moment" : age);
                text(c, fontSemi16, 190, 80, line, kInk);
            }
        }
        c.clip = old;
    }
    c.fill(0, 93, kScreenW, 1, kLine);

    for (int i = 0; i < 4; ++i) {
        int x = i * 80;
        if (!c.touches(x, geo::kStatY, 80, geo::kStatH)) continue;
        bool isHot = app_.flagged(i);
        if (isHot)
            c.fill(x, geo::kStatY, 80, 50, kWarn);
        else if (down(m, Hit::Stat, i))
            c.fill(x, geo::kStatY, 80, 50, kRaised);
        if (i) c.fill(x, geo::kStatY, 1, 50, kLine);
        uint16_t ink = isHot ? kInk : kBright;
        icon(c, statIcon(i, 15), x + 9, 100, isHot ? kInk : kDim);
        text(c, fontSemi14, x + 28, 112, kStat[i].name, isHot ? kInk : kDim);
        char value[12];
        number(value, reading(m, i));
        int end = text(c, fontNum29, x + 9, 137, value, ink);
        if (reading(m, i) >= 0) text(c, fontBold16, end + 1, 137, kStat[i].unit, ink);
        int bar = i ? 79 : 80, part = reading(m, i) < 0 ? 0 : reading(m, i);
        c.fill(x + (i ? 1 : 0), 141, bar, 3, isHot ? rgb(0xa06c1c) : kRaised);
        c.fill(x + (i ? 1 : 0), 141, 80 * (part > 100 ? 100 : part) / 100, 3, ink);
    }
    c.fill(0, 144, kScreenW, 1, kLine);

    for (int i = 0; i < 2; ++i) {
        const Rect& r = i ? geo::kAllBig : geo::kMicBig;
        if (!c.touches(r.x, r.y, r.w, r.h)) continue;
        bool muted = (i ? m.audio.all : m.audio.mic) == 1;
        bool pressed = down(m, i ? Hit::BigAll : Hit::BigMic);
        uint16_t fill = muted ? (pressed ? grey(0xcf) : kBright) : (pressed ? kTrack : kPanel);
        uint16_t ink = muted ? kInk : kBright;
        c.roundRect(r, 3, fill, muted ? fill : kLine);
        const Icon& glyph = i ? (muted ? iconAllOff26 : iconAll26) : (muted ? iconMicOff26 : iconMic26);
        icon(c, glyph, r.x + 11, r.y + 9, ink);
        text(c, fontBold17, r.x + 47, r.y + 20, i ? "Mic + sound" : "Mic", ink);
        Button key = i ? Button::All : Button::Mic;
        const char* state = muted ? "Muted" : (i ? m.audio.all : m.audio.mic) == 0 ? "On" : "--";
        if (m.flashing && m.flashKey == key && m.answer != Answer::Waiting)
            state = m.answer == Answer::Sent ? "Sent" : "Didn't work";
        text(c, fontSemi15, r.x + 47, r.y + 37, state, muted ? kInk : kDim);
    }
}

// ---- AI ----

void Ui::ai(Canvas& c) {
    const Model& m = app_.model();
    AiList list = app_.aiList();
    if (m.total < 0) text(c, fontBold17, 12, 26, "--", kDim);
    if (m.total == 0) {
        text(c, fontBold17, 12, 30, "No AI connected yet", kBright);
        text(c, fontSemi16, 12, 54, "docs/AI.md on the PC says how.", kDim);
    }
    for (int i = 0; i < list.count; ++i) {
        const AiItem& item = list.items[i];
        const Session& s = m.rows[item.row];
        int y = item.y;
        if (!c.touches(0, y, kScreenW, item.h)) continue;
        bool pressed = down(m, Hit::Row, item.row);
        if (item.card) {
            c.fill(0, y, kScreenW, item.h, pressed ? kRedDown : kRed);
            icon(c, iconNeed24, 12, y + 11, kInk);
            drawTextFitted(c, fontCond28, 46, y + 32, s.name, 182, kInk);
            uint16_t face = down(m, Hit::Clear, item.row) ? grey(0x3a) : kInk;
            c.roundRect({236, int16_t(y + 4), 76, 40}, 3, face, face);
            drawTextCentred(c, fontBold17, 274, y + 30, "Clear", kBright);
            char age[24], line[56] = "Waiting for you on the PC";
            int minutes = app_.minutes(item.row);
            if (minutes >= 1) {
                span(age, minutes);
                snprintf(line, sizeof line, "Waiting for you on the PC, %s", age);
            }
            text(c, fontSemi17, 13, y + 67, line, kInk);
        } else {
            if (pressed) c.fill(0, y, kScreenW, item.h, kRaised);
            const bool waiting = s.state == State::Need;  // not yet dealt with, it is a card
            if (waiting)
                c.fill(6, y + 7, 7, 27, grey(0x77));
            else
                lane(c, s.state, 6, y + 7, 7, 27, m.now, item.row);
            const Icon* glyph = infoIcon(s.icon, true);
            icon(c, glyph ? *glyph : iconAi24, 22, y + 8, waiting ? kDim : kBright);
            const char* word = waiting ? "Waiting"
                               : s.state == State::Fail ? "Stopped"
                               : s.state == State::Done ? "Ready"
                                                        : "Working";
            uint16_t colour = waiting ? kDim
                              : s.state == State::Fail ? kWarn
                              : s.state == State::Done ? kOk
                                                       : kBright;
            int edge = 308;
            int minutes = app_.minutes(item.row);
            if (minutes >= 0) {
                char age[24];
                span(age, minutes);
                right(c, fontSemi15, edge, y + 27, age, kDim);
                edge -= textWidth(fontSemi15, age) + 7;
            }
            right(c, fontBold17, edge, y + 27, word, colour);
            int room = edge - textWidth(fontBold17, word) - 8 - 54;
            drawTextFitted(c, fontCond24, 54, y + 29, s.name, room, waiting ? kDim : kBright);
        }
        c.fill(0, y + item.h - 1, kScreenW, 1, kLine);
    }
    if (list.quietY >= 0 && c.touches(0, list.quietY, kScreenW, geo::kQuietH)) {
        char names[kMaxRows * (kNameLen + 2)] = "";
        for (int i = 0; i < m.rowCount; ++i) {
            if (m.rows[i].state != State::Idle) continue;
            size_t n = strlen(names);
            snprintf(names + n, sizeof names - n, "%s%s", n ? ", " : "", m.rows[i].name);
        }
        text(c, fontBold16, 12, list.quietY + 26, "Quiet", kDim);
        drawTextFitted(c, fontSemi16, 64, list.quietY + 26, names, 244, kDim);
    }
}

// ---- Buttons ----

void Ui::buttons(Canvas& c) {
    const Model& m = app_.model();
    const Rect f = geo::kVolume;
    if (c.touches(f.x, f.y, f.w, f.h)) {
        c.roundRect(f, 3, kPanel, kLine);
        int filled = m.volume < 0 ? 0 : (f.h - 2) * m.volume / 100;
        int edge = f.y + f.h - 1 - filled;
        c.fill(f.x + 1, edge, f.w - 2, filled, m.audio.all == 1 ? grey(0x77) : kBright);
        char value[12];
        number(value, m.volume);
        // the label is drawn twice, bright above the fill and dark inside it
        for (int pass = 0; pass < 2; ++pass) {
            uint16_t ink = pass ? kInk : kBright;
            Rect old = pass ? c.narrow(f.x, edge, f.w, f.y + f.h - edge)
                            : c.narrow(f.x, f.y, f.w, edge - f.y);
            icon(c, m.audio.all == 1 ? iconAllOff26 : iconAll26, f.x + 17, f.y + 10, ink);
            drawTextCentred(c, fontBold15, f.x + 30, f.y + 52, "Volume", ink);
            drawTextCentred(c, fontCond32, f.x + 30, f.y + f.h - 12, value, ink);
            c.clip = old;
        }
    }
    static const char* const names[kButtons] = {"Mic",  "Mic + sound",  "Back",           "Play",
                                                "Skip", "Task Manager", "Capture screen", "Monitors off"};
    static const Icon* const glyphs[kButtons] = {&iconMic26,  &iconAll26,  &iconBack32, &iconPlay32,
                                                 &iconSkip32, &iconTask32, &iconSnip32, &iconScreens32};
    for (int i = 0; i < kButtons; ++i) {
        Rect r = geo::keyRect(i);
        if (!c.touches(r.x, r.y, r.w, r.h)) continue;
        bool wide = i < 2, muted = wide && (i ? m.audio.all : m.audio.mic) == 1;
        bool pressed = down(m, Hit::Key, i);
        uint16_t fill = muted ? (pressed ? grey(0xcf) : kBright) : (pressed ? kTrack : kPanel);
        uint16_t ink = muted ? kInk : kBright;
        c.roundRect(r, 3, fill, muted ? fill : kLine);
        bool flash = m.flashing && m.flashKey == kKeys[i] && m.answer != Answer::Waiting;
        bool sent = flash && m.answer == Answer::Sent;
        int o = pressed ? 1 : 0;
        const char* label = sent ? "Sent" : flash ? "Failed" : muted ? (i ? "All muted" : "Mic muted") : names[i];
        if (wide) {
            icon(c, muted ? (i ? iconAllOff26 : iconMicOff26) : *glyphs[i], r.x + 5, r.y + 10 + o, ink);
            text(c, fontBold15, r.x + 33, r.y + 29 + o, label, ink);
            continue;
        }
        icon(c, sent ? iconDone32 : *glyphs[i], r.x + r.w / 2 - 16, r.y + 4 + o, ink);
        char first[24], second[24];
        int lines = wrapText(fontBold15, label, r.w - 4, first, second, sizeof first);
        int cx = r.x + r.w / 2, base = r.y + 49 + o;
        drawTextCentred(c, fontBold15, cx, base, first, ink);
        if (lines > 1) drawTextCentred(c, fontBold15, cx, base + 14, second, ink);
    }
}

// ---- PC ----

void Ui::pc(Canvas& c) {
    const Model& m = app_.model();
    int sel = m.stat;
    bool isHot = app_.flagged(sel);
    uint16_t colour = isHot ? kWarn : kBright;
    if (c.touches(0, 0, kScreenW, geo::kTileY)) {
        icon(c, statIcon(sel, 18), 12, 12, kDim);
        text(c, fontSemi16, 36, 26, kStat[sel].title, kDim);
        char value[12];
        number(value, reading(m, sel));
        int end = text(c, fontNum84, 10, 92, value, colour);
        bool degrees = sel == 1;
        if (reading(m, sel) >= 0)
            text(c, fontNum36, end + 3, degrees ? 68 : 92, degrees ? "\x7f""C" : "%", colour);

        const int x0 = 150, x1 = 310, y0 = 14, y1 = 112;
        auto height = [&](int v) { return y1 - float(y1 - y0) * (v > 100 ? 100 : v) / 100; };
        int peak = -1;
        for (int i = 0; i < kHistory; ++i) {
            int v = m.history[sel][i];
            if (v != kNoSample && v > peak) peak = v;
        }
        if (peak >= 0) {
            char line[32];
            snprintf(line, sizeof line, "Peak %d%s in 5 min", peak, kStat[sel].unit);
            text(c, fontSemi15, 12, 114, line, kDim);
        }
        c.fill(x0, y1, x1 - x0, 1, grey(0x55));
        if (c.touches(x0, y0 - 4, x1 - x0 + 5, y1 - y0 + 8)) {
            for (int x = x0; x < x1; ++x) {
                int v = m.history[sel][(x - x0) * (kHistory - 1) / (x1 - x0 - 1)];
                if (v == kNoSample) continue;
                int top = int(height(v));
                c.fill(x, top, 1, y1 - top, grey(0x30));
            }
            const float step = float(x1 - x0) / (kHistory - 1);
            for (int i = 1; i < kHistory; ++i) {
                int a = m.history[sel][i - 1], b = m.history[sel][i];
                if (a == kNoSample || b == kNoSample) continue;
                c.line(x0 + (i - 1) * step, height(a), x0 + i * step, height(b), 2, colour);
            }
            int last = m.history[sel][kHistory - 1];
            if (last != kNoSample) c.arc(x1, height(last), 4, 4, 0, 360, colour);
        }
    }
    for (int i = 0; i < 4; ++i) {
        int x = i * 80;
        if (!c.touches(x, geo::kTileY, 80, geo::kTileH)) continue;
        bool on = i == sel, warm = app_.flagged(i);
        c.fill(x, geo::kTileY, 80, geo::kTileH, on || down(m, Hit::Tile, i) ? kRaised : kBg);
        if (i) c.fill(x, geo::kTileY, 1, geo::kTileH, kLine);
        c.fill(x, geo::kTileY, 80, on ? 3 : 1, on ? kBright : kLine);
        icon(c, statIcon(i, 16), x + 10, 135, on ? kBright : kDim);
        text(c, fontBold15, x + 31, 148, kStat[i].name, on ? kBright : kDim);
        char value[12];
        number(value, reading(m, i));
        int end = text(c, fontNum34, x + 10, 182, value, warm ? kWarn : kBright);
        if (reading(m, i) >= 0) text(c, fontBold17, end + 1, 182, kStat[i].unit, warm ? kWarn : kBright);
        int part = reading(m, i) < 0 ? 0 : reading(m, i) > 100 ? 100 : reading(m, i);
        c.fill(x + 10, 190, 60, 4, kTrack);
        c.fill(x + 10, 190, 60 * part / 100, 4, warm ? kWarn : kBright);
    }
}

// ---- More ----

void Ui::more(Canvas& c) {
    const Model& m = app_.model();
    int y = -m.scroll[int(Page::More)];
    if (m.clearAll) {
        if (c.touches(0, y, kScreenW, geo::kClearAllH)) {
            if (down(m, Hit::ClearAll)) c.fill(0, y, kScreenW, geo::kClearAllH, kRaised);
            drawTextCentred(c, fontBold17, 160, y + 23, "Clear all", app_.flags() ? kBright : grey(0x77));
            c.fill(0, y + geo::kClearAllH - 1, kScreenW, 1, kLine);
        }
        y += geo::kClearAllH;
    }
    for (int i = 0; i < m.infoCount; ++i, y += geo::kInfoH) {
        const InfoRow& r = m.info[m.infoOrder[i]];
        if (!c.touches(0, y, kScreenW, geo::kInfoH)) continue;
        uint16_t colour = r.level ? kWarn : kBright;
        if (down(m, Hit::Info, m.infoOrder[i])) c.fill(0, y, kScreenW, geo::kInfoH, kRaised);
        if (const Icon* glyph = infoIcon(r.icon, false)) icon(c, *glyph, 12, y + 8, colour);
        text(c, fontSemi17, 42, y + 24, r.label, kDim);
        int room = 320 - 60 - textWidth(fontSemi17, r.label);
        int w = textWidth(fontBold17, r.value);
        if (w <= room)
            right(c, fontBold17, 308, y + 24, r.value, colour);
        else
            drawTextFitted(c, fontBold17, 308 - room, y + 24, r.value, room, colour);
        c.fill(0, y + geo::kInfoH - 1, kScreenW, 1, kLine);
    }
}

// ---- the bar ----

void Ui::paintFixed(Canvas& c) {
    const Model& m = app_.model();
    c.fill(0, kBodyH, kScreenW, kBarH, kBg);
    c.fill(0, kBodyH, kScreenW, 1, kLine);
    static const char* const names[kPages] = {"AI", "Home", "Buttons", "PC", "More"};
    static const Icon* const icons[kPages] = {&iconAi18, &iconHouse18, &iconApp18, &iconCpu18, &iconDots18};
    // a tab with something not yet cleared has a bar along its bottom edge
    const bool bars[kPages] = {app_.newestNeed() >= 0,
                               false,
                               false,
                               app_.flagged(0) || app_.flagged(1) || app_.flagged(2) || app_.flagged(3),
                               app_.flags() > 0};

    // the highlight slides with the page, and stops short of the gaming strip
    float at = m.position < 0 ? 0 : m.position > kPages - 1 ? kPages - 1 : m.position;
    int hx = int(lroundf(at * geo::kTabW));
    c.fill(hx, kBodyH, geo::kTabW, kBarH, kRaised);
    c.fill(hx, kBodyH, geo::kTabW, 3, kBright);

    for (int i = 0; i < kPages; ++i) {
        bool on = 1 - fabsf(m.position - i) > 0.5f, need = i == int(Page::Ai) && bars[i];
        uint16_t colour = on ? kBright : need ? kRed : rgb(0xa8a8a4);
        int x = geo::tabX(i), centre = x + geo::kTabW / 2;
        icon(c, *icons[i], centre - 9, kBodyH + 4, colour);
        drawTextCentred(c, fontBar, centre, kBodyH + 33, names[i], colour);
        if (bars[i]) c.fill(x + 4, kScreenH - 4, geo::kTabW - 8, 4, need ? kRed : kWarn);
    }
    // The gaming bar fills all the room right of the tabs. Its colours also differ in
    // brightness: dark green is free, bright amber busy, near black unknown.
    const int gx = geo::kTabW * kPages;
    c.fill(gx, kBodyH, kScreenW - gx, kBarH,
           m.game == Game::Free ? kFree : m.game == Game::Busy ? kWarn : kRaised);
}

// ---- over everything ----

void Ui::note(Canvas& c) {
    const Model& m = app_.model();
    const Note& n = m.note;
    int y = -52 + int(lroundf(52 * m.noteShown));
    if (!c.touches(0, y, kScreenW, 52)) return;
    uint16_t accent = n.warn ? kWarn : kBright;
    c.fill(0, y, kScreenW, 50, kRaised);
    c.fill(0, y + 50, kScreenW, 2, accent);
    if (const Icon* glyph = infoIcon(n.icon, true)) icon(c, *glyph, 14, y + 13, accent);
    drawTextFitted(c, fontBold18, 50, y + 22, n.name, 258, kBright);
    drawTextFitted(c, fontSemi15, 50, y + 40, n.line, 258, kDim);
}

void Ui::alert(Canvas& c) {
    const Model& m = app_.model();
    const Alert& a = m.alert;
    c.fill(0, 0, kScreenW, kScreenH, kRed);
    icon(c, iconAi26, 14, 14, kInk);
    text(c, fontBold20, 50, 34, "Needs you", kInk);
    drawTextFitted(c, fontCond52, 13, 90, a.name, 294, kInk);
    text(c, fontSemi19, 14, 122, "Waiting for you on the PC", kInk);
    bool go = m.pressed.kind == Hit::AlertGo, later = m.pressed.kind == Hit::AlertLater;
    uint16_t face = go ? grey(0x3a) : kInk;
    c.roundRect(geo::kAlertGo, 3, face, face);
    drawTextCentred(c, fontBold19, 107, 211, a.opens ? "Open on my PC" : "Seen", kBright);
    c.roundRect(geo::kAlertLater, 3, later ? kRedDown : kRed, kInk);
    drawTextCentred(c, fontBold19, 260, 211, "Later", kInk);
}

void Ui::calibration(Canvas& s) {
    const Model& m = app_.model();
    char line[40];
    s.fill(0, 0, kScreenW, kScreenH, kBg);
    drawTextCentred(s, fontBold18, 160, 62, "Touch calibration", kBright);
    snprintf(line, sizeof line, "Tap the cross (%d of %d)", m.calStep + 1, kCalPoints);
    drawTextCentred(s, fontSemi17, 160, 88, line, kBright);
    drawTextCentred(s, fontSemi15, 160, 156, "Colours look wrong?", kDim);
    snprintf(line, sizeof line, "Press BOOT to change (mode %d)", m.colourMode + 1);
    drawTextCentred(s, fontSemi15, 160, 174, line, kDim);
    // swatches that show at once whether red and blue are swapped or inverted
    s.fill(127, 186, 20, 12, kRed);
    s.fill(150, 186, 20, 12, kOk);
    s.fill(173, 186, 20, 12, kBright);
    Point p = calibrationTarget(m.calStep);
    s.fill(p.x - 10, p.y, 21, 1, kBright);
    s.fill(p.x, p.y - 10, 1, 21, kBright);
}

void Ui::paintOverlay(Canvas& c) {
    const Model& m = app_.model();
    if (m.calibrating) {
        calibration(c);
        return;
    }
    if (m.noteShown > 0) note(c);
    if (m.alertShown <= 0) return;

    // the alert opens as a circle from the AI tab
    const float cx = geo::tabX(int(Page::Ai)) + geo::kTabW / 2.0f, cy = kBodyH + 20.0f, r = m.alertShown * 380;
    const Rect area = c.clip;
    float fx = fabsf(area.x - cx), fy = fabsf(area.y - cy);
    float gx = fabsf(area.x + area.w - cx), gy = fabsf(area.y + area.h - cy);
    float farX = fx > gx ? fx : gx, farY = fy > gy ? fy : gy;
    if (farX * farX + farY * farY <= r * r) {
        alert(c);
        return;
    }
    constexpr int kBand = 4;
    for (int bx = area.x; bx < area.x + area.w; bx += kBand) {
        float dx = bx + kBand / 2.0f - cx;
        if (dx * dx >= r * r) continue;
        int half = int(sqrtf(r * r - dx * dx));
        Rect old = c.narrow(bx, int(cy) - half, kBand, 2 * half + 1);
        if (c.clip.w && c.clip.h) alert(c);
        c.clip = old;
    }
}

}  // namespace deck
