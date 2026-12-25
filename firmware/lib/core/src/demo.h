// A load for measuring the engine: about as much drawing as a real page.
// Not a page design.
#pragma once
#include "compositor.h"

namespace deck {

class DemoScene : public Scene {
public:
    static constexpr int kPages = 6;
    static constexpr int kBarH = 40;
    float position = 0;  // in pages; the bar highlight follows it
    static Rect barArea() { return {0, 240 - kBarH, 320, kBarH}; }
    int value = 42;  // change it, then invalidate(valueArea())
    static Rect valueArea() { return {20, 40, 110, 46}; }

    void paintPage(int page, Canvas& canvas) override;
    void paintFixed(Canvas& canvas) override;
};

}  // namespace deck
