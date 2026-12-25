#include "led.h"

namespace deck {

Rgb ledAt(const LedState& s, uint32_t now) {
    if (!kLedInUse) return {0, 0, 0};
    if (!s.alert) return {0, 0, 0};
    uint32_t start = now - now % kFlashPeriodMs;  // of this period
    if (now - start >= kFlashOnMs || int32_t(start - s.since) < 0) return {0, 0, 0};
    uint32_t age = start - s.since;
    // periods counted from the first whole one after the arrival
    uint32_t index = age / kFlashPeriodMs;
    if (age >= kUrgentMs && index % kPairEvery >= 2) return {0, 0, 0};
    return {255, 0, 0};
}

Rgb FlashLimit::pass(Rgb wanted, uint32_t now) {
    uint8_t hue = uint8_t((wanted.r ? 4 : 0) | (wanted.g ? 2 : 0) | (wanted.b ? 1 : 0));
    if (!hue) {
        hue_ = 0;
        blocked_ = false;
        return wanted;
    }
    if (hue != hue_) {
        blocked_ = count_ == kFlashesPerSecond && now - onset_[next_] < 1000;
        if (!blocked_) {
            onset_[next_] = now;
            next_ = (next_ + 1) % kFlashesPerSecond;
            if (count_ < kFlashesPerSecond) ++count_;
        }
        hue_ = hue;
    }
    return blocked_ ? Rgb{0, 0, 0} : wanted;
}

}  // namespace deck
