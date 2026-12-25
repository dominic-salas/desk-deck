#include "app.h"

#include <math.h>
#include <initializer_list>
#include <stdio.h>
#include <string.h>

namespace deck {

namespace {

bool inside(int x, int y, int rx, int ry, int rw, int rh) {
    return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}
bool inside(int x, int y, const Rect& r) { return inside(x, y, r.x, r.y, r.w, r.h); }

// Eases toward a target, frame-rate independent; snaps when close.
float ease(float v, float to, float rate, float seconds) {
    if (fabsf(to - v) < 0.005f) return to;
    return v + (to - v) * (1 - expf(-seconds * rate));
}

int16_t readingOf(const Stats& s, int i) {
    return i == 0 ? s.cpu : i == 1 ? s.temp : i == 2 ? s.ram : s.gpu;
}

}  // namespace

App::App(Output& out, const char* fw, const char* panel)
    : out_(out), fw_(fw), panel_(panel), m_{}, message_{} {
    memset(m_.history, kNoSample, sizeof m_.history);
    m_.pressed = {Hit::None, 0};
    unlink();
    pager_.go(int(Page::Home));
    for (int i = 0; i < 100; ++i) pager_.step(0.05f);
    m_.position = float(Page::Home);
}

void App::begin(uint32_t now) {
    lastUp_ = lastPc_ = stepped_ = lastHistory_ = m_.now = now;
    char line[96];
    encodeHello(line, sizeof line, fw_, panel_);
    out_.send(line);
}

// What is not known without the PC.
void App::unlink() {
    m_.connected = false;
    m_.stats = {-1, -1, -1, -1};
    m_.audio = {-1, -1, -1};
    if (mode_ != Mode::Volume) m_.volume = -1;
    m_.total = -1;
    m_.rowCount = 0;
    m_.lost[0] = '\0';
    m_.infoCount = 0;
    m_.clearAll = false;
    for (bool& q : m_.quiet) q = false;
    m_.noteShown = 0;
    m_.note.name[0] = '\0';
    restart();
}

// What the PC says again after it has started, and what it has then forgotten.
void App::restart() {
    m_.game = Game::Unknown;
    m_.why = {};
    for (int16_t& u : m_.why.use) u = -1;
    m_.panel = m_.judged = m_.undo = false;
    m_.playing = false;
    m_.song[0] = m_.artist[0] = '\0';
    refind();
    changed();
}

void App::onLine(const char* line, size_t length, uint32_t now) {
    Message& m = message_;
    if (!parseLine(line, length, m)) return;
    m_.connected = true;
    lastPc_ = now;
    dark_ = false;
    changed();

    switch (m.type) {
        case MsgType::Hi: {
            // Drop what the PC resends after hello, every alert included.
            m_.playing = false;
            m_.audio = {-1, -1, -1};
            m_.total = -1;
            m_.rowCount = 0;
            if (alertCount_) cancelTouch(now);
            alertCount_ = 0;
            m_.alerting = false;
            restart();
            char reply[96];
            encodeHello(reply, sizeof reply, fw_, panel_);
            out_.send(reply);
            break;
        }
        case MsgType::Stats:
            m_.stats = m.stats;
            for (int i = 0; i < 4; ++i) {
                int16_t v = readingOf(m.stats, i);
                if (v < 0) continue;
                if (v < kHotAt[i] - kHotAgain) m_.quiet[i] = false;
                if (tween_[i].target() <= 0)
                    tween_[i].set(v);
                else
                    tween_[i].to(v, now);
            }
            break;
        case MsgType::Audio:
            m_.audio = m.audio;
            // a dragged value wins until the PC has caught up
            if (mode_ != Mode::Volume && !holdingVolume_) m_.volume = m.audio.volume;
            break;
        case MsgType::Ai:
            m_.total = m.total;
            m_.rowCount = m.count;
            memcpy(m_.rows, m.rows, sizeof m_.rows);
            memcpy(m_.lost, m.lost, sizeof m_.lost);
            m_.rowsAt = now;
            for (int i = 0; i < m_.rowCount; ++i)
                if (m_.rows[i].state != State::Need) forget(m_.rows[i].id);
            refind();
            break;
        case MsgType::Alert:
            addAlert(m.alert, now);
            break;
        case MsgType::Clear: {
            int i = findAlert(m.alert.id);
            if (i == 0) cancelTouch(now);  // the finger was on this one, not on the next
            if (i >= 0) removeAlert(i, now);
            forget(m.alert.id);
            break;
        }
        case MsgType::Trace:
            tracing_ = m.on;
            trace_.open = false;
            break;
        case MsgType::Flip:
            out_.flip(m.on);
            break;
        case MsgType::Info:
            takeInfo(m);
            refind();
            break;
        case MsgType::Note: {
            // never over an alert or the calibration screen, and an ordinary
            // one does not cut a warning short
            bool loud = m.note.warn || m.note.hot;
            bool busy = m_.note.name[0] && (m_.note.warn || m_.note.hot);
            if (!m_.alerting && !m_.calibrating && (loud || !busy)) {
                m_.note = m.note;
                noteSince_ = now;
                out_.tone(m.note.hot);
            }
            break;
        }
        case MsgType::Time:
            epoch_ = m.epoch;
            epochAt_ = now;
            offset_ = m.offset;
            m_.timeKnown = true;
            break;
        case MsgType::Game:
            m_.game = m.game;
            m_.why = m.why;
            break;
        case MsgType::Fit:
            if (!m_.panel) break;
            m_.judged = true;
            m_.undo = m.on;
            memcpy(m_.verdict, m.why.reason, sizeof m_.verdict);
            break;
        case MsgType::Media:
            m_.playing = m.playing;
            memcpy(m_.song, m.song, sizeof m_.song);
            memcpy(m_.artist, m.artist, sizeof m_.artist);
            break;
        case MsgType::Did:
            if (m_.flashing && m_.flashKey == m.key && m_.answer == Answer::Waiting) {
                m_.answer = m.on ? Answer::Sent : Answer::Failed;
                flashSince_ = now;
            }
            break;
    }
    measure();
}

void App::addAlert(const Alert& alert, uint32_t now) {
    int i = findAlert(alert.id);
    if (findDismissed(alert.id) < 0) {  // not already answered with Later or Open
        if (i >= 0) {
            alerts_[i] = alert;  // a repeat: no new chime
        } else if (alertCount_ < kMaxAlerts) {
            alerts_[alertCount_++] = alert;
            if (alertCount_ == 1) {
                // whatever the finger was doing is over: it must not answer
                cancelTouch(now);
                alertSince_ = now;
                m_.alerting = true;
                m_.panel = false;
                dropNote();
            }
            led_.since = now;  // a new one starts the urgent flashing again
            out_.chime();
        }
    }
    if (alertCount_) m_.alert = alerts_[0];
    reply("ack", alert.id);
}

void App::removeAlert(int index, uint32_t now) {
    for (int i = index; i + 1 < alertCount_; ++i) alerts_[i] = alerts_[i + 1];
    --alertCount_;
    m_.alerting = alertCount_ > 0;
    if (alertCount_ && index == 0) {
        m_.alert = alerts_[0];
        alertSince_ = now;
    }
    changed();
}

int App::findAlert(const char* id) const {
    for (int i = 0; i < alertCount_; ++i)
        if (!strcmp(alerts_[i].id, id)) return i;
    return -1;
}

int App::findDismissed(const char* id) const {
    for (int i = 0; i < kMaxAlerts; ++i)
        if (dismissed_[i][0] && !strcmp(dismissed_[i], id)) return i;
    return -1;
}

void App::dismiss(const char* id) {
    if (findDismissed(id) >= 0) return;
    memcpy(dismissed_[nextDismissed_], id, kIdLen + 1);
    nextDismissed_ = (nextDismissed_ + 1) % kMaxAlerts;
}

void App::forget(const char* id) {
    int i = findDismissed(id);
    if (i >= 0) dismissed_[i][0] = '\0';
}

void App::reply(const char* type, const char* id) {
    char line[64];
    encodeId(line, sizeof line, type, id);
    out_.send(line);
}

void App::sendBare(const char* type) {
    char line[24];
    encodeBare(line, sizeof line, type);
    out_.send(line);
}

int App::minutes(int i) const {
    if (m_.rows[i].minutes < 0) return -1;
    return m_.rows[i].minutes + int((m_.now - m_.rowsAt) / 60000);
}

bool App::flagged(int stat) const {
    return readingOf(m_.stats, stat) >= kHotAt[stat] && !m_.quiet[stat];
}

int App::flags() const {
    int n = 0;
    for (int i = 0; i < m_.infoCount; ++i) n += m_.info[i].level != 0;
    return n;
}

bool App::moreShowing() const {
    View2 v = pager_.visible();
    return v.left == int(Page::More) || (v.offset && v.right == int(Page::More));
}

// Flagged first. Only ever while the page is out of sight, so rows never move
// under a finger.
void App::orderInfo() {
    int n = 0;
    for (int level = 1; level >= 0; --level)
        for (int i = 0; i < m_.infoCount; ++i)
            if ((m_.info[i].level != 0) == (level != 0)) m_.infoOrder[n++] = uint8_t(i);
    m_.clearAll = flags() >= 2;
}

// The PC's list decides what is flagged. While the page shows, rows it already
// had keep their places and new ones go to the end.
void App::takeInfo(const Message& m) {
    bool keep = moreShowing() && m_.infoCount > 0;
    char was[kInfoRows][kLabelLen + 1];
    int old = keep ? m_.infoCount : 0;
    for (int i = 0; i < old; ++i) memcpy(was[i], m_.info[m_.infoOrder[i]].label, sizeof was[i]);
    m_.infoCount = m.infoCount;
    memcpy(m_.info, m.info, sizeof m_.info);
    if (!keep) {
        orderInfo();
        return;
    }
    bool used[kInfoRows] = {};
    int n = 0;
    for (int i = 0; i < old; ++i)
        for (int j = 0; j < m_.infoCount; ++j)
            if (!used[j] && !strcmp(was[i], m_.info[j].label)) {
                used[j] = true;
                m_.infoOrder[n++] = uint8_t(j);
                break;
            }
    for (int j = 0; j < m_.infoCount; ++j)
        if (!used[j]) m_.infoOrder[n++] = uint8_t(j);
}

void App::clearInfo(int row) {
    if (!m_.info[row].level) return;
    m_.info[row].level = 0;
    if (!m_.connected) return;
    char line[96];
    encodeClear(line, sizeof line, "more", m_.info[row].label);
    out_.send(line);
}

void App::clearSession(const char* id) {
    for (int i = 0; i < m_.rowCount; ++i)
        if (m_.rows[i].state == State::Need && !strcmp(m_.rows[i].id, id)) m_.rows[i].cleared = true;
    measure();  // a card became a row
}

// What the finger is on, and which AI or row of More that is.
void App::hold(Target target) {
    held_ = target;
    const char* id = "";
    if (target.kind == Hit::Row || target.kind == Hit::Clear) id = m_.rows[target.index].id;
    if (target.kind == Hit::Info) id = m_.info[target.index].label;
    snprintf(heldId_, sizeof heldId_, "%s", id);
}

// A new list came in under a finger: the press stays with the AI it began on.
void App::refind() {
    bool row = held_.kind == Hit::Row || held_.kind == Hit::Clear;
    if (!row && held_.kind != Hit::Info) return;
    int found = -1, count = row ? m_.rowCount : m_.infoCount;
    for (int i = 0; i < count && found < 0; ++i)
        if (!strcmp(heldId_, row ? m_.rows[i].id : m_.info[i].label)) found = i;
    bool lit = m_.pressed == held_;
    held_ = found < 0 ? Target{Hit::None, 0} : Target{held_.kind, uint8_t(found)};
    if (lit) m_.pressed = held_;
    if (found < 0 && mode_ == Mode::Press) mode_ = Mode::None;
}

// Back to where the list was when the finger took it, as far as it still reaches.
void App::unscroll() {
    int page = pager_.page();
    m_.scroll[page] = scrollFrom_ > m_.overflow[page] ? m_.overflow[page] : scrollFrom_;
}

void App::openPanel(uint32_t now) {
    if (!m_.connected) return;
    m_.panel = true;
    m_.judged = m_.undo = false;
    panelSince_ = panelUsed_ = now;
}

void App::judge(const char* verdict) {
    if (!m_.connected) return;
    char line[32];
    encodeFit(line, sizeof line, verdict);
    out_.send(line);
}

int App::newestNeed() const {
    int best = -1;
    for (int i = 0; i < m_.rowCount; ++i) {
        if (m_.rows[i].state != State::Need || m_.rows[i].cleared) continue;
        // unknown minutes keep the PC's order, after the known ones
        unsigned here = unsigned(int(m_.rows[i].minutes));
        if (best < 0 || here < unsigned(int(m_.rows[best].minutes))) best = i;
    }
    return best;
}

AiList App::aiList() const {
    AiList list{};
    int y = -m_.scroll[int(Page::Ai)];
    const int first = y;
    if (m_.lost[0]) y += geo::kLostH;
    auto add = [&](int row) {
        AiItem& item = list.items[list.count++];
        bool card = m_.rows[row].state == State::Need && !m_.rows[row].cleared;
        item = {uint8_t(row), 0, int16_t(y), kScreenW, int16_t(card ? geo::kTopRowH : geo::kRowH), card, false};
        y += item.h;
    };
    // What needs you newest first, then what else waits, stopped, may need you, ready, working
    // and not known. One that was dealt with takes one grey row below them, then come the quiet ones.
    bool used[kMaxRows] = {};
    for (;;) {
        int best = -1;
        for (int i = 0; i < m_.rowCount; ++i)
            if (!used[i] && m_.rows[i].state == State::Need && !m_.rows[i].cleared &&
                (best < 0 || unsigned(int(m_.rows[i].minutes)) < unsigned(int(m_.rows[best].minutes))))
                best = i;
        if (best < 0) break;
        used[best] = true;
        add(best);
    }
    for (State s : {State::Wait, State::Fail, State::Maybe, State::Done, State::Work, State::Odd})
        for (int i = 0; i < m_.rowCount; ++i)
            if (m_.rows[i].state == s) add(i);
    for (int i = 0; i < m_.rowCount; ++i)
        if (m_.rows[i].state == State::Need && m_.rows[i].cleared) add(i);
    int half = 0;
    for (int i = 0; i < m_.rowCount; ++i) {
        if (m_.rows[i].state != State::Idle) continue;
        list.items[list.count++] = {uint8_t(i), int16_t(half ? kScreenW / 2 : 0), int16_t(y),
                                    kScreenW / 2, geo::kQuietH, false, true};
        if (half) y += geo::kQuietH;
        half ^= 1;
    }
    if (half) y += geo::kQuietH;
    list.height = y - first;
    return list;
}

void App::measure() {
    int height[kPages] = {};
    height[int(Page::Ai)] = aiList().height;
    height[int(Page::More)] = geo::kInfoH * m_.infoCount + (m_.clearAll ? geo::kClearAllH : 0);
    for (int i = 0; i < kPages; ++i) {
        m_.overflow[i] = height[i] > kBodyH ? height[i] - kBodyH : 0;
        if (m_.scroll[i] > m_.overflow[i]) m_.scroll[i] = m_.overflow[i];
    }
}

// ---- touch ----

Target App::hit(int x, int y, int page) const {
    Target found = exact(x, y, page);
    static const int8_t around[8][2] = {{0, -1}, {0, 1},  {-1, 0}, {1, 0},
                                        {-1, -1}, {1, -1}, {-1, 1}, {1, 1}};
    for (int reach = kSnap / 2; found.kind == Hit::None && reach <= kSnap; reach += kSnap / 2)
        for (const auto& step : around) {
            Target near = exact(x + step[0] * reach, y + step[1] * reach, page);
            if (near.kind != Hit::None && near.kind != Hit::Volume) return near;
        }
    return found;
}

Target App::exact(int x, int y, int page) const {
    const Target none{Hit::None, 0};
    if (x < 0 || x >= kScreenW || y < 0 || y >= kScreenH) return none;  // nor what is scrolled away
    if (m_.alerting || m_.alertShown > 0.05f) {  // nothing under an alert answers
        if (!m_.alerting) return none;
        if (inside(x, y, 6, 174, 200, 66)) return {Hit::AlertGo, 0};
        if (inside(x, y, 208, 174, 112, 66)) return {Hit::AlertLater, 0};
        return none;
    }
    if (m_.note.name[0] && y < 52) return {Hit::NoteBar, 0};
    if (m_.panel || m_.panelShown > 0.05f) {
        if (!m_.panel) return none;
        if (y < geo::kPanelTopH && x >= geo::kPanelCloseX) return {Hit::PanelClose, 0};
        if (y < geo::kPanelTopH && x >= geo::kPanelResetX && m_.why.tuned && !m_.judged)
            return {Hit::PanelReset, 0};
        if (y < geo::kPanelLeft.y - 8) return none;
        bool left = x < kScreenW / 2;
        if (!m_.judged) return {left ? Hit::PanelFine : Hit::PanelLag, 0};
        if (!left) return {Hit::PanelClose, 1};
        return m_.undo ? Target{Hit::PanelUndo, 0} : none;
    }
    if (y >= kBodyH) return none;  // the bar acts on touch down
    if (page < 0 && !pager_.settled()) return none;  // moving pages are caught, not pressed
    switch (Page(page < 0 ? pager_.page() : page)) {
        case Page::Home:
            if (inside(x, y, geo::kHero)) return {Hit::Hero, 0};
            if (y >= geo::kStatY && y < geo::kStatY + geo::kStatH) return {Hit::Stat, uint8_t(x / 80)};
            if (y >= geo::kHomeKeysY)
                return {Hit::HomeKey, uint8_t(x / 80 + (y < geo::homeRect(4).y - 2 ? 0 : 4))};
            break;
        case Page::Ai: {
            AiList list = aiList();
            for (int i = 0; i < list.count; ++i) {
                const AiItem& item = list.items[i];
                if (y < item.y || y >= item.y + item.h || x < item.x || x >= item.x + item.w) continue;
                if (item.card && x >= 232 && y < item.y + 52)
                    return {Hit::Clear, item.row};
                return {Hit::Row, item.row};
            }
            break;
        }
        case Page::Buttons:
            if (y >= geo::kVolume.y - 2 && x < geo::kVolume.x + geo::kVolume.w + 3) return {Hit::Volume, 0};
            for (int i = 0; i < kPageKeys; ++i) {
                Rect r = geo::keyRect(i);
                if (inside(x, y, r.x - 2, r.y - 2, r.w + 4, r.h + 4)) return {Hit::Key, uint8_t(i)};
            }
            break;
        case Page::Pc:
            if (y >= geo::kTileY) return {Hit::Tile, uint8_t(x / 80)};
            break;
        case Page::More: {
            int top = -m_.scroll[int(Page::More)];
            if (m_.clearAll) {
                if (y >= top && y < top + geo::kClearAllH && flags()) return {Hit::ClearAll, 0};
                top += geo::kClearAllH;
            }
            int i = y < top ? -1 : (y - top) / geo::kInfoH;
            if (i < 0 || i >= m_.infoCount) break;
            const InfoRow& row = m_.info[m_.infoOrder[i]];
            if (row.level || row.opens) return {Hit::Info, m_.infoOrder[i]};
            break;
        }
        default:
            break;
    }
    return none;
}

const Button kKeys[kPageKeys] = {Button::Mic,  Button::All,  Button::Back, Button::Play,
                                 Button::Skip, Button::Task, Button::Snip, Button::Screens};
const Button kHomeKeys[kPageKeys] = {Button::Hotkey, Button::Mic,  Button::All,  Button::Screens,
                                     Button::Back,   Button::Play, Button::Skip, Button::Task};

void App::touch(bool isDown, Point at, int z, uint32_t now) {
    m_.now = now;
    if (dark_ || m_.calibrating) {
        tracker_.cancel();
        if (!isDown) tracker_.sample(false, at, 0, now);
        trace_.open = false;
        return;
    }
    if (tracing_ && isDown) record(true, at, z, now);
    TouchInfo t = tracker_.sample(isDown, at, z, now);
    switch (t.type) {
        case Touched::Down:
            down(t, now);
            break;
        case Touched::DragStart:
        case Touched::Drag:
            drag(t, now);
            break;
        case Touched::Tap:
        case Touched::DragEnd:
            if (t.brief) down(t, now);
            up(t, now);
            break;
        case Touched::None:
            break;
    }
    if (tracing_ && !isDown) record(false, at, z, now);
}

// One line per finger, sent when it has been gone long enough.
void App::record(bool isDown, Point at, int z, uint32_t now) {
    Trace& r = trace_;
    if (isDown) {
        if (!r.open) r = {true, false, at, at, z, z, 0, 0, now, now, "none", ""};
        if (r.lifted) ++r.gaps;
        r.lifted = false;
        r.last = at;
        r.end = now;
        r.zmin = z < r.zmin ? z : r.zmin;
        r.zmax = z > r.zmax ? z : r.zmax;
        ++r.samples;
        return;
    }
    if (!r.open) return;
    r.lifted = true;
    if (tracker_.active() || now - r.end < kTraceGapMs) return;
    r.open = false;
    char line[200];
    snprintf(line, sizeof line,
             "{\"t\":\"touch\",\"x0\":%d,\"y0\":%d,\"x1\":%d,\"y1\":%d,\"ms\":%u,\"zmin\":%d,"
             "\"zmax\":%d,\"n\":%d,\"gaps\":%d,\"kind\":\"%s\",\"hit\":\"%s\"}",
             r.first.x, r.first.y, r.last.x, r.last.y, unsigned(r.end - r.start), r.zmin, r.zmax, r.samples,
             r.gaps, r.kind, r.hit);
    out_.send(line);
}

static const char* nameOf(Target target) {
    static const char* const keys[kButtons] = {"mic",     "all",  "task", "play",   "snip",
                                                "screens", "back", "skip", "hotkey"};
    switch (target.kind) {
        case Hit::Hero: return "hero";
        case Hit::Stat: return "stat";
        case Hit::HomeKey: return keys[int(kHomeKeys[target.index])];
        case Hit::Row: return "row";
        case Hit::Key: return keys[int(kKeys[target.index])];
        case Hit::Volume: return "volume";
        case Hit::Tile: return "tile";
        case Hit::NoteBar: return "note";
        case Hit::Clear:
        case Hit::Info: return "clear";
        case Hit::ClearAll: return "clearall";
        case Hit::PanelClose: return "close";
        case Hit::PanelReset: return "reset";
        case Hit::PanelFine: return "fine";
        case Hit::PanelLag: return "lag";
        case Hit::PanelUndo: return "undo";
        case Hit::AlertGo: return "open";
        case Hit::AlertLater: return "later";
        case Hit::None: break;
    }
    return "";
}

void App::down(const TouchInfo& t, uint32_t now) {
    start_ = {t.x, t.y};
    caught_ = false;
    wander_ = 0;
    way_ = away_ = 0;
    int at = int(lroundf(pager_.position() / Pager::kWidth));  // past an end while it gives
    home_ = at < 0 ? 0 : at > kPages - 1 ? kPages - 1 : at;
    held_ = {Hit::None, 0};
    slid_ = glowing_ = false;
    m_.pressed = {Hit::None, 0};
    mode_ = Mode::None;
    changed();
    bool covered = m_.panel || m_.panelShown > 0.05f;
    if (covered) panelUsed_ = now;
    if (!m_.alerting && m_.alertShown <= 0.05f && !covered && t.y >= kBarTouchY) {
        trace_.kind = "bar";
        if (t.x >= geo::kGameTouchX) {
            trace_.hit = "game";
            openPanel(now);
            return;
        }
        mode_ = Mode::Bar;
        goTo(Page(geo::tabAt(t.x)));
        return;
    }
    if (!pager_.settled() && !m_.alerting && m_.alertShown <= 0.05f && !covered) {
        pager_.grab();
        caught_ = true;
        swipeFrom_ = t.x;
        mode_ = Mode::Swipe;
        trace_.kind = "swipe";
        return;
    }
    // the touch can carry an earlier time than what has just opened
    auto justOpened = [&](uint32_t since) { return now - since + kAlertGuardMs < 2 * kAlertGuardMs; };
    if (m_.alerting && justOpened(alertSince_)) return;
    if (m_.panel && justOpened(panelSince_)) return;
    Target target = hit(t.x, t.y);
    trace_.hit = nameOf(target);
    if (target.kind == Hit::Volume) {
        mode_ = Mode::Volume;
        volumeFrom_ = m_.volume;
        setVolume(t.y, now);
    } else if (target.kind != Hit::None) {
        mode_ = Mode::Press;
        hold(target);
        m_.pressed = target;
    }
}

// A finger that has moved too far to be a tap. The tracker says which way:
// sideways turns pages, up and down moves a list, in between does nothing.
void App::gesture(const TouchInfo& t) {
    slid_ = slid_ || mode_ == Mode::Press;
    m_.pressed = {Hit::None, 0};
    if (m_.alerting || m_.alertShown > 0.05f || m_.panel || m_.panelShown > 0.05f) {
        mode_ = Mode::None;
    } else if (t.axis == Axis::Sideways) {
        mode_ = Mode::Swipe;
        trace_.kind = "swipe";
        swipeFrom_ = start_.x;
        pager_.grab();
    } else if (t.axis == Axis::Vertical && start_.y < kBodyH) {
        mode_ = Mode::Scroll;
        trace_.kind = "scroll";
        scrollFrom_ = m_.scroll[pager_.page()];
        scrollY_ = t.y;
    } else {
        mode_ = Mode::Undecided;
        trace_.kind = "none";
    }
}

void App::drag(const TouchInfo& t, uint32_t now) {
    changed();
    float dx = float(t.x - start_.x), dy = float(t.y - start_.y);
    float away = sqrtf(dx * dx + dy * dy);
    wander_ = away > wander_ ? away : wander_;
    if (mode_ == Mode::Press && wander_ > kTapSlop) {
        gesture(t);
    } else if ((mode_ == Mode::None && t.type == Touched::DragStart) || mode_ == Mode::Undecided) {
        gesture(t);
    } else if (mode_ == Mode::Swipe && !caught_ && t.axis == Axis::Vertical) {
        pager_.turn(home_, 0);  // it was a list after all
        gesture(t);
    } else if (mode_ == Mode::Scroll && t.axis == Axis::Sideways) {
        unscroll();
        gesture(t);
    }

    if (mode_ == Mode::Bar) {
        goTo(Page(geo::tabAt(t.x)));
    } else if (mode_ == Mode::Swipe) {
        pager_.drag((t.x - swipeFrom_) * kGain);
        int gone = start_.x - t.x, way = gone > 0 ? 1 : gone < 0 ? -1 : 0;
        int far = gone < 0 ? -gone : gone;
        if (way != way_ || far > away_) way_ = way, away_ = far;
    } else if (mode_ == Mode::Scroll) {
        int page = pager_.page();
        int to = scrollFrom_ - int(t.y - scrollY_);
        m_.scroll[page] = to < 0 ? 0 : to > m_.overflow[page] ? m_.overflow[page] : to;
    } else if (mode_ == Mode::Volume) {
        if (t.axis == Axis::Sideways) {
            m_.volume = volumeFrom_;  // it was a page swipe after all
            sendVolume(true, now);
            caught_ = false;
            gesture(t);
        } else if (t.axis == Axis::Vertical) {
            setVolume(t.y, now);
        }
    }
}

void App::up(const TouchInfo& t, uint32_t now) {
    changed();
    bool turned = false;
    if (mode_ == Mode::Swipe) {
        int gone = start_.x - t.x, far = gone < 0 ? -gone : gone;
        float v = t.type == Touched::DragEnd ? t.vx : 0;
        int step = 0;
        bool sideways = t.type == Touched::DragEnd && t.axis == Axis::Sideways;
        if (sideways && away_ - far <= kRetreat) {
            if (far >= kCommit)
                step = gone > 0 ? 1 : -1;
            else if (fabsf(v) > kFlickFinger)
                step = v < 0 ? 1 : -1;
        }
        turned = step != 0;
        pager_.turn(home_ + step, -v * kGain);
    } else if (mode_ == Mode::Volume) {
        trace_.kind = "tap";
        if (t.type == Touched::DragEnd && t.axis == Axis::None) {
            trace_.kind = "none";  // a slanted drag changes nothing
            m_.volume = volumeFrom_;
        }
        sendVolume(true, now);
    } else if (mode_ == Mode::Press && hit(start_.x, start_.y) == held_) {
        trace_.kind = "tap";
        glowing_ = true, litAt_ = now;
        act(held_, now);
    }
    // The finger slid while it pressed: too little to be a swipe or a scroll.
    if (slid_ && !turned && wander_ <= kTapReach) {
        if (mode_ == Mode::Scroll) unscroll();
        if (held_.kind != Hit::None && hit(start_.x, start_.y, home_) == held_) {  // what was pressed is still there
            trace_.kind = "tap";
            m_.pressed = held_;
            glowing_ = true, litAt_ = now;
            act(held_, now);
        }
    }
    if (m_.panel && mode_ == Mode::None && t.y - start_.y > kPanelPull) m_.panel = false;
    if (!glowing_) m_.pressed = {Hit::None, 0};
    mode_ = Mode::None;
}

void App::cancelTouch(uint32_t now) {
    tracker_.cancel();
    if (mode_ == Mode::Swipe) pager_.turn(home_, 0);
    if (mode_ == Mode::Volume) sendVolume(true, now);
    slid_ = glowing_ = false;
    mode_ = Mode::None;
    m_.pressed = {Hit::None, 0};
    changed();
}

void App::dropNote() {
    if (!m_.note.name[0]) return;
    m_.noteInitial = m_.note.name[0];  // still drawn while it leaves
    m_.note.name[0] = '\0';
}

// Says what a tap on a row did.
void App::opening(const char* name, InfoIcon icon, bool opens, uint32_t now) {
    Note n{};
    snprintf(n.name, sizeof n.name, "%s", name);
    snprintf(n.line, sizeof n.line, "%s", opens ? "Opening on your PC" : "Marked as seen");
    n.icon = icon;
    n.go = Page::None;
    m_.note = n;
    noteSince_ = now;
}

void App::setVolume(int y, uint32_t now) {
    int v = int(lroundf((geo::kVolume.y + geo::kVolume.h - y) * 100.0f / geo::kVolume.h));
    m_.volume = v < 0 ? 0 : v > 100 ? 100 : v;
    holdingVolume_ = true;
    sendVolume(false, now);
}

void App::sendVolume(bool end, uint32_t now) {
    if (m_.volume < 0) {  // given back before the PC ever said it
        holdingVolume_ = false;
        volumeLast_ = -1;
        return;
    }
    if (!end && (now - volumeSent_ < kVolumeEveryMs || m_.volume == volumeLast_)) return;
    volumeSent_ = volumeHeld_ = now;
    volumeLast_ = end ? -1 : m_.volume;
    if (!m_.connected) return;
    char line[40];
    encodeVolume(line, sizeof line, m_.volume, end);
    out_.send(line);
}

void App::goTo(Page page) {
    if (page != Page::None) pager_.go(int(page));
}

void App::press(Button key, uint32_t now) {
    if (!m_.connected) return;
    char line[48];
    encodeButton(line, sizeof line, key);
    out_.send(line);
    m_.flashKey = key;
    m_.answer = Answer::Waiting;
    m_.flashing = true;
    flashSince_ = now;
}

void App::act(Target target, uint32_t now) {
    // A bouncing finger must not reach the row that just moved up under it.
    if ((target.kind == Hit::Row || target.kind == Hit::Clear) && now - cardGoneAt_ < kBounceMs) return;
    switch (target.kind) {
        case Hit::Hero:
            goTo(Page::Ai);
            break;
        case Hit::Stat:
            m_.stat = target.index;
            goTo(Page::Pc);
            break;
        case Hit::Tile:
            if (flagged(target.index)) m_.quiet[target.index] = true;
            m_.stat = target.index;
            break;
        case Hit::Clear:
            if (target.index < m_.rowCount) {
                m_.rows[target.index].cleared = true;
                cardGoneAt_ = now;
                measure();
                if (m_.connected) {
                    char line[64];
                    encodeClear(line, sizeof line, "ai", m_.rows[target.index].id);
                    out_.send(line);
                }
            }
            break;
        case Hit::Info:
            if (m_.info[target.index].level) {
                clearInfo(target.index);
                cardGoneAt_ = now;
            } else if (m_.connected && now - cardGoneAt_ >= kBounceMs) {  // the next tap opens it
                char line[96];
                encodePage(line, sizeof line, m_.info[target.index].label);
                out_.send(line);
                opening(m_.info[target.index].label, m_.info[target.index].icon, true, now);
            }
            break;
        case Hit::ClearAll:
            for (int i = 0; i < m_.infoCount; ++i) clearInfo(m_.infoOrder[i]);
            break;
        case Hit::HomeKey:
            press(kHomeKeys[target.index], now);
            break;
        case Hit::PanelClose:
            m_.panel = false;
            break;
        case Hit::PanelReset:
            judge("reset");
            break;
        case Hit::PanelFine:
            judge("fine");
            break;
        case Hit::PanelLag:
            judge("lag");
            break;
        case Hit::PanelUndo:
            judge("undo");
            break;
        case Hit::Key:
            press(kKeys[target.index], now);
            break;
        case Hit::Row:
            if (target.index < m_.rowCount) {
                reply("open", m_.rows[target.index].id);
                const Session& s = m_.rows[target.index];
                const bool asking = s.state == State::Need && !s.cleared;
                const bool ended = s.state == State::Done || s.state == State::Fail ||
                                   s.state == State::Maybe || s.state == State::Odd;
                if (asking) cardGoneAt_ = now;
                clearSession(s.id);
                measure();
                if (s.opens || asking || ended) opening(s.name, InfoIcon::Ai, s.opens, now);
            }
            break;
        case Hit::NoteBar:
            if (m_.note.go != Page::None) m_.panel = false;
            goTo(m_.note.go);
            dropNote();
            break;
        case Hit::AlertGo:
        case Hit::AlertLater:
            if (alertCount_ > 0) {
                reply(target.kind == Hit::AlertGo ? "open" : "later", alerts_[0].id);
                clearSession(alerts_[0].id);
                dismiss(alerts_[0].id);
                removeAlert(0, now);
            }
            break;
        case Hit::Volume:
        case Hit::None:
            break;
    }
}

// ---- time ----

void App::tick(uint32_t now) {
    m_.now = now;
    if (now - lastUp_ >= kUpMs) {
        lastUp_ = now;
        sendBare("up");
    }
    if (m_.connected && now - lastPc_ >= kLinkTimeoutMs) unlink(), measure();
    if (!dark_ && !m_.connected && now - lastPc_ >= kDarkAfterMs) {
        dark_ = true;
        cancelTouch(now);
    }
    if (m_.panel && now - panelUsed_ >= kPanelMs) m_.panel = false, changed();
    if (now - lastHistory_ >= kHistoryMs) {
        lastHistory_ = now;
        for (int i = 0; i < 4; ++i) {
            int16_t v = readingOf(m_.stats, i);
            memmove(m_.history[i], m_.history[i] + 1, kHistory - 1);
            m_.history[i][kHistory - 1] = v < 0 ? kNoSample : uint8_t(v > 254 ? 254 : v);
        }
        if (pager_.page() == int(Page::Pc)) changed();
    }
    if (m_.note.name[0]) {
        uint32_t life = m_.note.warn || m_.note.hot ? kWarnNoteMs : kNoteMs;
        if (now - noteSince_ >= life) {
            dropNote();
            changed();
        }
    }
    if (m_.flashing) {
        if (m_.answer == Answer::Waiting && now - flashSince_ >= kAnswerMs) {
            m_.answer = Answer::Failed;
            flashSince_ = now;
            changed();
        } else if (m_.answer != Answer::Waiting && now - flashSince_ >= kFlashMs) {
            m_.flashing = false;
            changed();
        }
    }
    if (holdingVolume_ && mode_ != Mode::Volume && now - volumeHeld_ >= kVolumeSettleMs) {
        holdingVolume_ = false;
        if (m_.audio.volume >= 0) m_.volume = m_.audio.volume;
        changed();
    }
    if (glowing_ && now - litAt_ >= kLitMs) {
        glowing_ = false;
        if (mode_ == Mode::None) m_.pressed = {Hit::None, 0};
        changed();
    }
    if (m_.timeKnown) {
        uint32_t local = epoch_ + int32_t(offset_) * 60 + (now - epochAt_) / 1000;
        if (local / 60 != m_.local / 60) changed();
        m_.local = local;
        // keep the difference small, so the millisecond clock can wrap
        uint32_t whole = (now - epochAt_) / 1000;
        epoch_ += whole;
        epochAt_ += whole * 1000;
    }
    bool shown = moreShowing();
    if (moreSeen_ && !shown) orderInfo(), measure(), changed();
    moreSeen_ = shown;
}

void App::render(Compositor& screen, uint32_t now) {
    float seconds = (now - stepped_) / 1000.0f;
    if (seconds > 0.05f) seconds = 0.05f;
    stepped_ = now;
    m_.now = now;
    pager_.step(seconds);
    m_.position = pager_.position() / Pager::kWidth;

    bool moving = false;
    auto glide = [&](float& v, float to, float rate) {
        float next = ease(v, to, rate, seconds);
        moving |= next != v;
        v = next;
    };
    bool needs = newestNeed() >= 0;
    glide(m_.redShown, needs ? 1 : 0, 11);
    auto open = [&](float& v, bool on, float within) {  // at an even speed, and closes quickly
        float next = on ? v + seconds / within : v - seconds / 0.14f;
        next = next > 1 ? 1 : next < 0 ? 0 : next;
        moving |= next != v;
        v = next;
    };
    open(m_.noteShown, m_.note.name[0], 0.28f);
    open(m_.alertShown, m_.alerting, 0.28f);
    open(m_.panelShown, m_.panel, 0.18f);
    for (int i = 0; i < 4; ++i) {
        float v = readingOf(m_.stats, i) < 0 ? 0 : tween_[i].value(now);
        moving |= v != m_.shown[i];
        m_.shown[i] = v;
    }

    if (m_.position != barAt_) {
        barAt_ = m_.position;
        screen.invalidate({0, kBodyH, kScreenW, kBarH});
    }
    if (dirty_ || moving) {
        dirty_ = false;
        screen.refresh();
    } else if (pager_.settled() && !m_.alerting && now - lanesAt_ >= 33) {
        // only the working lights move on their own
        lanesAt_ = now;
        if (pager_.page() == int(Page::Home)) {
            for (int i = 0; i < m_.rowCount; ++i)
                if (m_.rows[i].state == State::Work) {
                    screen.invalidate({geo::kLanesX + 36, geo::kLanesY, 96, geo::kLaneH});
                    break;
                }
        } else if (pager_.page() == int(Page::Ai)) {
            AiList list = aiList();
            for (int i = 0; i < list.count; ++i) {
                State s = m_.rows[list.items[i].row].state;
                if (!list.items[i].card && s == State::Work)
                    screen.invalidate({6, int16_t(list.items[i].y + 7), 7, 27});
            }
        }
    }
    screen.frame(pager_.visible(), kPages);
}

void App::setCalibrating(bool on, int step, int colourMode) {
    if (on && !m_.calibrating) cancelTouch(m_.now);
    m_.calibrating = on;
    m_.calStep = step;
    m_.colourMode = colourMode;
    changed();
}

Rgb App::led(uint32_t now) {
    led_.alert = m_.alerting;
    Rgb c = flashes_.pass(ledAt(led_, now), now);
    lit_ = c.lit();
    return c;
}

}  // namespace deck
