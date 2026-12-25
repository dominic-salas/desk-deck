#include "tracker.h"

#include <math.h>

namespace deck {

void Tracker::reset() {
    phase_ = Phase::Idle;
    seen_ = 0;
    axis_ = Axis::None;
    corrected_ = false;
    farthest_ = 0;
    pastCount_ = pastNext_ = 0;
    fx_.reset();
    fy_.reset();
}

void Tracker::cancel() {
    if (phase_ == Phase::Idle) return;
    reset();
    phase_ = Phase::Cancelled;
}

Axis Tracker::clearly() const {
    float dx = fabsf(fx_.value() - originX_), dy = fabsf(fy_.value() - originY_);
    if (dx >= kClear * dy) return Axis::Sideways;
    return dy >= kClear * dx ? Axis::Vertical : Axis::None;
}

void Tracker::decide() {
    float travel = hypotf(fx_.value() - originX_, fy_.value() - originY_);
    if (travel > farthest_) farthest_ = travel;
    Axis now = clearly();
    if (now == Axis::None || now == axis_) return;
    if (axis_ == Axis::None) {
        axis_ = now;
    } else if (!corrected_ && farthest_ < kCorrect) {
        axis_ = now;
        corrected_ = true;
    }
}

TouchInfo Tracker::info(Touched type) const {
    TouchInfo t{};
    t.type = type;
    t.axis = axis_;
    t.x = int16_t(lroundf(fx_.value()));
    t.y = int16_t(lroundf(fy_.value()));
    if (phase_ == Phase::Drag) {
        t.dx = fx_.value() - startX_;
        t.dy = fy_.value() - startY_;
    }
    return t;
}

void Tracker::remember(uint32_t now) {
    past_[pastNext_] = {fx_.value(), fy_.value(), now};
    pastNext_ = (pastNext_ + 1) % kHistory;
    if (pastCount_ < kHistory) ++pastCount_;
}

TouchInfo Tracker::finish() {
    TouchInfo t{};
    if (phase_ == Phase::Down) t = info(Touched::Tap);
    if (phase_ == Phase::First && lastGood_ - firstAt_ >= kBriefMs) {
        // too short for a Down: still a tap, placed from what there is
        window_[seen_ % kWindow] = held_.p;
        ++seen_;
        Point m = median();
        t = info(Touched::Tap);
        t.x = m.x;
        t.y = m.y;
        t.brief = true;
    }
    if (phase_ == Phase::Drag) {
        t = info(Touched::DragEnd);
        if (axis_ == Axis::Sideways && clearly() != Axis::Sideways) t.axis = Axis::None;
        // from the last good sample back, so the dropout before lifting is not counted
        const Past& newest = past_[(pastNext_ + kHistory - 1) % kHistory];
        const Past* oldest = &newest;
        for (int i = 2; i <= pastCount_; ++i) {
            const Past& p = past_[(pastNext_ + kHistory - i) % kHistory];
            if (newest.t - p.t > kVelocityMs) break;
            oldest = &p;
        }
        if (newest.t != oldest->t) {
            float seconds = (newest.t - oldest->t) / 1000.0f;
            t.vx = (newest.x - oldest->x) / seconds;
            t.vy = (newest.y - oldest->y) / seconds;
        }
    }
    reset();
    return t;
}

Point Tracker::median() const {
    int n = seen_ < kWindow ? seen_ : kWindow;
    int16_t x[kWindow], y[kWindow];
    for (int i = 0; i < n; ++i) {  // insertion sort, each axis
        int j = i;
        for (; j > 0 && x[j - 1] > window_[i].x; --j) x[j] = x[j - 1];
        x[j] = window_[i].x;
        for (j = i; j > 0 && y[j - 1] > window_[i].y; --j) y[j] = y[j - 1];
        y[j] = window_[i].y;
    }
    return {x[n / 2], y[n / 2]};
}

TouchInfo Tracker::take(const Raw& raw) {
    window_[seen_ % kWindow] = raw.p;
    ++seen_;
    if (seen_ < kFirst) return {};
    Point m = median();
    float weight = float(raw.z - kZHold) / (kZFull - kZHold);
    weight = weight < 0.25f ? 0.25f : weight > 1 ? 1 : weight;
    float seconds = raw.t / 1000.0f;
    fx_.filter(m.x, seconds, weight);
    fy_.filter(m.y, seconds, weight);
    remember(raw.t);

    if (phase_ == Phase::First) {
        phase_ = Phase::Down;
        originX_ = fx_.value();
        originY_ = fy_.value();
        return info(Touched::Down);
    }
    if (phase_ == Phase::Down) {
        float dx = fx_.value() - originX_, dy = fy_.value() - originY_;
        if (dx * dx + dy * dy <= kSlop * kSlop) return {};
        phase_ = Phase::Drag;
        decide();
        startX_ = fx_.value();
        startY_ = fy_.value();
        return info(Touched::DragStart);
    }
    decide();
    return info(Touched::Drag);
}

TouchInfo Tracker::sample(bool touched, Point p, int z, uint32_t now) {
    if (!touched || z < (phase_ == Phase::Idle ? kZPress : kZHold)) {
        // a finger already on its way counts as moving before the drag is certain
        bool moving = phase_ == Phase::Drag ||
                      (phase_ == Phase::Down && (fabsf(held_.p.x - originX_) > kSlop ||
                                                 fabsf(held_.p.y - originY_) > kSlop));
        uint32_t allowed = moving ? kMovingGapMs : kStillGapMs;
        if (phase_ == Phase::Idle || now - lastGood_ < allowed) return {};
        if (phase_ == Phase::Cancelled) {
            reset();
            return {};
        }
        return finish();
    }
    auto apart = [](Point a, Point b) {
        int dx = a.x - b.x, dy = a.y - b.y;
        return dx * dx + dy * dy > kJump * kJump;
    };
    if (phase_ != Phase::Idle && phase_ != Phase::Cancelled) {
        bool jumped = now - seenAt_ <= kJumpMs && apart(p, held_.p) &&
                      !(doubting_ && !apart(p, suspect_));
        doubting_ = jumped;
        suspect_ = p;
        seenAt_ = now;
        if (jumped) return {};
    }
    seenAt_ = lastGood_ = now;
    if (phase_ == Phase::Cancelled) return {};
    Raw raw{p, z, now};
    if (phase_ == Phase::Idle) {
        reset();
        phase_ = Phase::First;
        firstAt_ = now;
        doubting_ = false;
        held_ = raw;
        return {};
    }
    TouchInfo event = take(held_);
    held_ = raw;
    return event;
}

bool PagerTouch::apply(const TouchInfo& t, Pager& pager) {
    switch (t.type) {
        case Touched::Down:
            caught_ = !pager.settled() && t.y < barTop_;  // the bar answers at once
            if (caught_) pager.grab();
            break;
        case Touched::DragStart:
            if (t.axis == Axis::Sideways && !pager.held()) pager.grab();
            break;
        case Touched::Drag:
            if (t.axis == Axis::Sideways) pager.drag(t.dx);
            break;
        case Touched::DragEnd:
            pager.release(t.axis == Axis::Sideways ? t.vx : 0);
            break;
        case Touched::Tap:
            pager.release(0);  // does nothing unless caught
            return !caught_;
        case Touched::None:
            break;
    }
    return false;
}

}  // namespace deck
