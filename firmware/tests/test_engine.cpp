// The canvas and the compositor, drawn into a plain frame.
#include <vector>

#include "compositor.h"
#include "demo.h"
#include "test.h"

using namespace deck;

namespace {

struct Frame : Sink {
    uint16_t px[320 * 240] = {};
    uint16_t buf[2][kStripPixels];
    int turn = 0, sends = 0;
    long sent = 0;
    size_t largest = 0;
    uint16_t* acquire() override { return buf[turn ^= 1]; }
    void send(const Rect& r, const uint16_t* p) override {
        ++sends;
        sent += long(r.w) * r.h;
        if (size_t(r.w) * r.h > largest) largest = size_t(r.w) * r.h;
        for (int y = 0; y < r.h; ++y)
            for (int x = 0; x < r.w; ++x) px[(r.y + y) * 320 + r.x + x] = *p++;
    }
    uint16_t at(int x, int y) const { return px[y * 320 + x]; }
};

struct Blocks : Scene {
    void paintPage(int page, Canvas& c) override {
        c.fill(0, 0, 320, 210, uint16_t(page + 1));
        c.fill(10, 10, 4, 4, 0xFFFF);
    }
    void paintFixed(Canvas& c) override { c.fill(0, 210, 320, 30, 99); }
};

}  // namespace

TEST(compositor_draws_two_pages_at_an_offset_with_the_bar_still) {
    static Frame f;
    Blocks s;
    Compositor c(f, s, 30);
    c.frame({0, 0, 1}, 3);
    CHECK(f.at(0, 0) == 1 && f.at(319, 209) == 1 && f.at(0, 210) == 99 && f.at(11, 11) == 0xFFFF);
    CHECK(f.largest <= kStripPixels);
    f.sent = 0;
    c.frame({0, -100, 1}, 3);
    CHECK(f.at(0, 0) == 1 && f.at(219, 0) == 1 && f.at(220, 0) == 2 && f.at(230, 11) == 0xFFFF);
    CHECK(f.at(5, 225) == 99);
    CHECK(f.sent == 320L * 210);  // the bar is not resent
    c.frame({2, -100, 0}, 3);        // wraps: page 3 then page 1
    CHECK(f.at(0, 0) == 3 && f.at(300, 0) == 1);
}

TEST(compositor_sends_only_what_was_invalidated) {
    static Frame f;
    Blocks s;
    Compositor c(f, s, 30);
    c.frame({0, 0, 1}, 3);
    f.sent = 0, f.sends = 0;
    CHECK(!c.frame({0, 0, 1}, 3));
    CHECK(f.sends == 0);
    c.invalidate({100, 40, 60, 20});
    c.invalidate({200, 215, 20, 10});
    CHECK(c.frame({0, 0, 1}, 3));
    CHECK(f.sent == 60 * 20 + 20 * 10);
    for (int i = 0; i < 40; ++i) c.invalidate({int16_t(i * 8), 0, 4, 4});  // merged, not lost
    f.sent = 0;
    c.frame({0, 0, 1}, 3);
    CHECK(f.sent >= 40 * 16);
}

TEST(shapes_are_anti_aliased_and_clipped) {
    static uint16_t px[64 * 64];
    Canvas c(px, {0, 0, 64, 64});
    c.fill(0, 0, 64, 64, 0);
    c.roundRect({4, 4, 40, 30}, 10, 0xFFFF, 0xFFFF);
    CHECK(px[4 * 64 + 4] == 0 && px[20 * 64 + 20] == 0xFFFF);
    int partial = 0;
    for (int i = 0; i < 64 * 64; ++i) partial += px[i] != 0 && px[i] != 0xFFFF;
    CHECK(partial > 4);

    c.fill(0, 0, 64, 64, 0);
    c.line(5, 5, 55, 40, 4, 0xFFFF);
    CHECK(px[22 * 64 + 30] == 0xFFFF && px[5 * 64 + 40] == 0);

    c.fill(0, 0, 64, 64, 0);
    c.arc(32, 32, 20, 6, 0, 90, 0xFFFF);  // from 3 o'clock, clockwise
    CHECK(px[46 * 64 + 45] != 0);                   // lower right
    CHECK(px[18 * 64 + 18] == 0 && px[32 * 64 + 32] == 0);
    c.arc(32, 32, 20, 6, 0, 360, 0xFFFF);
    CHECK(px[32 * 64 + 15] == 0xFFFF);

    static uint16_t guard[16 * 16 + 2];
    guard[0] = guard[257] = 7;
    Canvas small(guard + 1, {10, 10, 16, 16});
    small.line(-50, -50, 90, 90, 9, 1);
    small.arc(12, 12, 30, 8, 30, 300, 1);
    small.roundRect({0, 0, 100, 100}, 12, 2, 3);
    CHECK(guard[0] == 7 && guard[257] == 7);
}

TEST(demo_scene_draws_at_any_offset_without_stray_pixels) {
    static Frame f;
    static DemoScene s;
    Compositor c(f, s, DemoScene::kBarH);
    for (int offset = 0; offset > -320; offset -= 17) c.frame({0, offset, 1}, DemoScene::kPages);
    c.frame({5, -160, 6}, DemoScene::kPages);  // past the last page: blank half
    CHECK(f.at(318, 100) == 0 && f.at(2, 100) != 0);
    CHECK(f.largest <= kStripPixels);
}
