// Traces shaped like a resistive panel: jitter, dropouts, spikes, light contact.
#include <cmath>
#include <cstdio>
#include <string>

#include "tracker.h"
#include "traces.h"
#include "test.h"

using namespace deck;

namespace {

struct Hand {
    Tracker s;
    uint32_t now = 100;
    std::string log;  // D down, H/V drag start, T tap, E drag end
    TouchInfo last{};
    TouchInfo end{};
    int n = 0;

    void add(const TouchInfo& t) {
        if (t.type == Touched::Down) log += "D";
        if (t.type == Touched::DragStart) log += t.axis == Axis::Sideways ? "H" : t.axis == Axis::Vertical ? "V" : "U";
        if (t.type == Touched::Tap) log += "T";
        if (t.type == Touched::DragEnd) log += "E", end = t;
        if (t.type != Touched::None) last = t;
    }
    void touch(int x, int y, int z = 1500) {
        const int jitter[] = {0, 2, -1, 1, -2};
        int j = jitter[n++ % 5];
        add(s.sample(true, {int16_t(x + j), int16_t(y - j)}, z, now));
        now += 5;
    }
    void gap(int ms) {
        for (int t = 0; t < ms; t += 5) add(s.sample(false, {0, 0}, 0, now)), now += 5;
    }
    void hold(int x, int y, int ms) {
        for (int t = 0; t < ms; t += 5) touch(x, y);
    }
    void drag(int x0, int y0, int x1, int y1, int ms) {
        for (int i = 1, steps = ms / 5; i <= steps; ++i)
            touch(x0 + (x1 - x0) * i / steps, y0 + (y1 - y0) * i / steps);
    }
    void lift() { gap(200); }
};

}  // namespace

TEST(press_shows_within_20_ms) {
    Hand t;
    for (int i = 0; i < 3; ++i) t.touch(100, 100);
    CHECK(t.log == "");
    t.touch(100, 100);
    CHECK(t.log == "D");
}

TEST(the_sample_before_a_lift_is_ignored) {
    Tracker s;
    uint32_t now = 100;
    for (int i = 0; i < 10; ++i) s.sample(true, {100, 100}, 1500, now += 5);
    s.sample(true, {300, 10}, 1500, now += 5);
    TouchInfo last{};
    for (int i = 0; i < 30 && last.type == Touched::None; ++i) last = s.sample(false, {0, 0}, 0, now += 5);
    CHECK(last.type == Touched::Tap && last.x == 100 && last.y == 100);
}

TEST(jittery_tap_is_a_tap) {
    Hand t;
    t.hold(100, 100, 40), t.touch(106, 103), t.hold(97, 98, 40), t.lift();
    CHECK(t.log == "DT");
    CHECK(std::abs(t.last.x - 100) <= 6 && std::abs(t.last.y - 100) <= 6);
}

TEST(tap_reports_within_its_gap_limit) {
    Hand t;
    t.hold(100, 100, 60), t.gap(80);
    CHECK(t.log == "DT");
}

TEST(horizontal_drag_tracks_the_finger_and_ends_with_velocity) {
    Hand t;
    t.hold(250, 100, 40), t.drag(250, 100, 130, 108, 150);
    CHECK(t.log == "DH");
    // travel counts from where the drag was recognised, so nothing jumps
    CHECK(t.last.dx < -85 && t.last.dx > -116);
    t.lift();
    CHECK(t.log == "DHE");
    CHECK(t.end.vx < -600 && t.end.vx > -1000);
}

TEST(vertical_drag_is_told_apart) {
    Hand t;
    t.hold(100, 50, 40), t.drag(100, 50, 112, 180, 150), t.lift();
    CHECK(t.log == "DVE");
}

TEST(stopping_before_lifting_leaves_no_velocity) {
    Hand t;
    t.hold(250, 100, 40), t.drag(250, 100, 150, 100, 200), t.hold(150, 100, 150), t.lift();
    CHECK(t.log == "DHE" && std::fabs(t.end.vx) < 80);
}

TEST(dropouts_inside_a_drag_are_bridged) {
    Hand t;
    t.hold(250, 100, 40), t.drag(250, 100, 225, 100, 40), t.gap(110), t.drag(180, 101, 150, 102, 40);
    t.gap(60), t.drag(140, 102, 120, 102, 30), t.lift();
    CHECK(t.log == "DHE" && t.end.vx < -300);
}

TEST(spikes_are_rejected) {
    Hand t;
    t.hold(100, 100, 40), t.touch(315, 5), t.hold(100, 100, 30), t.touch(2, 230), t.hold(100, 100, 30);
    t.lift();
    CHECK(t.log == "DT");
    Hand first;
    first.touch(319, 0), first.hold(60, 180, 60), first.lift();
    CHECK(first.log == "DT" && std::abs(first.last.x - 60) <= 6);
}

TEST(light_contact_is_ignored_and_does_not_end_a_touch_early) {
    Hand t;
    for (int i = 0; i < 10; ++i) t.touch(200, 50, Tracker::kZPress - 1);
    CHECK(t.log == "");
    t.hold(100, 100, 40);
    for (int i = 0; i < 6; ++i) t.touch(30, 220, Tracker::kZHold - 1);  // wild as it lifts
    t.lift();
    CHECK(t.log == "DT" && std::abs(t.last.x - 100) <= 6);
}

