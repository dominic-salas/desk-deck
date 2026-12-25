// The board stands with its USB port on the right. A build that turns the
// picture or the touch must fail here first.
#include "input.h"
#include "test.h"
#include "../src/orientation.h"

using namespace deck;

TEST(desk_rotation_is_the_usb_right_landscape) {
    CHECK(kDeskRotation == 3);
    CHECK(kFlippedRotation == 1);
}

TEST(default_touch_mapping_matches_the_desk_rotation) {
    const Calibration cal = defaultCalibration();
    // controller readings near each corner, and where they are on the desk
    const struct { Point raw, screen; } corners[] = {{{420, 600}, {24, 24}},
                                                     {{3740, 550}, {320, 24}},
                                                     {{3740, 3400}, {320, 214}},
                                                     {{420, 3450}, {23, 214}}};
    for (const auto& c : corners) {
        Point at = orient(cal.map(c.raw), false);
        CHECK(at.x >= c.screen.x - 4 && at.x <= c.screen.x + 4);
        CHECK(at.y >= c.screen.y - 4 && at.y <= c.screen.y + 4);
    }
    CHECK(orient({10, 20}, false).x == 10 && orient({10, 20}, false).y == 20);
    CHECK(orient({10, 20}, true).x == 309 && orient({10, 20}, true).y == 219);
}
