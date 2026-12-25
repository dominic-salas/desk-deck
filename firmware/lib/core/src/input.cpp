#include "input.h"

#include <math.h>

#include "layout.h"

namespace deck {

namespace {

int16_t median(int16_t a, int16_t b, int16_t c) {
    int16_t lo = a < b ? a : b, hi = a < b ? b : a;
    return c < lo ? lo : c > hi ? hi : c;
}

int16_t clampTo(float v, int limit) {
    if (!(v > 0)) return 0;
    if (v > limit - 1) return int16_t(limit - 1);
    return int16_t(v + 0.5f);
}

}  // namespace

TouchEvent Debouncer::sample(bool touched, Point p, uint32_t now) {
    if (!touched) {
        if (!down_) {
            count_ = 0;
            return TouchEvent::None;
        }
        if (now - lastTouch_ < kUpMs) return TouchEvent::None;
        down_ = false;
        count_ = 0;
        return TouchEvent::Release;
    }
    lastTouch_ = now;
    if (count_ == 0) next_ = 0;
    ring_[next_] = p;
    next_ = (next_ + 1) % 3;
    if (count_ < kDownSamples) ++count_;
    if (count_ < kDownSamples) return TouchEvent::None;
    point_ = {median(ring_[0].x, ring_[1].x, ring_[2].x), median(ring_[0].y, ring_[1].y, ring_[2].y)};
    if (down_) return TouchEvent::Move;
    down_ = true;
    return TouchEvent::Press;
}

Point Calibration::map(Point raw) const {
    return {clampTo(a * raw.x + b * raw.y + c, kScreenW), clampTo(d * raw.x + e * raw.y + f, kScreenH)};
}

bool Calibration::sane() const {
    const float v[] = {a, b, c, d, e, f};
    for (float x : v)
        if (!isfinite(x) || fabsf(x) > 10000) return false;
    float det = a * e - b * d;
    // a full-range panel is about (320/3500)*(240/3500) = 0.006
    return fabsf(det) > 0.002f && fabsf(det) < 0.05f;
}

Point orient(Point p, bool flipped) {
    if (!flipped) return p;
    return {int16_t(kScreenW - 1 - p.x), int16_t(kScreenH - 1 - p.y)};
}

Calibration defaultCalibration() {
    // measured on an E32R28T: raw values rise from the left and top edges
    return {0.08935f, -0.00038f, -13.45f, 0.00107f, 0.06654f, -16.34f};
}

Point calibrationTarget(int step) {
    // symmetric, so turning the screen only swaps opposite targets
    static const Point targets[kCalPoints] = {{24, 24}, {295, 24}, {295, 215}, {24, 215}};
    return targets[step % kCalPoints];
}

bool solveCalibration(const Point taps[kCalPoints], bool flipped, Calibration& out) {
    Point raw[kCalPoints];  // ordered by the target in the normal orientation
    for (int i = 0; i < kCalPoints; ++i) raw[(i + (flipped ? 2 : 0)) % kCalPoints] = taps[i];
    double mx = 0, my = 0, tx = 0, ty = 0;
    for (int i = 0; i < kCalPoints; ++i) {
        mx += raw[i].x;
        my += raw[i].y;
        Point t = calibrationTarget(i);
        tx += t.x;
        ty += t.y;
    }
    mx /= kCalPoints, my /= kCalPoints, tx /= kCalPoints, ty /= kCalPoints;

    double xx = 0, xy = 0, yy = 0, xu = 0, yu = 0, xv = 0, yv = 0;
    for (int i = 0; i < kCalPoints; ++i) {
        double x = raw[i].x - mx, y = raw[i].y - my;
        Point t = calibrationTarget(i);
        xx += x * x, xy += x * y, yy += y * y;
        xu += x * (t.x - tx), yu += y * (t.x - tx);
        xv += x * (t.y - ty), yv += y * (t.y - ty);
    }
    double det = xx * yy - xy * xy;
    if (!(det > 1e-3 * xx * yy) || det <= 0) return false;  // taps on one line

    Calibration c;
    double a = (xu * yy - yu * xy) / det, b = (yu * xx - xu * xy) / det;
    double d = (xv * yy - yv * xy) / det, e = (yv * xx - xv * xy) / det;
    c = {float(a), float(b), float(tx - a * mx - b * my),
         float(d), float(e), float(ty - d * mx - e * my)};
    if (!c.sane()) return false;
    for (int i = 0; i < kCalPoints; ++i) {
        Point t = calibrationTarget(i);
        double ex = c.a * raw[i].x + c.b * raw[i].y + c.c - t.x;
        double ey = c.d * raw[i].x + c.e * raw[i].y + c.f - t.y;
        if (ex * ex + ey * ey > 12.0 * 12.0) return false;
    }
    out = c;
    return true;
}

}  // namespace deck
