#include <initializer_list>
#include <cmath>

#include "motion.h"
#include "test.h"

using namespace deck;

namespace {

void run(Pager& p, float seconds, float dt = 1.0f / 60) {
    for (float t = 0; t < seconds; t += dt) p.step(dt);
}

void swipe(Pager& p, float dx, float velocity) {
    p.grab();
    p.drag(dx);
    p.release(velocity);
}

}  // namespace

TEST(spring_settles_without_ringing_at_any_frame_rate) {
    for (float dt : {0.004f, 0.016f, 0.05f, 0.3f}) {
        Spring s;
        s.start(0, 320, 0);
        float previous = 0;
        for (float t = 0; t < 1.0f; t += dt) {
            float x = s.step(dt);
            CHECK(x >= previous - 0.01f && x <= 320.01f);
            previous = x;
        }
        CHECK(s.done() && s.position() == 320);
    }
}

TEST(spring_starts_at_the_release_velocity) {
    Spring s;
    s.start(100, 320, 1500);
    float x = s.step(0.001f);
    CHECK(std::fabs((x - 100) / 0.001f - 1500) < 100);
}

TEST(drag_moves_the_page_one_to_one) {
    Pager p(6, Edge::RubberBand);
    p.grab();
    p.drag(-57);
    CHECK(p.position() == 57 && !p.settled());
    View2 v = p.visible();
    CHECK(v.left == 0 && v.offset == -57);
}

TEST(short_flick_is_enough_and_a_slow_small_drag_returns) {
    Pager p(6, Edge::RubberBand);
    swipe(p, -30, -600);
    run(p, 1);
    CHECK(p.page() == 1 && p.settled() && p.position() == 320);
    swipe(p, -90, 0);
    run(p, 1);
    CHECK(p.page() == 1);
    swipe(p, -200, 0);
    run(p, 1);
    CHECK(p.page() == 2);
    swipe(p, 40, 700);
    run(p, 1);
    CHECK(p.page() == 1);
}

TEST(flick_back_cancels_a_long_drag) {
    Pager p(6, Edge::RubberBand);
    swipe(p, -250, 800);  // finger reverses before lifting
    run(p, 1);
    CHECK(p.page() == 0);
}

TEST(catching_mid_flight_keeps_the_position_and_flicks_add_up) {
    Pager p(6, Edge::RubberBand);
    swipe(p, -60, -900);
    run(p, 0.06f);
    float at = p.position();
    CHECK(at > 60 && at < 320);
    p.grab();
    CHECK(p.position() == at);
    run(p, 0.1f);
    CHECK(p.position() == at);  // held still under the finger
    p.drag(-20);
    CHECK(p.position() == at + 20);
    p.release(-900);
    run(p, 1);
    CHECK(p.page() == 2);
}

TEST(rubber_band_resists_and_returns) {
    Pager p(3, Edge::RubberBand);
    p.grab();
    p.drag(200);
    CHECK(p.position() < 0 && p.position() > -110);
    float held = p.position();
    p.release(900);
    p.grab();
    CHECK(std::fabs(p.position() - held) < 1);  // no jump when caught past the end
    p.release(900);
    run(p, 1);
    CHECK(p.page() == 0 && p.position() == 0);
}

TEST(wrap_goes_round_both_ways) {
    Pager p(3, Edge::Wrap);
    swipe(p, 40, 900);
    CHECK(p.visible().left == 2);
    run(p, 1);
    CHECK(p.page() == 2 && p.position() == 640);
    swipe(p, -40, -900);
    run(p, 1);
    CHECK(p.page() == 0 && p.position() == 0);
}

TEST(jumping_to_a_page_animates_and_the_count_can_shrink) {
    Pager p(7, Edge::RubberBand);
    p.go(6);
    p.step(0.016f);
    CHECK(p.position() > 0 && p.position() < 1920);
    run(p, 1.5f);
    CHECK(p.page() == 6);
    p.setCount(6);
    run(p, 1);
    CHECK(p.page() == 5 && p.position() == 1600);
}

TEST(tween_eases_out_over_a_quarter_second) {
    Tween t;
    t.set(100);
    CHECK(t.value(0) == 100);
    t.to(200, 1000);
    CHECK(t.value(1000) == 100 && t.moving(1000));
    CHECK(t.value(1125) > 180);  // ease-out: most of the way at half time
    CHECK(t.value(1250) == 200 && !t.moving(1250));
    t.to(0, 2000);
    float mid = t.value(2100);
    t.to(300, 2100);  // retargeted from where it is
    CHECK(t.value(2100) - mid < 0.01f && mid - t.value(2100) < 0.01f);
}

TEST(one_euro_removes_jitter_and_keeps_up) {
    OneEuro f;
    float x = 0;
    for (int i = 0; i < 40; ++i) x = f.filter(100 + (i % 2 ? 2 : -2), i * 0.005f, 1);
    CHECK(std::fabs(x - 100) < 1.0f);
    for (int i = 40; i < 80; ++i) x = f.filter(100 + (i - 39) * 5.0f, i * 0.005f, 1);  // 1000 px/s
    CHECK(std::fabs(x - 300) < 12);
}

TEST(a_hair_off_a_page_still_flicks_to_the_next) {
    Pager p(4, Edge::RubberBand);
    p.go(1);
    run(p, 1);
    swipe(p, 0.5f, -400);
    run(p, 1);
    CHECK(p.page() == 2);
}

TEST(page_never_wraps_when_pulled_past_an_end) {
    Pager p(6, Edge::RubberBand);
    p.grab();
    p.drag(600);
    CHECK(p.page() == 0);
}
