// What arrives by itself: what was there breaks up into pixels, and what comes gets clear.
// What answers a touch never does, page turns included.
#pragma once
#include <stdint.h>

namespace deck {

constexpr int kPixelSteps = 6;
struct PixelStep {
    int8_t size;
    bool fresh;  // of what comes, else of what was there
};
constexpr PixelStep kPixels[kPixelSteps] = {{8, false}, {16, false}, {32, true}, {16, true}, {8, true}, {4, true}};

}  // namespace deck
