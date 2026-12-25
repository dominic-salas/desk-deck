#include "motion.h"

#include <math.h>

namespace deck {

void Spring::start(float from, float target, float velocity) {
    x_ = from;
    v_ = velocity;
    target_ = target;
    done_ = false;
}

float Spring::step(float seconds) {
    if (done_) return x_;
    float d = x_ - target_;
    float c = v_ + kRate * d;
    float decay = expf(-kRate * seconds);
    float next = (d + c * seconds) * decay;
    v_ = (c - kRate * (d + c * seconds)) * decay;
    x_ = target_ + next;
    if (fabsf(next) < 0.5f && fabsf(v_) < 20) {
        x_ = target_;
        v_ = 0;
        done_ = true;
    }
    return x_;
}

void Pager::grab() {
    heading_ = spring_.done() ? pos_ : spring_.target();
    spring_.stop();
    held_ = true;
    anchor_ = pos_;
    float max = float((count_ - 1) * kWidth);
    if (edge_ == Edge::RubberBand && pos_ < 0) anchor_ = pos_ / kGive;
    if (edge_ == Edge::RubberBand && pos_ > max) anchor_ = max + (pos_ - max) / kGive;
}

void Pager::drag(float dx) {
    if (!held_) return;
    pos_ = anchor_ - dx;
    if (edge_ != Edge::RubberBand) return;
    float max = float((count_ - 1) * kWidth);
    if (pos_ < 0) pos_ *= kGive;
    if (pos_ > max) pos_ = max + (pos_ - max) * kGive;
}

void Pager::release(float velocity) {
    if (!held_) return;
    held_ = false;
    float v = -velocity;
    float at = pos_ / kWidth;
    int target;
    if (v > kFlick) {
        target = int(floorf(at + 0.01f)) + 1;  // a hair short of a page counts as on it
        // another flick the same way while still travelling: one page further
        if (heading_ > pos_ + 1) target = int(lroundf(heading_ / kWidth)) + 1;
    } else if (v < -kFlick) {
        target = int(ceilf(at - 0.01f)) - 1;
        if (heading_ < pos_ - 1) target = int(lroundf(heading_ / kWidth)) - 1;
    } else {
        float ahead = v * kProjection;
        if (ahead > kMaxProjection) ahead = kMaxProjection;
        if (ahead < -kMaxProjection) ahead = -kMaxProjection;
        target = int(lroundf((pos_ + ahead) / kWidth));
    }
    // one page per swipe from where it was, or was going
    int from = int(lroundf(heading_ / kWidth));
    target = target < from - 1 ? from - 1 : target > from + 1 ? from + 1 : target;
    if (edge_ == Edge::RubberBand) target = target < 0 ? 0 : target > count_ - 1 ? count_ - 1 : target;
    spring_.start(pos_, float(target * kWidth), v);
}

void Pager::go(int page) {
    held_ = false;
    spring_.start(pos_, float(page * kWidth), spring_.done() ? 0 : spring_.velocity());
}

void Pager::turn(int page, float velocity) {
    if (edge_ == Edge::RubberBand) page = page < 0 ? 0 : page > count_ - 1 ? count_ - 1 : page;
    held_ = false;
    spring_.start(pos_, float(page * kWidth), velocity);
}

void Pager::setCount(int count) {
    if (count == count_ || count < 1) return;
    int now = page();
    count_ = count;
    spring_.stop();
    held_ = false;
    pos_ = float((now > count - 1 ? count - 1 : now) * kWidth);
}

void Pager::step(float seconds) {
    if (held_ || spring_.done()) return;
    pos_ = spring_.step(seconds);
    if (spring_.done()) normalise();
}

void Pager::normalise() {
    if (edge_ == Edge::Wrap) pos_ = float(wrapped(int(lroundf(pos_ / kWidth))) * kWidth);
}

int Pager::page() const {
    float at = spring_.done() ? pos_ : spring_.target();
    int p = int(lroundf(at / kWidth));
    if (edge_ == Edge::Wrap) return wrapped(p);
    return p < 0 ? 0 : p > count_ - 1 ? count_ - 1 : p;
}

View2 Pager::visible() const {
    int p = int(lroundf(pos_));
    int left = p >= 0 ? p / kWidth : -((-p + kWidth - 1) / kWidth);
    int offset = left * kWidth - p;
    if (edge_ == Edge::Wrap) return {wrapped(left), offset, wrapped(left + 1)};
    return {left, offset, left + 1};
}

void Tween::to(float v, uint32_t now) {
    if (v == to_) return;
    from_ = value(now);
    to_ = v;
    start_ = now;
}

float Tween::value(uint32_t now) const {
    uint32_t age = now - start_;
    if (from_ == to_ || age >= kMs) {
        from_ = to_;  // finished for good: the clock wraps every 49 days
        return to_;
    }
    float left = 1 - float(age) / kMs;
    return to_ + (from_ - to_) * left * left * left;
}

float OneEuro::filter(float x, float seconds, float weight) {
    if (!started_) {
        started_ = true;
        x_ = x;
        speed_ = 0;
        t_ = seconds;
        return x_;
    }
    float dt = seconds - t_;
    if (dt <= 0) return x_;
    t_ = seconds;
    auto alpha = [dt](float cutoff) { return 1 / (1 + 1 / (6.2831853f * cutoff * dt)); };
    speed_ += alpha(kSpeedCutoff) * ((x - x_) / dt - speed_);
    x_ += alpha(kMinCutoff + kBeta * fabsf(speed_)) * weight * (x - x_);
    return x_;
}

}  // namespace deck
