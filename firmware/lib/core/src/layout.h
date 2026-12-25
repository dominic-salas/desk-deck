// Screen size and the fixed split between pages and the bar (320x240 landscape).
#pragma once
#include "model.h"

namespace deck {

struct Rect {
    int16_t x, y, w, h;
};

constexpr int kScreenW = 320;
constexpr int kScreenH = 240;
constexpr int kBarH = 40;
constexpr int kBodyH = kScreenH - kBarH;

}  // namespace deck
