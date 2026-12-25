// Turns resistive panel samples (screen coordinates and pressure) into presses,
// taps and drags.
#pragma once
#include <stdint.h>

#include "input.h"
#include "motion.h"

namespace deck {

enum class Touched : uint8_t {
    None,
    Down,       // show the press
    DragStart,  // the press is no longer a tap
    Drag,
    Tap,
    DragEnd,
};

// Which way a drag goes; None while it is too slanted to tell.
enum class Axis : uint8_t { None, Sideways, Vertical };

struct TouchInfo {
    Touched type;
    Axis axis;        // drags; a DragEnd is Sideways only if the whole travel was
    bool brief;       // a Tap too short to have been a Down first
    int16_t x, y;     // filtered position
    float dx, dy;     // travel since DragStart
    float vx, vy;     // DragEnd: px/s at release
};

class Tracker {
public:
    // z is the pressure estimate from the controller. Pressing takes more than
    // staying down. All three are to be tuned from recorded traces.
    static constexpr int kZPress = 350;  // to start a touch
    static constexpr int kZHold = 200;   // to stay down
    static constexpr int kZFull = 1200;
    static constexpr float kSlop = 10;   // further than this from the press is a drag
    static constexpr float kClear = 1.7f;  // one travel this many times the other decides
    static constexpr float kCorrect = 32;  // a wrong lock can turn round once below this
    static constexpr int kWindow = 5;  // median over this many samples
    static constexpr int kFirst = 3;   // the press point is the median of these
    static constexpr uint32_t kStillGapMs = 70;    // taps stay quick
    static constexpr uint32_t kMovingGapMs = 120;  // drags survive dropouts
    static constexpr uint32_t kVelocityMs = 80;
    // A point this far from the last one, this soon, waits for a second to agree.
    static constexpr int kJump = 60;
    static constexpr uint32_t kJumpMs = 10;
    static constexpr uint32_t kBriefMs = 4;  // shortest contact that is a tap

    // Feed every poll, about every 5 ms.
    TouchInfo sample(bool touched, Point p, int z, uint32_t now);
    void reset();
    // Drops the touch in progress, as when an alert covers the screen: nothing
    // more is reported until the finger has lifted.
    void cancel();
    float x() const { return fx_.value(); }
    bool active() const { return phase_ != Phase::Idle; }

private:
    enum class Phase : uint8_t { Idle, First, Down, Drag, Cancelled };
    struct Raw {
        Point p;
        int z;
        uint32_t t;
    };
    struct Past {
        float x, y;
        uint32_t t;
    };
    static constexpr int kHistory = 24;

    TouchInfo info(Touched type) const;
    TouchInfo finish();
    TouchInfo take(const Raw& raw);
    Axis clearly() const;  // of the travel from the press
    void decide();
    Point median() const;
    void remember(uint32_t now);

    Phase phase_ = Phase::Idle;
    OneEuro fx_, fy_;
    Raw held_ = {};  // one sample behind: the last before a lift jumps
    Point window_[kWindow] = {};
    int seen_ = 0;
    float originX_ = 0, originY_ = 0, startX_ = 0, startY_ = 0;
    Axis axis_ = Axis::None;
    bool corrected_ = false;
    float farthest_ = 0;
    Past past_[kHistory] = {};
    int pastCount_ = 0, pastNext_ = 0;
    uint32_t lastGood_ = 0, firstAt_ = 0, seenAt_ = 0;
    Point suspect_ = {};
    bool doubting_ = false;
};

// What a touch does to the pager. A finger that lands on moving pages catches
// them, and its tap then belongs to the catch, not to whatever is under it.
class PagerTouch {
public:
    // Pages end at this screen row; below it is the fixed bar.
    explicit PagerTouch(int barTop = 200) : barTop_(barTop) {}
    // Returns true when the event is a tap for the page or the bar to act on.
    bool apply(const TouchInfo& touch, Pager& pager);
    bool caught() const { return caught_; }  // no press feedback then

private:
    int barTop_;
    bool caught_ = false;
};

}  // namespace deck
