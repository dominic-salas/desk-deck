#include "ui.h"

#include "glitch.h"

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

// Up to max lines; the last ends in ".." when the rest does not fit.
void paragraph(Canvas& c, const Font& f, int x, int base, int step, const char* s, int width, int max,
               uint16_t colour) {
    char rest[kReasonLen + 1];
    snprintf(rest, sizeof rest, "%s", s);
    for (int line = 0; line < max && rest[0]; ++line, base += step) {
        if (line == max - 1) {
            drawTextFitted(c, f, x, base, rest, width, colour);
            return;
        }
        char first[kReasonLen + 1], second[kReasonLen + 1];
        wrapText(f, rest, width, first, second, sizeof first);
        text(c, f, x, base, first, colour);
        snprintf(rest, sizeof rest, "%s", second);
    }
}

// One AI as a bar: a rising light works, full green has output ready, full red needs you,
// full white waits for you, a low white one may need you, split amber stopped, a stub is
// quiet. Four grey pieces: not known.
void lane(Canvas& c, State s, int x, int y, int w, int h, uint32_t now, int k) {
    if (!c.touches(x, y, w, h)) return;
    if (s == State::Need) {
        c.fill(x, y, w, h, now % 625 < 312 ? kRed : kRedDeep);
    } else if (s == State::Fail) {
        c.fill(x, y, w, h * 42 / 100, kWarn);
        c.fill(x, y + h * 58 / 100, w, h - h * 58 / 100, kWarn);
    } else if (s == State::Done) {
        c.fill(x, y, w, h, kOk);
    } else if (s == State::Wait) {
        c.fill(x, y, w, h, kBright);
    } else if (s == State::Maybe) {
        c.fill(x, y + h - h * 2 / 5, w, h * 2 / 5, kBright);
    } else if (s == State::Odd) {
        const int piece = (h - 9) / 4;
        for (int i = 0; i < 4; ++i) c.fill(x, y + h - piece - i * (piece + 3), w, piece, grey(0x5c));
    } else if (s == State::Idle) {
        c.fill(x, y + h - 5, w, 5, kTrack);
    } else {  // cells of 3 pixels, three of them lit, climbing
        const int cells = (h + 1) / 4, head = int((now / 90 + k * 2) % uint32_t(cells + 3));
        for (int i = 0; i < cells; ++i)
            c.fill(x, y + h - 3 - i * 4, w, 3, i <= head && i > head - 3 ? kBright : kTrack);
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

// Shows a box from its top or bottom edge on, behind one straight line.
template <class Paint>
void wipe(Canvas& c, const Rect& box, float shown, bool fromTop, Paint paint) {
    const int tall = int(lroundf(box.h * (1 - (1 - shown) * (1 - shown))));
    Rect old = c.narrow(box.x, fromTop ? box.y : box.y + box.h - tall, box.w, tall);
    if (c.clip.w && c.clip.h) paint();
    c.clip = old;
}

// What was there breaks up into pixels, and what comes gets clear.
template <class Paint>
void pixels(Canvas& c, const Rect& box, float shown, Paint paint) {
    if (shown >= 1) return paint();
    const PixelStep step = kPixels[int(shown * kPixelSteps)];
    if (step.fresh) paint();
    c.pixelate(box, step.size);
}

// Comes in pixels, and leaves behind a straight line.
template <class Paint>
void arrive(Canvas& c, const Rect& box, float shown, bool coming, bool fromTop, Paint paint) {
    if (coming)
        pixels(c, box, shown, paint);
    else
        wipe(c, box, shown, fromTop, paint);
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
    if (m.timeKnown && c.touches(0, 4, 176, geo::kTopH - 4)) {
        uint32_t minute = m.local / 60 % 1440;
        int hour = int(minute / 60) % 12;
        char clock[8];
        snprintf(clock, sizeof clock, "%d:%02d", hour ? hour : 12, int(minute % 60));
        text(c, fontNum70, 10, 52, clock, kBright);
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
        text(c, fontSemi15, 12, 68, date, kDim);
    }

    int work = 0, done = 0, stopped = 0, need = 0, waiting = 0, maybe = 0, odd = 0;
    for (int i = 0; i < m.rowCount; ++i) {
        State s = m.rows[i].state;
        work += s == State::Work, done += s == State::Done || s == State::Maybe;
        stopped += s == State::Fail, maybe += s == State::Maybe, odd += s == State::Odd;
        waiting += s == State::Wait;
        if (s == State::Need) ++(m.rows[i].cleared ? waiting : need);
    }
    const int x0 = geo::kLanesX;
    icon(c, iconAi26, x0, 6, kBright);
    // as many bars as there are AIs, in the 98 pixels beside the logo
    int each = m.rowCount > 6 ? 98 / m.rowCount : 16, gap = each > 12 ? 5 : each > 7 ? 3 : 2;
    int wide = each - gap;
    for (int i = 0; i < m.rowCount; ++i)
        if (m.rows[i].state == State::Need && m.rows[i].cleared)
            c.fill(x0 + 36 + i * (wide + gap), geo::kLanesY, wide, geo::kLaneH, grey(0x77));
        else
            lane(c, m.rows[i].state, x0 + 36 + i * (wide + gap), geo::kLanesY, wide, geo::kLaneH, m.now, i);
    char line[32];
    if (m.total < 0) {
        text(c, fontBold20, x0, 48, "--", kDim);
    } else {
        if (work)
            snprintf(line, sizeof line, "%d working", work);
        else if (done)
            snprintf(line, sizeof line, "%d ready", done);
        else if (waiting)
            snprintf(line, sizeof line, "%d waiting", waiting);
        else
            snprintf(line, sizeof line, odd ? "Not sure" : "All quiet");
        text(c, fontBold20, x0, 48, line, kBright);
        if (stopped) {
            snprintf(line, sizeof line, "%d stopped", stopped);
            text(c, fontBold16, x0, 66, line, kWarn);
        } else if (waiting && (work || done)) {
            snprintf(line, sizeof line, "%d waiting", waiting);
            text(c, fontBold16, x0, 66, line, kBright);
        } else if (maybe) {
            snprintf(line, sizeof line, "%d may need you", maybe);
            text(c, fontSemi15, x0, 66, line, kBright);
        } else if (work && done) {
            snprintf(line, sizeof line, "%d ready", done);
            text(c, fontBold16, x0, 66, line, kOk);
        } else if (m.lost[0]) {
            text(c, fontSemi15, x0, 66, "no AI can report", kDim);
        } else if (odd && !waiting) {
            snprintf(line, sizeof line, "%d not sure", odd);
            text(c, fontSemi15, x0, 66, work || done ? line : "no word for a while", kDim);
        } else {
            text(c, fontSemi15, x0, 66, work ? "none need you" : waiting ? "for you" : "nothing running", kDim);
        }
    }

    // AIs that wait take the right half and leave the clock alone
    if (m.redShown > 0) {
        int width = int(lroundf(140 * m.redShown)), q = app_.newestNeed();
        Rect old = c.narrow(kScreenW - width, 0, width, geo::kTopH);
        c.fill(180, 0, 140, geo::kTopH, down(m, Hit::Hero) ? kRedDown : kRed);
        if (q >= 0) {
            icon(c, iconAi22, 190, 3, kInk);
            if (need > 1)
                snprintf(line, sizeof line, "%d need you", need);
            else
                snprintf(line, sizeof line, "needs you");
            text(c, fontBold17, 218, 20, line, kInk);
            // a long name drops a size before it is cut
            const Font& big = textWidth(fontCond28, m.rows[q].name) > 122 ? fontCond24 : fontCond28;
            drawTextFitted(c, big, 190, 46, m.rows[q].name, 122, kInk);
            int minutes = app_.minutes(q);
            if (need > 1) {
                snprintf(line, sizeof line, "and %d more", need - 1);
                text(c, fontSemi16, 190, 65, line, kInk);
            } else if (minutes >= 0) {
                char age[24];
                span(age, minutes);
                snprintf(line, sizeof line, "for %s", minutes < 1 ? "a moment" : age);
                text(c, fontSemi16, 190, 65, line, kInk);
            }
        }
        c.clip = old;
    }
    c.fill(0, geo::kTopH, kScreenW, 1, kLine);

    for (int i = 0; i < 4; ++i) {
        int x = i * 80;
        if (!c.touches(x, geo::kStatY, 80, geo::kStatH)) continue;
        bool isHot = app_.flagged(i);
        if (isHot || down(m, Hit::Stat, i)) c.fill(x, geo::kStatY, 80, geo::kStatH, isHot ? kWarn : kRaised);
        if (i) c.fill(x, geo::kStatY, 1, geo::kStatH, kLine);
        uint16_t ink = isHot ? kInk : kBright;
        text(c, fontBar, x + 6, geo::kStatY + 18, kStat[i].name, isHot ? kInk : kDim);
        char value[12];
        number(value, reading(m, i));
        // three digits leave no room for the unit
        int unit = reading(m, i) < 0 || reading(m, i) > 99 ? 0 : textWidth(fontBold14, kStat[i].unit) + 1;
        int end = text(c, fontCond24, x + (unit ? 74 : 77) - unit - textWidth(fontCond24, value), geo::kStatY + 19, value, ink);
        if (unit) text(c, fontBold14, end + 1, geo::kStatY + 19, kStat[i].unit, ink);
        int part = reading(m, i) < 0 ? 0 : reading(m, i) > 100 ? 100 : reading(m, i);
        const int y = geo::kStatY + geo::kStatH - 3;
        c.fill(x + (i ? 1 : 0), y, i ? 79 : 80, 3, isHot ? rgb(0xa06c1c) : kRaised);
        c.fill(x + (i ? 1 : 0), y, 80 * part / 100, 3, ink);
    }

    static const Icon* const glyphs[kPageKeys] = {&iconHotkey32, &iconMic32,  &iconDeaf32, &iconScreens32,
                                                  &iconBack32,   &iconPlay32, &iconSkip32, &iconTask32};
    for (int i = 0; i < kPageKeys; ++i) {
        const Rect r = geo::homeRect(i);
        if (!c.touches(r.x, r.y, r.w, r.h)) continue;
        const Button key = kHomeKeys[i];
        bool muted = (key == Button::Mic && m.audio.mic == 1) || (key == Button::All && m.audio.all == 1);
        bool pressed = down(m, Hit::HomeKey, i);
        uint16_t fill = muted ? (pressed ? grey(0xcf) : kBright) : (pressed ? kTrack : kPanel);
        uint16_t ink = muted ? kInk : kBright;
        c.roundRect(r, 3, fill, muted ? fill : kLine);
        const Icon* glyph = !muted ? glyphs[i] : key == Button::Mic ? &iconMicOff32 : &iconDeafOff32;
        if (key == Button::Play && m.playing) glyph = &iconPause32;
        if (m.flashing && m.flashKey == key && m.answer == Answer::Failed) glyph = &iconCross32;
        // the mute keys show the new state itself
        bool plain = key != Button::Mic && key != Button::All;
        if (plain && m.flashing && m.flashKey == key && m.answer == Answer::Sent) glyph = &iconDone32;
        icon(c, *glyph, r.x + (r.w - 32) / 2, r.y + (r.h - 32) / 2 + (pressed ? 1 : 0), ink);
    }
}

// ---- AI ----

void Ui::ai(Canvas& c) {
    const Model& m = app_.model();
    AiList list = app_.aiList();
    if (m.total < 0) text(c, fontBold17, 12, 26, "--", kDim);
    int top = -m.scroll[int(Page::Ai)];
    if (m.lost[0] && c.touches(0, top, kScreenW, geo::kLostH)) {
        icon(c, iconWarning24, 12, top + 11, kWarn);
        paragraph(c, fontSemi16, 46, top + 19, 18, m.lost, 264, 2, kBright);
        c.fill(0, top + geo::kLostH - 1, kScreenW, 1, kLine);
    }
    if (m.total == 0) {
        top += m.lost[0] ? geo::kLostH : 0;
        text(c, fontBold17, 12, top + 30, "No AI connected yet", kBright);
        text(c, fontSemi16, 12, top + 54, "docs/AI.md on the PC says how.", kDim);
    }
    for (int i = 0; i < list.count; ++i) {
        const AiItem& item = list.items[i];
        const Session& s = m.rows[item.row];
        int y = item.y;
        if (!c.touches(item.x, y, item.w, item.h)) continue;
        bool pressed = down(m, Hit::Row, item.row);
        const Icon* glyph = infoIcon(s.icon, true);
        if (item.quiet) {
            if (pressed) c.fill(item.x, y, item.w, item.h, kRaised);
            icon(c, glyph ? *glyph : iconAi24, item.x + 10, y + 8, kDim);
            drawTextFitted(c, fontSemi15, item.x + 40, y + 25, s.name, 116, kDim);
        } else if (item.card) {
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
            const bool waiting = s.state == State::Need;  // dealt with, or it would be a card
            if (waiting)
                c.fill(6, y + 7, 7, 27, grey(0x77));
            else
                lane(c, s.state, 6, y + 7, 7, 27, m.now, item.row);
            // what can wait steps back, and what waits for you stands out
            const bool asks = s.state == State::Wait, calm = waiting || s.state == State::Odd;
            icon(c, glyph ? *glyph : iconAi24, 22, y + 8, calm ? kDim : kBright);
            const char* word = waiting ? "Waiting"
                               : s.state == State::Maybe ? "May need you"
                               : s.state == State::Odd ? "Not sure"
                               : s.state == State::Wait ? "Your turn"
                               : s.state == State::Fail ? "Stopped"
                               : s.state == State::Done ? "Ready"
                                                        : "Working";
            uint16_t colour = calm ? kDim
                              : asks ? kInk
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
            const Font& face = calm || s.state == State::Maybe ? fontSemi15 : fontBold17;
            if (asks) {
                const int wide = textWidth(face, word) + 14;
                c.roundRect({int16_t(edge - wide), int16_t(y + 8), int16_t(wide), 25}, 3, kBright, kBright);
                edge -= 7;
            }
            right(c, face, edge, y + 27, word, colour);
            int room = edge - textWidth(face, word) - (asks ? 12 : 10) - 54;
            const bool fits = textWidth(fontCond24, s.name) <= room;  // smaller sooner than cut
            drawTextFitted(c, fits ? fontCond24 : fontSemi17, 54, y + (fits ? 29 : 27), s.name, room,
                           calm ? kDim : kBright);
        }
        if (!item.quiet) c.fill(0, y + item.h - 1, kScreenW, 1, kLine);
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
        // drawn twice, bright above the fill and dark inside it
        for (int pass = 0; pass < 2; ++pass) {
            uint16_t ink = pass ? kInk : kBright;
            Rect old = pass ? c.narrow(f.x, edge, f.w, f.y + f.h - edge)
                            : c.narrow(f.x, f.y, f.w, edge - f.y);
            icon(c, m.audio.all == 1 ? iconAllOff26 : iconAll26, f.x + 9, f.y + 8, ink);
            drawTextCentred(c, fontCond28, f.x + f.w / 2, f.y + f.h - 11, value, ink);
            c.clip = old;
        }
    }
    // what is on, bright while it plays
    const Rect& s = geo::kSong;
    if (m.song[0]) {
        drawTextFitted(c, fontBold17, s.x, s.y + 15, m.song, s.w, m.playing ? kBright : kDim);
        drawTextFitted(c, fontSemi15, s.x, s.y + 30, m.artist, s.w, kDim);
    } else {
        text(c, fontSemi16, s.x, s.y + 22, m.playing ? "Playing" : "Nothing playing", kDim);
    }
    static const char* const names[kPageKeys] = {"Mic",  "Mic + sound",  "Back",           "Play",
                                                 "Skip", "Task Manager", "Capture screen", "Monitors off"};
    static const Icon* const glyphs[kPageKeys] = {&iconMic26,  &iconDeaf26, &iconBack32, &iconPlay32,
                                                  &iconSkip32, &iconTask32, &iconSnip32, &iconScreens32};
    for (int i = 0; i < kPageKeys; ++i) {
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
        const bool failed = flash && !sent, pause = kKeys[i] == Button::Play && m.playing;
        if (wide) {  // these show their new state themselves
            const char* label = failed ? "Failed" : !muted ? names[i] : i ? "All muted" : "Mic muted";
            const int x = r.x + (r.w - 30 - textWidth(fontBold16, label)) / 2;
            icon(c, muted ? (i ? iconDeafOff26 : iconMicOff26) : *glyphs[i], x, r.y + 7 + o, ink);
            text(c, fontBold16, x + 30, r.y + 26 + o, label, ink);
            continue;
        }
        const Icon& glyph = sent ? iconDone32 : failed ? iconCross32 : pause ? iconPause32 : *glyphs[i];
        icon(c, glyph, r.x + r.w / 2 - 16, r.y + (i < 5 ? 4 : 3) + o, ink);
        if (i < 5) continue;  // the music keys say it with their pictures
        char first[24], second[24];
        int lines = wrapText(fontBold15, sent ? "Sent" : failed ? "Failed" : names[i], r.w - 12, first, second,
                             sizeof first);
        int cx = r.x + r.w / 2, base = r.y + 46 + o;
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
            drawTextCentred(c, fontBold17, 160, y + 26, "Clear all", app_.flags() ? kBright : grey(0x77));
            c.fill(0, y + geo::kClearAllH - 1, kScreenW, 1, kLine);
        }
        y += geo::kClearAllH;
    }
    for (int i = 0; i < m.infoCount; ++i, y += geo::kInfoH) {
        const InfoRow& r = m.info[m.infoOrder[i]];
        if (!c.touches(0, y, kScreenW, geo::kInfoH)) continue;
        uint16_t colour = r.level ? kWarn : kBright;
        if (down(m, Hit::Info, m.infoOrder[i])) c.fill(0, y, kScreenW, geo::kInfoH, kRaised);
        if (const Icon* glyph = infoIcon(r.icon, false)) icon(c, *glyph, 12, y + 10, colour);
        constexpr int kLabelW = 160;
        const int label = textWidth(fontSemi17, r.label);
        drawTextFitted(c, fontSemi17, 42, y + 26, r.label, kLabelW, kDim);
        int room = 320 - 60 - (label < kLabelW ? label : kLabelW);
        int w = textWidth(fontBold17, r.value);
        if (w <= room)
            right(c, fontBold17, 308, y + 26, r.value, colour);
        else
            drawTextFitted(c, fontBold17, 308 - room, y + 26, r.value, room, colour);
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
    c.fill(geo::kGameX, kBodyH, kScreenW - geo::kGameX, kBarH,
           m.game == Game::Free ? kFree : m.game == Game::Busy ? kWarn : kRaised);
}

// ---- over everything ----

void Ui::note(Canvas& c) {
    const Model& m = app_.model();
    if (!c.touches(0, 0, kScreenW, 52)) return;
    // One that is leaving has already lost its first letter, which marks it as gone.
    Note n = m.note;
    if (!n.name[0]) n.name[0] = m.noteInitial;
    uint16_t accent = n.warn ? kWarn : kBright;
    c.fill(0, 0, kScreenW, 50, kRaised);
    c.fill(0, 50, kScreenW, 2, accent);
    if (const Icon* glyph = infoIcon(n.icon, true)) icon(c, *glyph, 14, 13, accent);
    drawTextFitted(c, fontBold18, 50, 22, n.name, 258, kBright);
    drawTextFitted(c, fontSemi15, 50, 40, n.line, 258, kDim);
}

void Ui::alert(Canvas& c) {
    const Model& m = app_.model();
    const Alert& a = m.alert;
    c.fill(0, 0, kScreenW, kScreenH, kRed);
    icon(c, iconAi26, 14, 14, kInk);
    text(c, fontBold20, 50, 34, "Needs you", kInk);
    if (textWidth(fontCond52, a.name) <= 294)
        text(c, fontCond52, 13, 90, a.name, kInk);
    else  // smaller sooner than cut
        drawTextFitted(c, fontCond32, 13, 83, a.name, 294, kInk);
    text(c, fontSemi19, 14, 122, "Waiting for you on the PC", kInk);
    bool go = m.pressed.kind == Hit::AlertGo, later = m.pressed.kind == Hit::AlertLater;
    uint16_t face = go ? grey(0x3a) : kInk;
    c.roundRect(geo::kAlertGo, 3, face, face);
    drawTextCentred(c, fontBold19, 107, 211, a.opens ? "Open on my PC" : "Seen", kBright);
    c.roundRect(geo::kAlertLater, 3, later ? kRedDown : kRed, kInk);
    drawTextCentred(c, fontBold19, 260, 211, "Later", kInk);
}

// Why the gaming bar has its colour, and two buttons to correct it.
void Ui::panel(Canvas& c) {
    const Model& m = app_.model();
    const uint16_t tint = m.game == Game::Free ? kOk : m.game == Game::Busy ? kWarn : kDim;
    c.fill(0, 0, kScreenW, kScreenH, kBg);
    c.fill(0, 0, kScreenW, 4, m.game == Game::Free ? kFree : tint);
    const char* title = m.judged               ? "Noted"
                        : m.game == Game::Free ? "Good to game"
                        : m.game == Game::Busy ? "Games would lag"
                                               : "Can't tell yet";
    text(c, fontCond28, 12, 34, title, m.judged ? kBright : tint);
    if (down(m, Hit::PanelClose, 0)) c.fill(geo::kPanelCloseX, 4, kScreenW - geo::kPanelCloseX, 40, kRaised);
    icon(c, iconCross24, 284, 12, kBright);
    if (m.why.tuned && !m.judged)
        right(c, fontBold16, 262, 31, "Reset", down(m, Hit::PanelReset) ? kBright : kDim);
    paragraph(c, fontSemi16, 12, 55, 18, m.judged ? m.verdict : m.why.reason, 296, 2, kBright);

    // how much of what a game can spare the background work takes; the line is the limit
    static const char* const names[kUses] = {"Graphics card", "Graphics memory", "Processor", "Memory"};
    const int limit = geo::kUseX + geo::kUseW * 2 / 3;
    for (int i = 0; i < kUses; ++i) {
        const int y = geo::kUseY + i * geo::kUseStep, use = m.why.use[i];
        text(c, fontSemi15, 12, y + 11, names[i], kDim);
        c.fill(geo::kUseX, y + 2, geo::kUseW, 8, kRaised);
        int part = geo::kUseW * 2 * (use > 150 ? 150 : use) / 300;
        if (use > 0) c.fill(geo::kUseX, y + 2, part < 2 ? 2 : part, 8, use >= 100 ? kWarn : kBright);
    }
    c.fill(limit, geo::kUseY - 2, 2, geo::kUseStep * kUses - 2, kDim);

    char ask[64];
    if (m.judged)
        ask[0] = '\0';
    else if (m.why.last[0])
        snprintf(ask, sizeof ask, "How did %s run?", m.why.last);
    else
        snprintf(ask, sizeof ask, "How do games run right now?");
    drawTextFitted(c, fontBold16, 12, 175, ask, 296, kBright);
    auto key = [&](const Rect& r, const char* label, bool pressed) {
        c.roundRect(r, 3, pressed ? kTrack : kPanel, kLine);
        drawTextCentred(c, fontBold19, r.x + r.w / 2, r.y + 30, label, kBright);
    };
    if (!m.judged) {
        key(geo::kPanelLeft, "It ran fine", down(m, Hit::PanelFine));
        key(geo::kPanelRight, "It lagged", down(m, Hit::PanelLag));
    } else {
        if (m.undo) key(geo::kPanelLeft, "Undo", down(m, Hit::PanelUndo));
        key(geo::kPanelRight, "Done", down(m, Hit::PanelClose, 1));
    }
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
    const Rect all{0, 0, kScreenW, kScreenH}, top{0, 0, kScreenW, 52};
    if (m.panelShown > 0) wipe(c, all, m.panelShown, false, [&] { panel(c); });
    if (m.noteShown > 0) arrive(c, top, m.noteShown, m.note.name[0], true, [&] { note(c); });
    if (m.alertShown > 0) arrive(c, all, m.alertShown, m.alerting, false, [&] { alert(c); });
}

}  // namespace deck
