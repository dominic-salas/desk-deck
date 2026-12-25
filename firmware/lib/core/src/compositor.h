// Sends the frame in strips: whole pages while they move, else only what changed.
// Everything below barTop is fixed and never moves with the pages.
#pragma once
#include "canvas.h"
#include "motion.h"

namespace deck {

constexpr int kStripW = 32;
constexpr size_t kStripPixels = size_t(kStripW) * 240;

class Scene {
public:
    // Page coordinates: (0, 0) is the page's top left wherever it is on screen.
    virtual void paintPage(int page, Canvas& canvas) = 0;
    virtual void paintFixed(Canvas& canvas) = 0;  // screen coordinates
    virtual void paintOverlay(Canvas&) {}         // over everything: notes, alerts

protected:
    ~Scene() = default;
};

// Two buffers of kStripPixels, so one can be sent while the next is painted.
class Sink {
public:
    virtual uint16_t* acquire() = 0;  // waits until a buffer is free
    virtual void send(const Rect& area, const uint16_t* pixels) = 0;
    virtual void begin() {}    // before the first strip of a moving frame
    virtual void between() {}  // after each strip: the place to sample touch

protected:
    ~Sink() = default;
};

class Compositor {
public:
    static constexpr int kMaxDirty = 8;

    // Strips are vertical and go in the direction the panel scans.
    Compositor(Sink& sink, Scene& scene, int barHeight, bool rightToLeft = false)
        : sink_(sink), scene_(scene), barTop_(240 - barHeight), rightToLeft_(rightToLeft) {}

    void invalidate(const Rect& area);  // screen coordinates
    void invalidateAll() { fresh_ = true; }
    // Repaints everything and sends only the strips that came out different.
    void refresh() { refresh_ = true; }
    // Returns whether anything was sent.
    bool frame(View2 view, int pageCount);

private:
    static constexpr int kStrips = Pager::kWidth / kStripW;
    void paint(const Rect& area, View2 view, int pageCount, bool compare);

    Sink& sink_;
    Scene& scene_;
    int barTop_;
    bool rightToLeft_;
    Rect dirty_[kMaxDirty] = {};
    int count_ = 0;
    View2 last_{0, 0, 1};
    bool fresh_ = true;
    bool refresh_ = false;
    uint32_t sum_[kStrips] = {};  // of each whole strip on the panel, 0 unknown
    bool sent_ = false;
    int pages_ = 0;
};

}  // namespace deck
