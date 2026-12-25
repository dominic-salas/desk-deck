#include "demo.h"

#include <stdio.h>

namespace deck {

namespace {
constexpr uint16_t kBg = 0x1082, kPanel = 0x18E3, kLine = 0x4208, kInk = 0xFFFF;
}

void DemoScene::paintPage(int page, Canvas& c) {
    c.fill(0, 0, 320, 240 - kBarH, kBg);
    char text[24];
    snprintf(text, sizeof text, "Page %d", page + 1);
    drawText(c, fontBold16, 12, 20, text, kInk);
    for (int i = 0; i < 4; ++i) {
        Rect r{int16_t(8 + 156 * (i % 2)), int16_t(30 + 90 * (i / 2)), 148, 82};
        if (!c.touches(r.x, r.y, r.w, r.h)) continue;
        c.roundRect(r, 8, kPanel, kLine);
        snprintf(text, sizeof text, "%d%%", (value + 13 * i + page) % 100);
        drawText(c, fontCond32, r.x + 12, r.y + 40, text, kInk);
        drawText(c, fontBold14, r.x + 12, r.y + 62, "Sample reading", kInk);
        c.arc(r.x + 116, r.y + 30, 22, 5, 135, 270, kLine);
        c.arc(r.x + 116, r.y + 30, 22, 5, 135, 270.0f * ((value + 13 * i) % 100) / 100, kInk);
        float x = r.x + 10, y = r.y + 72;
        for (int k = 1; k <= 12; ++k) {
            float nx = r.x + 10 + k * 10.5f, ny = r.y + 72 - (k * (7 + i) + page) % 9;
            c.line(x, y, nx, ny, 1.5f, kInk);
            x = nx, y = ny;
        }
    }
}

void DemoScene::paintFixed(Canvas& c) {
    c.fill(0, 240 - kBarH, 320, kBarH, kPanel);
    c.fill(0, 240 - kBarH, 320, 1, kLine);
    for (int i = 0; i < kPages; ++i) {
        Rect r{int16_t(i * 50 + 6), int16_t(240 - kBarH + 6), 40, 24};
        c.roundRect(r, 8, kPanel, kLine);
    }
    int x = int(position * 50) + 6;
    c.roundRect({int16_t(x < 0 ? 0 : x > 256 ? 256 : x), int16_t(240 - kBarH + 6), 40, 24}, 8,
                kInk, kInk);
}

}  // namespace deck
