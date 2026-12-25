// What the board knows and what it does with messages, touches and time.
#pragma once
#include "compositor.h"
#include "input.h"
#include "led.h"
#include "model.h"
#include "protocol.h"
#include "tracker.h"

namespace deck {

constexpr uint32_t kLinkTimeoutMs = 5000;
constexpr uint32_t kAlertGuardMs = 400;
constexpr int kMaxAlerts = 8;
constexpr uint32_t kNoteMs = 3000;
constexpr uint32_t kWarnNoteMs = 6000;
constexpr uint32_t kLitMs = 90;  // a tapped thing stays lit
constexpr uint32_t kBounceMs = 300;
constexpr uint32_t kDarkAfterMs = 30000;  // without the PC: backlight off
constexpr uint32_t kUpMs = 5000;          // "still here" to the PC
constexpr uint32_t kAnswerMs = 1500;      // how long a button waits for "did"
constexpr uint32_t kFlashMs = 900;        // "Sent" on the button
constexpr uint32_t kPanelMs = 45000;      // the gaming panel closes by itself
constexpr uint32_t kVolumeEveryMs = 66;
constexpr uint32_t kVolumeSettleMs = 500;
constexpr int kHistory = 150;
constexpr uint32_t kHistoryMs = 2000;  // 150 points are 5 minutes
constexpr uint8_t kNoSample = 255;

// Gestures, as tuned in the design preview.
constexpr float kGain = 1.6f;         // the page moves this many times the finger
constexpr int kCommit = 28;           // finger px that change the page
constexpr int kRetreat = 12;          // this far back from the furthest point cancels
constexpr float kFlickFinger = 240;   // finger px/s that change the page by itself
constexpr int kTapSlop = 14;          // a finger on a button may wander this far
constexpr int kTapReach = 24;         // a drag no longer than this that turned no page is still a tap
constexpr int kPanelPull = 50;        // pulled down this far, the gaming panel closes
constexpr int kSnap = 10;             // and may miss it by this much
constexpr int kBarTouchY = 192;       // the bar answers from here down
constexpr uint32_t kTraceGapMs = 130;  // a touch is over after this long without one

// The keys of the Buttons and the Home page, left to right, top to bottom.
constexpr int kPageKeys = 8;
extern const Button kKeys[kPageKeys], kHomeKeys[kPageKeys];

// Where things are, shared by drawing and touch.
namespace geo {
constexpr int kLanesX = 186, kLanesY = 7, kLaneH = 24;
constexpr int kTopH = 72;  // of Home: the clock and the AIs
constexpr Rect kHero{172, 0, 148, kTopH};
constexpr int kStatY = 73, kStatH = 27;
// The keys of Home, four across and two down.
constexpr int kHomeKeysY = 101;
constexpr Rect homeRect(int i) {
    return {int16_t(6 + i % 4 * 78), int16_t(i < 4 ? 106 : 152), 74, 42};
}
// Nothing to press is smaller than 40 pixels: fingers land up to 19 from a key's middle.
// Up and down, since a finger that goes sideways turns the page.
constexpr Rect kVolume{8, 48, 44, 146};
// The keys of the Buttons page: the two mutes, the song, its keys, then the tools.
constexpr Rect keyRect(int i) {
    return i < 2 ? Rect{int16_t(8 + i * 156), 4, 148, 40}
                 : Rect{int16_t(58 + (i - 2) % 3 * 86), int16_t(i < 5 ? 82 : 126), 82, int16_t(i < 5 ? 40 : 68)};
}
constexpr Rect kSong{58, 46, 254, 34};
constexpr int kTileY = 124, kTileH = 76;
constexpr int kClearAllH = 40;
constexpr int kInfoH = 40;
constexpr int kTopRowH = 88, kRowH = 41, kQuietH = 40, kLostH = 46;
constexpr Rect kAlertGo{12, 182, 190, 46}, kAlertLater{212, 182, 96, 46};
// The gaming panel.
constexpr Rect kPanelLeft{12, 186, 144, 46}, kPanelRight{164, 186, 144, 46};
constexpr int kPanelTopH = 44, kPanelCloseX = 268, kPanelResetX = 196;
constexpr int kUseY = 82, kUseStep = 18, kUseX = 134, kUseW = 174;
// The bar holds five equal tabs; the strip to their right is the gaming bar's own.
// A finger is given a little more of it than is drawn.
constexpr int kTabW = 56, kGameX = kTabW * kPages, kGameTouchX = kGameX - 6;
constexpr int tabX(int i) { return i * kTabW; }
constexpr int tabAt(int x) { return x < 0 ? 0 : x >= kTabW * kPages ? kPages - 1 : x / kTabW; }
}  // namespace geo

class Output {
public:
    virtual void send(const char* line) = 0;
    virtual void chime() = 0;         // someone is needed
    virtual void tone(bool hot) = 0;  // a note: one soft tone, two if hot
    virtual void flip(bool on) = 0;   // turn the picture and touch by 180 degrees

protected:
    ~Output() = default;
};

enum class Hit : uint8_t {
    None, Hero, Stat, HomeKey, Row, Key, Volume, Tile, NoteBar, AlertGo, AlertLater, Clear, Info, ClearAll,
    PanelClose, PanelReset, PanelFine, PanelLag, PanelUndo
};

struct Target {
    Hit kind;
    uint8_t index;
    bool operator==(const Target& o) const { return kind == o.kind && index == o.index; }
};

enum class Answer : uint8_t { Waiting, Sent, Failed };

// One line of the Ai page.
struct AiItem {
    uint8_t row;  // index into Model::rows
    int16_t x, y, w, h;
    bool card;   // it needs you, shown large
    bool quiet;  // one of the small ones at the end, two in a line
};

struct AiList {
    AiItem items[kMaxRows];
    int count;
    int height;
};

// Everything that is drawn.
struct Model {
    bool connected;
    uint8_t infoOrder[kInfoRows];  // rows of More as drawn, flagged first
    bool clearAll;                 // the "Clear all" row is there
    bool quiet[4];                 // hot readings cleared on the board
    bool calibrating;
    int calStep, colourMode;
    Stats stats;
    Audio audio;
    int total;  // -1 unknown
    int rowCount;
    char lost[kLostLen + 1];  // why no AI can report
    Session rows[kMaxRows];
    uint32_t rowsAt;  // when they arrived, to count minutes on
    Game game;
    GameWhy why;
    bool panel;   // the gaming panel is open
    bool judged;  // and a verdict was given: verdict says what it changed
    bool undo;
    char verdict[kReasonLen + 1];
    bool playing = false;  // the PC plays something that Play would pause
    char song[kSongLen + 1], artist[kSongLen + 1];
    int infoCount;
    InfoRow info[kInfoRows];
    Note note;
    char noteInitial;  // what a note that is leaving has lost of its name
    Alert alert;  // the front one, or the one just closed
    bool alerting;
    uint8_t history[4][kHistory];  // oldest first
    int stat;                      // shown large on the PC page
    int volume;                    // -1 unknown
    Button flashKey;
    Answer answer;
    bool flashing;
    Target pressed;  // lit while kind is not None
    bool timeKnown;
    uint32_t local;  // seconds, local time
    int scroll[kPages], overflow[kPages];
    float position;  // pages
    float alertShown, redShown, noteShown, panelShown;  // 0..1
    float shown[4];                          // eased readings
    uint32_t now;
};

class App {
public:
    App(Output& out, const char* fw, const char* panel);

