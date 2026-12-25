#include <initializer_list>

#include "input.h"
#include "test.h"

using namespace deck;

TEST(debounce_needs_stable_contact) {
    Debouncer d;
    CHECK(d.sample(true, {10, 10}, 0) == TouchEvent::None);
    CHECK(d.sample(false, {0, 0}, 10) == TouchEvent::None);
    CHECK(d.sample(true, {10, 10}, 20) == TouchEvent::None);
    CHECK(d.sample(true, {10, 10}, 30) == TouchEvent::None);
    CHECK(d.sample(true, {10, 10}, 40) == TouchEvent::Press);
    CHECK(d.sample(false, {0, 0}, 50) == TouchEvent::None);  // bounce
    CHECK(d.sample(true, {12, 10}, 60) == TouchEvent::Move);
    CHECK(d.sample(false, {0, 0}, 80) == TouchEvent::None);
    CHECK(d.sample(false, {0, 0}, 100) == TouchEvent::Release);
    CHECK(d.sample(false, {0, 0}, 110) == TouchEvent::None);
}

TEST(debounce_ignores_one_wild_sample) {
    Debouncer d;
    for (int i = 0; i < 4; ++i) d.sample(true, {100, 100}, i * 10);
    d.sample(true, {300, 5}, 40);
    CHECK(d.sample(false, {0, 0}, 90) == TouchEvent::Release);
    CHECK(d.point().x == 100 && d.point().y == 100);
}

TEST(default_calibration_maps_range) {
    Calibration c = defaultCalibration();
    CHECK(c.sane());
    Point a = c.map({140, 200}), b = c.map({3760, 3850});
    CHECK(a.x == 0 && a.y == 0);
    CHECK(b.x == 319 && b.y == 239);
    Point t = orient(c.map({140, 200}), true);
    CHECK(t.x == 319 && t.y == 239);
}

namespace {

// A panel whose axes are swapped and one reversed, fixed to the glass:
// it reads positions in the normal orientation.
Point rawAt(Point glass) { return {int16_t(300 + glass.y * 14), int16_t(3800 - glass.x * 11)}; }

bool near(Point a, Point b) {
    return a.x >= b.x - 1 && a.x <= b.x + 1 && a.y >= b.y - 1 && a.y <= b.y + 1;
}

}  // namespace

TEST(corners_map_in_both_orientations) {
    const Point corners[4] = {{0, 0}, {319, 0}, {319, 239}, {0, 239}};
    for (bool calibratedFlipped : {false, true}) {
        Point taps[kCalPoints];
        for (int i = 0; i < kCalPoints; ++i)
            taps[i] = rawAt(orient(calibrationTarget(i), calibratedFlipped));
        Calibration c;
        CHECK(solveCalibration(taps, calibratedFlipped, c));
        for (bool usedFlipped : {false, true})
            for (Point shown : corners) {
                Point got = orient(c.map(rawAt(orient(shown, usedFlipped))), usedFlipped);
                CHECK(near(got, shown));
            }
    }
}

TEST(default_corners_turn_with_the_screen) {
    Calibration c = defaultCalibration();
    const Point raws[4] = {{422, 600}, {3455, 551}, {3467, 3421}, {434, 3470}};
    const Point normal[4] = {{24, 24}, {295, 24}, {295, 215}, {24, 215}};
    for (int i = 0; i < 4; ++i) {
        CHECK(near(c.map(raws[i]), normal[i]));
        CHECK(near(orient(c.map(raws[i]), true), normal[(i + 2) % 4]));
    }
}

TEST(rejects_bad_taps) {
    Calibration c;
    Point same[kCalPoints] = {{500, 500}, {500, 500}, {500, 500}, {500, 500}};
    CHECK(!solveCalibration(same, false, c));
    Point line[kCalPoints] = {{100, 100}, {200, 200}, {300, 300}, {400, 400}};
    CHECK(!solveCalibration(line, false, c));
    Point stray[kCalPoints] = {{500, 500}, {3500, 500}, {3500, 3500}, {2000, 900}};
    CHECK(!solveCalibration(stray, false, c));
}
