// The RGB LED behind the stand: only its glow is seen, so it is full on or off.
#pragma once
#include <stdint.h>

namespace deck {

constexpr bool kLedInUse = true;  // false keeps it dark for good

constexpr uint32_t kFlashPeriodMs = 340;  // 170 on, 170 off: under 3 a second
constexpr uint32_t kFlashOnMs = 170;
constexpr uint32_t kUrgentMs = 8000;  // flashing without a pause after an alert arrives
constexpr uint32_t kPairEvery = 9;    // then two flashes every 9 periods, 3 s
constexpr int kFlashesPerSecond = 3;

struct Rgb {
    uint8_t r, g, b;
    bool lit() const { return r || g || b; }
};

struct LedState {
    bool alert;
    uint32_t since;  // when the newest alert arrived
};

// The pattern wanted at this moment. Flashes sit on a fixed grid, so no order of
// arrivals and answers can put two closer than one period.
Rgb ledAt(const LedState& state, uint32_t now);

// The last guard: never more than kFlashesPerSecond onsets or colour changes
// within a second. A flash over the limit is left out whole.
class FlashLimit {
public:
    Rgb pass(Rgb wanted, uint32_t now);

private:
    uint32_t onset_[kFlashesPerSecond] = {};
    int count_ = 0, next_ = 0;
    uint8_t hue_ = 0;  // channels of the flash in progress
    bool blocked_ = false;
};

}  // namespace deck