    void begin(uint32_t now);  // sends the boot hello
    void onLine(const char* line, size_t length, uint32_t now);
    // Every poll, about every 5 ms: a calibrated point and the pressure.
    void touch(bool down, Point at, int z, uint32_t now);
    void tick(uint32_t now);
    // Moves what is moving and sends what changed.
    void render(Compositor& screen, uint32_t now);
    void setCalibrating(bool on, int step = 0, int colourMode = 0);

    const Model& model() const { return m_; }
    AiList aiList() const;
    // Whole minutes since row i entered its state, -1 unknown.
    int minutes(int i) const;
    int newestNeed() const;  // row of the newest one that needs you, -1 none
    bool flagged(int stat) const;  // hot and not cleared
    int flags() const;             // rows of More still flagged
    bool calibrating() const { return m_.calibrating; }
    bool dark() const { return dark_; }  // backlight off
    Rgb led(uint32_t now);  // what to show now
    bool ledLit() const { return lit_; }
    int page() const { return pager_.page(); }

private:
    enum class Mode : uint8_t { None, Press, Swipe, Scroll, Volume, Bar, Undecided };

    // What one finger did, for the PC to read while it asks.
    struct Trace {
        bool open, lifted;
        Point first, last;
        int zmin, zmax, samples, gaps;
        uint32_t start, end;
        const char* kind;
        const char* hit;
    };