TEST(a_touch_stays_down_at_less_pressure_than_it_started) {
    Hand t;
    t.hold(100, 100, 40);
    for (int i = 0; i < 40; ++i) t.touch(100, 100, Tracker::kZHold);
    CHECK(t.log == "D" && t.s.active());
}

TEST(weak_samples_count_for_less) {
    Hand strong, weak;
    strong.hold(100, 100, 40), weak.hold(100, 100, 40);
    for (int i = 0; i < 5; ++i) {
        strong.touch(140, 100, Tracker::kZFull);
        weak.touch(140, 100, Tracker::kZHold);
    }
    CHECK(weak.s.x() < strong.s.x());
}

TEST(tracker_reset_drops_the_touch) {
    Hand t;
    t.hold(50, 100, 40);
    t.s.reset();
    t.lift();
    CHECK(t.log == "D");
}

namespace {

struct Replay {
    int page, taps;
};

Replay replay(const char* name, int frameMs = 16) {
    const deck::Trace* trace = findTrace(name);
    Tracker tracker;
    Pager pager(6, Edge::RubberBand);
    PagerTouch bind;
    int taps = 0;
    for (uint32_t ms = 0; ms < trace->lengthMs; ms += 5) {
        TraceSample s = traceAt(*trace, ms);
        taps += bind.apply(tracker.sample(s.down, s.at, s.z, 1000 + ms), pager);
        if (ms % frameMs < 5) pager.step(frameMs / 1000.0f);
    }
    CHECK(pager.settled());
    return {pager.page(), taps};
}

}  // namespace

TEST(drawn_shapes_end_on_the_expected_page) {
    CHECK(replay("flick").page == 1);
    CHECK(replay("slow").page == 1);
    CHECK(replay("catch").page == 2);
    CHECK(replay("dropout").page == 1);
    CHECK(replay("noisytap").page == 0 && replay("noisytap").taps == 1);
    CHECK(replay("flick", 33).page == 1 && replay("flick").taps == 0);
}

TEST(tapping_moving_pages_catches_them_without_pressing) {
    Pager pager(6, Edge::RubberBand);
    PagerTouch bind;
    pager.go(3);
    pager.step(0.05f);
    TouchInfo t{};
    t.type = Touched::Down;
    bind.apply(t, pager);
    CHECK(pager.held() && bind.caught());
    t.type = Touched::Tap;
    CHECK(!bind.apply(t, pager));
    for (int i = 0; i < 100; ++i) pager.step(0.016f);
    CHECK(pager.settled());
}

TEST(a_cancelled_touch_stays_dead_until_lifted) {
    Hand t;
    t.hold(50, 100, 40);
    t.s.cancel();
    t.drag(50, 100, 200, 100, 100);
    t.lift();
    CHECK(t.log == "D");
    t.hold(60, 60, 40), t.lift();
    CHECK(t.log == "DDT");
}

TEST(the_bar_answers_while_pages_move) {
    Pager pager(6, Edge::RubberBand);
    PagerTouch bind;
    pager.go(3);
    pager.step(0.05f);
    TouchInfo t{};
    t.y = 220;
    t.type = Touched::Down;
    bind.apply(t, pager);
    CHECK(!pager.held() && !bind.caught());
    t.type = Touched::Tap;
    CHECK(bind.apply(t, pager));
}

namespace {

// What a straight drag of 70 px in 150 ms is read as: 'S' turns the page, 'V'
// scrolls, '-' does neither. The first 10 px wobble 6 px off the line.
char drag_at(float degrees, float wobble, uint32_t seed) {
    Tracker s;
    uint32_t now = 100;
    TouchInfo end{};
    char axis = '-';
    auto rnd = [&] { return int((seed = seed * 1103515245u + 12345u) >> 16); };
    float a = degrees * 3.14159265f / 180;
    for (int i = 0; i < 46; ++i) {
        float d = i < 6 ? 0 : (i < 36 ? (i - 6) * 70.0f / 30 : 70);
        float off = d < 10 ? wobble * std::sin(3.14159265f * d / 10) : 0;
        int x = int(std::lround(150 + d * std::cos(a) - off * std::sin(a))) + rnd() % 3 - 1;
        int y = int(std::lround(60 + d * std::sin(a) + off * std::cos(a))) + rnd() % 3 - 1;
        TouchInfo t = s.sample(true, {int16_t(x), int16_t(y)}, 1500, now += 5);
        if (t.type == Touched::DragStart || t.type == Touched::Drag)
            axis = t.axis == Axis::Sideways ? 'S' : t.axis == Axis::Vertical ? 'V' : '-';
    }
    for (int i = 0; i < 40 && end.type == Touched::None; ++i) {
        TouchInfo t = s.sample(false, {0, 0}, 0, now += 5);
        if (t.type != Touched::None) end = t;
    }
    // a page turns only if the drag also ended sideways
    if (axis == 'S' && end.axis != Axis::Sideways) axis = '-';
    return axis;
}

}  // namespace

TEST(sweep) {
    int side = 0, sides = 0, vert = 0, verts = 0;
    for (int degrees = 0; degrees <= 90; ++degrees)
        for (int run = 0; run < 40; ++run) {
            char got = drag_at(float(degrees), run % 2 ? 6.0f : -6.0f, uint32_t(degrees * 100 + run + 1));
            if (degrees <= 20) ++sides, side += got != 'S';
            if (degrees >= 65) ++verts, vert += got != 'V';
        }
    std::printf("misread: sideways %d of %d, vertical %d of %d\n", side, sides, vert, verts);
    CHECK(side == 0 && vert == 0);
}
