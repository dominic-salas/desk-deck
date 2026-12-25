// Paints the pages, the bar and what covers them, from the app's model.
#pragma once
#include "app.h"

namespace deck {

constexpr uint16_t rgb(uint32_t c) {
    return uint16_t(((c >> 19) & 31) << 11 | ((c >> 10) & 63) << 5 | ((c >> 3) & 31));
}
// An even grey: green follows red and blue, so it has no tint.
constexpr uint16_t grey(uint32_t level) {
    uint32_t five = (level * 31 + 127) / 255;
    return uint16_t(five << 11 | (five * 2 + (five >> 4)) << 5 | five);
}

namespace colour {
constexpr uint16_t kBg = grey(0x12), kPanel = grey(0x1b), kRaised = grey(0x29), kLine = grey(0x33),
                   kTrack = grey(0x3c), kBright = grey(0xff), kDim = rgb(0xc0c0bc),
                   kRed = rgb(0xff4d38),  // needs you, only
    kRedDeep = rgb(0xb8301f), kRedDown = rgb(0xe23f2c), kOk = rgb(0x8fc48a),
                   kFree = rgb(0x2f8f52), kWarn = rgb(0xf2a93b),
                   kInk = grey(0x12);
}

class Ui : public Scene {
public:
    explicit Ui(const App& app) : app_(app) {}
    void paintPage(int page, Canvas& canvas) override;
    void paintFixed(Canvas& canvas) override;
    void paintOverlay(Canvas& canvas) override;

private:
    void home(Canvas& c);
    void ai(Canvas& c);
    void buttons(Canvas& c);
    void pc(Canvas& c);
    void more(Canvas& c);
    void alert(Canvas& c);
    void note(Canvas& c);
    void calibration(Canvas& c);
    void panel(Canvas& c);
    void reveal(Canvas& c, float cx, float cy, float shown, void (Ui::*paint)(Canvas&));

    const App& app_;
};

}  // namespace deck
