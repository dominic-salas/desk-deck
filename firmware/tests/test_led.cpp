#include <stdlib.h>

#include <vector>

#include "led.h"
#include "test.h"

using namespace deck;

TEST(an_alert_flashes_hard_for_8_s_then_in_pairs) {
    LedState s{true, 1000};
    int onsets = 0, later = 0;
    bool was = false;
    for (uint32_t t = 1000; t < 1000 + 8000 + 30600; ++t) {
        Rgb c = ledAt(s, t);
        CHECK(!c.g && !c.b && (c.r == 0 || c.r == 255));
        if (c.r && !was) ++(t < 9000 ? onsets : later);
        was = c.r;
    }
    CHECK(onsets >= 23 && onsets <= 24);
    CHECK(later >= 19 && later <= 21);  // two every 3.06 s for 30 s
}

TEST(never_more_than_three_flashes_in_any_second) {
    srand(7);
    for (int run = 0; run < 200; ++run) {
        FlashLimit limit;
        LedState s{false, 0};
        std::vector<uint32_t> onsets;
        bool was = false;
        for (uint32_t t = 1; t < 20000; ++t) {
            if (rand() % 90 == 0) {  // anything can happen at any time
                s.alert = rand() % 2;
                if (s.alert) s.since = t;
            }
            Rgb c = limit.pass(ledAt(s, t), t);
            if (c.lit() && !was) onsets.push_back(t);
            was = c.lit();
        }
        bool within = true;
        for (size_t i = kFlashesPerSecond; i < onsets.size(); ++i)
            within &= onsets[i] - onsets[i - kFlashesPerSecond] >= 1000;
        CHECK(within);
    }
}