    // snapped to the nearest within kSnap; with a page, even while it moves
    Target hit(int x, int y, int page = -1) const;
    Target exact(int x, int y, int page = -1) const;
    void record(bool down, Point at, int z, uint32_t now);
    void gesture(const TouchInfo& t);
    bool moreShowing() const;
    void orderInfo();
    void takeInfo(const Message& m);
    void clearInfo(int row);
    void clearSession(const char* id);
    void hold(Target target);
    void refind();
    void unscroll();
    void openPanel(uint32_t now);
    void judge(const char* verdict);
    void dropNote();
    void opening(const char* name, InfoIcon icon, bool opens, uint32_t now);
    void down(const TouchInfo& t, uint32_t now);
    void drag(const TouchInfo& t, uint32_t now);
    void up(const TouchInfo& t, uint32_t now);
    void act(Target target, uint32_t now);
    void press(Button key, uint32_t now);
    void setVolume(int y, uint32_t now);
    void sendVolume(bool end, uint32_t now);
    void goTo(Page page);
    void cancelTouch(uint32_t now);
    void unlink();
    void restart();
    void measure();  // how far each page can scroll
    void addAlert(const Alert& alert, uint32_t now);
    void removeAlert(int index, uint32_t now);
    int findAlert(const char* id) const;
    int findDismissed(const char* id) const;
    void dismiss(const char* id);
    void forget(const char* id);
    void reply(const char* type, const char* id);
    void sendBare(const char* type);
    void changed() { dirty_ = true; }

    Output& out_;
    const char* fw_;
    const char* panel_;
    Model m_;
    Message message_;  // too large for the stack

    Tracker tracker_;
    Pager pager_{kPages, Edge::RubberBand};
    Mode mode_ = Mode::None;
    Point start_ = {};
    float swipeFrom_ = 0;
    int scrollFrom_ = 0, scrollY_ = 0, volumeFrom_ = -1;
    int home_ = 0, way_ = 0, away_ = 0;  // a swipe: page it began on, furthest travel
    float wander_ = 0;
    bool slid_ = false;  // a press that became a drag
    bool tracing_ = false;
    LedState led_ = {};
    FlashLimit flashes_;
    bool lit_ = false;
    Trace trace_ = {};
    bool caught_ = false, moreSeen_ = false;
    Target held_ = {Hit::None, 0};
    char heldId_[kLabelLen + 1] = {};  // the AI or the row that held_ points at
    bool glowing_ = false;  // a tapped thing stays lit for a moment
    uint32_t litAt_ = 0;

    bool dirty_ = true, dark_ = false;
    uint32_t lastPc_ = 0, lastUp_ = 0, lastHistory_ = 0;
    uint32_t cardGoneAt_ = 0u - kBounceMs;
    uint32_t noteSince_ = 0, alertSince_ = 0, panelSince_ = 0, panelUsed_ = 0, flashSince_ = 0, volumeSent_ = 0, volumeHeld_ = 0;
    bool holdingVolume_ = false;
    int volumeLast_ = -1;
    uint32_t epoch_ = 0, epochAt_ = 0;
    int offset_ = 0;
    uint32_t stepped_ = 0, lanesAt_ = 0;
    float barAt_ = -1;
    Tween tween_[4];

    Alert alerts_[kMaxAlerts] = {};
    int alertCount_ = 0;
    char dismissed_[kMaxAlerts][kIdLen + 1] = {};
    int nextDismissed_ = 0;
};

}  // namespace deck
