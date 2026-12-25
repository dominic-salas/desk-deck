#include "compositor.h"

namespace deck {

namespace {

Rect join(const Rect& a, const Rect& b) {
    int x0 = a.x < b.x ? a.x : b.x, y0 = a.y < b.y ? a.y : b.y;
    int x1 = a.x + a.w > b.x + b.w ? a.x + a.w : b.x + b.w;
    int y1 = a.y + a.h > b.y + b.h ? a.y + a.h : b.y + b.h;
    return {int16_t(x0), int16_t(y0), int16_t(x1 - x0), int16_t(y1 - y0)};
}

long growth(const Rect& a, const Rect& b) {
    Rect j = join(a, b);
    return long(j.w) * j.h - long(a.w) * a.h;
}

// FNV-1a over words; never 0.
uint32_t checksum(const uint16_t* px, size_t count) {
    uint32_t h = 2166136261u;
    size_t i = 0;
    for (; i + 1 < count; i += 2)
        h = (h ^ (uint32_t(px[i]) | uint32_t(px[i + 1]) << 16)) * 16777619u;
    if (i < count) h = (h ^ px[i]) * 16777619u;
    return h ? h : 1;
}

}  // namespace

void Compositor::invalidate(const Rect& wanted) {
    int x0 = wanted.x > 0 ? wanted.x : 0, y0 = wanted.y > 0 ? wanted.y : 0;
    int x1 = wanted.x + wanted.w < Pager::kWidth ? wanted.x + wanted.w : Pager::kWidth;
    int y1 = wanted.y + wanted.h < 240 ? wanted.y + wanted.h : 240;
    if (x1 <= x0 || y1 <= y0) return;
    Rect area{int16_t(x0), int16_t(y0), int16_t(x1 - x0), int16_t(y1 - y0)};
    if (count_ < kMaxDirty) {
        dirty_[count_++] = area;
        return;
    }
    int best = 0;
    for (int i = 1; i < kMaxDirty; ++i)
        if (growth(dirty_[i], area) < growth(dirty_[best], area)) best = i;
    dirty_[best] = join(dirty_[best], area);
}

void Compositor::paint(const Rect& area, View2 view, int pageCount, bool compare) {
    for (int done = 0; done < area.w; done += kStripW) {
        int w = area.w - done < kStripW ? area.w - done : kStripW;
        int x = rightToLeft_ ? area.x + area.w - done - w : area.x + done;
        Rect strip{int16_t(x), area.y, int16_t(w), area.h};
        uint16_t* buffer = sink_.acquire();
        Canvas canvas(buffer, strip);
        for (int i = 0; i < 2; ++i) {
            int left = view.offset + i * Pager::kWidth;
            canvas.restrictTo({int16_t(left), 0, int16_t(Pager::kWidth), int16_t(barTop_)});
            if (!canvas.clip.w || !canvas.clip.h) continue;
            canvas.ox = left;
            int page = i ? view.right : view.left;
            if (page >= 0 && page < pageCount)
                scene_.paintPage(page, canvas);
            else
                canvas.fill(0, 0, Pager::kWidth, barTop_, 0);  // past an end
        }
        canvas.ox = 0;
        canvas.restrictTo({0, int16_t(barTop_), Pager::kWidth, int16_t(240 - barTop_)});
        if (canvas.clip.w && canvas.clip.h) scene_.paintFixed(canvas);
        canvas.restrictTo(strip);
        scene_.paintOverlay(canvas);
        bool whole = area.x == 0 && area.w == Pager::kWidth && area.y == 0 && area.h == 240;
        int slot = x / kStripW;
        if (whole && compare) {
            uint32_t sum = checksum(buffer, size_t(w) * area.h);
            if (sum == sum_[slot]) {
                sink_.between();
                continue;  // already on the panel
            }
            sum_[slot] = sum;
        } else {
            for (int i = slot; i <= (x + w - 1) / kStripW; ++i) sum_[i] = 0;
        }
        sent_ = true;
        sink_.send(strip, buffer);
        sink_.between();
    }
}

bool Compositor::frame(View2 view, int pageCount) {
    bool moved = view.left != last_.left || view.offset != last_.offset ||
                 (view.offset && view.right != last_.right) || pageCount != pages_;
    pages_ = pageCount;
    last_ = view;
    sent_ = false;
    if (fresh_ || refresh_) {
        bool compare = !fresh_;
        fresh_ = refresh_ = false;
        count_ = 0;
        for (uint32_t& sum : sum_)
            if (!compare) sum = 0;
        paint({0, 0, Pager::kWidth, 240}, view, pageCount, true);
        return sent_;
    }
    if (moved) {
        sink_.begin();
        paint({0, 0, Pager::kWidth, int16_t(barTop_)}, view, pageCount, false);
    }
    for (int i = 0; i < count_; ++i) {
        Rect r = dirty_[i];
        if (moved && r.y + r.h <= barTop_) continue;  // already sent
        paint(r, view, pageCount, false);
    }
    count_ = 0;
    return sent_;
}

}  // namespace deck
