// Movement: the settle spring, the pager, eased values and the touch filter.
#pragma once
#include <stdint.h>

namespace deck {

// Critically damped, solved exactly, so any frame time is stable.
class Spring {
public:
    static constexpr float kRate = 19.0f;  // per second; settles in about 0.35 s
    void start(float from, float target, float velocity);
    float step(float seconds);
    void stop() { done_ = true; }
    bool done() const { return done_; }
    float position() const { return x_; }
    float velocity() const { return v_; }
    float target() const { return target_; }

private:
    float x_ = 0, v_ = 0, target_ = 0;
    bool done_ = true;
};

enum class Edge : uint8_t { RubberBand, Wrap };

struct View2 {
    int left;    // page whose left edge is at offset
    int offset;  // 0 .. -319; the right page starts at offset + 320
    int right;   // outside 0 .. count-1 means there is no page there
};

// Horizontal pages. position() is in pixels: page * 320 when at rest.
// Finger distances and velocities are positive to the right.
class Pager {
public:
    static constexpr int kWidth = 320;
    static constexpr float kFlick = 250;       // px/s that turns the page by itself
    static constexpr float kProjection = 0.16f;  // seconds of travel added at release
    static constexpr float kMaxProjection = 0.62f * kWidth;
    static constexpr float kGive = 0.35f;  // how much the page follows past an end

    Pager(int count, Edge edge) : count_(count), edge_(edge) {}

    bool held() const { return held_; }
    void grab();            // a finger lands: stop where it is
    void drag(float dx);    // finger travel since grab()
    void release(float velocity);
    void go(int page);      // animated jump
    // Lets go and settles on a page, starting at this speed in px/s of position.
    void turn(int page, float velocity);
    void setCount(int count);
    void step(float seconds);

    float position() const { return pos_; }
    int page() const;  // the page at rest, or being headed for
    bool settled() const { return !held_ && spring_.done(); }
    View2 visible() const;

private:
    int wrapped(int page) const { return ((page % count_) + count_) % count_; }
    void normalise();

    int count_;
    Edge edge_;
    float pos_ = 0;
    float anchor_ = 0;  // unresisted position at grab()
    float heading_ = 0;  // the position it was settling to at grab()
    Spring spring_;
    bool held_ = false;
};

// A number that glides to each new value, 250 ms ease-out.
class Tween {
public:
    static constexpr uint32_t kMs = 250;
    void set(float v) { from_ = to_ = v; }  // no animation
    void to(float v, uint32_t now);
    float value(uint32_t now) const;
    float target() const { return to_; }
    bool moving(uint32_t now) const { return value(now) != to_ || (from_ != to_ && now - start_ < kMs); }

private:
    mutable float from_ = 0;
    float to_ = 0;
    uint32_t start_ = 0;
};

// Casiez et al. 2012: smooths a still finger, keeps up with a moving one.
class OneEuro {
public:
    static constexpr float kMinCutoff = 4.0f;  // Hz
    static constexpr float kBeta = 0.03f;      // Hz per px/s
    static constexpr float kSpeedCutoff = 2.0f;
    void reset() { started_ = false; }
    // weight 0..1 lowers how much this sample counts.
    float filter(float x, float seconds, float weight);
    float value() const { return x_; }

private:
    float x_ = 0, speed_ = 0, t_ = 0;
    bool started_ = false;
};

}  // namespace deck
