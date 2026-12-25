// Touch debouncing and calibration.
#pragma once
#include <stdint.h>

namespace deck {

struct Point {
    int16_t x, y;
};

enum class TouchEvent : uint8_t { None, Press, Move, Release };

// A reading at either end of the converter is the panel losing contact, not a place.
constexpr int kRail = 80;
inline bool atRail(Point raw) {
    return raw.x < kRail || raw.x > 4095 - kRail || raw.y < kRail || raw.y > 4095 - kRail;
}

// Feed one sample per poll. The point is a median of recent samples, so a
// single wild reading as the finger lifts does not move the release.
class Debouncer {
public:
    static constexpr int kDownSamples = 3;
    static constexpr uint32_t kUpMs = 40;
    TouchEvent sample(bool touched, Point p, uint32_t now);
    Point point() const { return point_; }

private:
    Point ring_[3] = {};
    Point point_ = {};
    int count_ = 0;
    int next_ = 0;
    bool down_ = false;
    uint32_t lastTouch_ = 0;
};

// screen = (a*rx + b*ry + c, d*rx + e*ry + f)
struct Calibration {
    float a, b, c, d, e, f;
    Point map(Point raw) const;  // clamped to the screen
    bool sane() const;
};

// Calibration maps to the normal orientation; a flipped screen mirrors the result.
Point orient(Point p, bool flipped);

// Typical values for this panel family; replaced by the calibration screen.
Calibration defaultCalibration();

constexpr int kCalPoints = 4;
Point calibrationTarget(int step);

// Least-squares affine fit. False if the taps do not describe the screen.
// flipped says how the screen was turned while the crosses were tapped.
bool solveCalibration(const Point raw[kCalPoints], bool flipped, Calibration& out);

}  // namespace deck
