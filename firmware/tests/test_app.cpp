#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

#include "app.h"
#include "test.h"
#include "ui.h"

using namespace deck;

namespace {

struct Fake : Output {
    std::vector<std::string> sent;
    int chimes = 0, tones = 0, hotTones = 0;
    std::vector<bool> flips;
    void send(const char* line) override { sent.push_back(line); }
    void chime() override { ++chimes; }
    void tone(bool hot) override { ++(hot ? hotTones : tones); }
    void flip(bool on) override { flips.push_back(on); }
    int count(const std::string& part) const {
        int n = 0;
        for (auto& s : sent)
            if (s.find(part) != std::string::npos) ++n;
        return n;
    }
};

struct Panel : Sink {
    uint16_t buf[kStripPixels];
    uint16_t px[kScreenW * kScreenH] = {};
    long sent = 0;
    bool outside = false;
    uint16_t* acquire() override { return buf; }
    void send(const Rect& r, const uint16_t* from) override {
        sent += long(r.w) * r.h;
        if (r.x < 0 || r.y < 0 || r.x + r.w > kScreenW || r.y + r.h > kScreenH ||
            size_t(r.w) * r.h > kStripPixels)
            outside = true;
        else
            for (int y = 0; y < r.h; ++y, from += r.w)
                memcpy(px + (r.y + y) * kScreenW + r.x, from, size_t(r.w) * sizeof *from);
    }
};

struct Rig {
    Fake out;
    App app{out, "0.4.0", "ili9341"};
    Ui ui{app};
    Panel panel;
    Compositor screen{panel, ui, kBarH};
    uint32_t now = 1000;
    Rig() { app.begin(now); }
    const Model& m() const { return app.model(); }
    void line(const std::string& s) {
        app.onLine(s.data(), s.size(), now);
        app.tick(now);
    }
    void stats() { line("{\"t\":\"stats\",\"cpu\":1,\"temp\":2,\"ram\":3,\"gpu\":4}"); }
    void frames(uint32_t ms) {
        for (uint32_t t = 0; t < ms; t += 10) {
            now += 10;
            app.tick(now);
            app.render(screen, now);
        }
    }
    void wait(uint32_t ms) {
        now += ms;
        app.tick(now);
    }
    void waitLinked(uint32_t ms) {  // time passes while the PC keeps talking
        for (uint32_t t = 0; t < ms; t += 1000) {
            now += 1000;
            stats();
        }
    }
    void finger(bool down, int x, int y, uint32_t ms) {
        for (uint32_t t = 0; t < ms; t += 5) {
            now += 5;
            app.touch(down, {int16_t(x), int16_t(y)}, down ? 1500 : 0, now);
            app.tick(now);
        }
    }
    void tap(int x, int y) {
        finger(true, x, y, 80);
        finger(false, x, y, 100);
    }
    void drag(int x0, int y0, int x1, int y1, uint32_t ms = 300) {
        finger(true, x0, y0, 40);
        for (uint32_t t = 5; t <= ms; t += 5)
            finger(true, x0 + (x1 - x0) * int(t) / int(ms), y0 + (y1 - y0) * int(t) / int(ms), 5);
        finger(true, x1, y1, 120);
        finger(false, x1, y1, 160);
    }
    void go(Page page) {
        tap(geo::tabX(int(page)) + 25, 220);
        frames(1200);
    }
    void alert(const std::string& id) {
        line("{\"t\":\"alert\",\"id\":\"" + id + "\",\"name\":\"N " + id + "\"}");
    }
    void open() {
        frames(600);
        tap(100, 205);
    }
    void sessions() {
        line("{\"t\":\"ai\",\"n\":3,\"s\":[[\"a1\",\"Home\",\"need\",9],[\"b2\",\"Chat\",\"work\",2],"
             "[\"c3\",\"Deck\",\"need\",1,\"ai\",true]]}");
    }
};

}  // namespace

namespace {
const char* kAsk =
    "{\"t\":\"ai\",\"n\":2,\"s\":[[\"a1\",\"Old\",\"need\",9,\"ai\",true],"
    "[\"b2\",\"New\",\"need\",1,\"ai\",false]]}";
}  // namespace

TEST(starts_on_home_and_says_hello) {
    Rig r;
    CHECK(r.out.count("hello") == 1 && r.app.page() == int(Page::Home));
    r.line("{\"t\":\"hi\",\"v\":1}");
    CHECK(r.out.count("\"panel\":\"ili9341\"") == 2);
}

TEST(unknown_until_the_pc_talks_and_again_after_it_stops) {
    Rig r;
    CHECK(!r.m().connected && r.m().stats.cpu == -1 && r.m().total == -1 && !r.m().timeKnown);
    r.stats();
    r.sessions();
    r.line("{\"t\":\"game\",\"s\":\"free\"}");
    CHECK(r.m().game == Game::Free && r.m().total == 3);
    r.wait(4999);
    CHECK(r.m().connected);
    r.wait(2);
    CHECK(!r.m().connected && r.m().stats.cpu == -1 && r.m().total == -1 && r.m().game == Game::Unknown);
    CHECK(!r.app.dark());
    r.wait(26000);
    CHECK(r.app.dark());
    r.stats();
    CHECK(!r.app.dark());
}

TEST(clock_counts_on_without_the_pc) {
    Rig r;
    r.line("{\"t\":\"time\",\"epoch\":1000000,\"off\":60}");
    CHECK(r.m().timeKnown && r.m().local == 1003600);
    for (int i = 0; i < 300; ++i) r.wait(1001);
    CHECK(r.m().local == 1003900);
}

TEST(a_tab_changes_page_and_a_swipe_moves_one) {
    Rig r;
    r.stats();
    r.frames(100);
    r.go(Page::Pc);
    CHECK(r.app.page() == int(Page::Pc));
    r.drag(60, 100, 280, 100);
    r.frames(1200);
    CHECK(r.app.page() == int(Page::Buttons));
    CHECK(!r.panel.outside);
}

TEST(a_still_screen_sends_nothing) {
    Rig r;
    r.stats();
    r.frames(2000);
    long before = r.panel.sent;
    r.frames(500);
    CHECK(r.panel.sent == before);
}

TEST(mute_keys_change_only_on_audio) {
    Rig r;
    r.line("{\"t\":\"audio\",\"mic\":false,\"all\":false}");
    r.frames(100);
    r.tap(121, 127);
    CHECK(r.out.count("\"btn\",\"k\":\"mic\"") == 1 && r.m().audio.mic == 0);
    r.line("{\"t\":\"did\",\"k\":\"mic\",\"ok\":true}");
    CHECK(r.m().flashing && r.m().answer == Answer::Sent && r.m().audio.mic == 0);
    r.line("{\"t\":\"audio\",\"mic\":true,\"all\":false}");
    CHECK(r.m().audio.mic == 1);
}

TEST(play_shows_pause_only_while_the_pc_plays) {
    Rig r;
    CHECK(!r.m().playing);
    r.line("{\"t\":\"media\",\"on\":true}");
    CHECK(r.m().playing);
    r.line("{\"t\":\"media\",\"on\":false}");
    CHECK(!r.m().playing);
    r.line("{\"t\":\"media\",\"on\":true}");
    r.line("{\"t\":\"hi\",\"v\":1}");
    CHECK(!r.m().playing);  // the PC says it again if so
    r.line("{\"t\":\"media\",\"on\":true}");
    r.wait(6000);
    CHECK(!r.m().playing);  // unknown without the PC
}

TEST(a_button_says_sent_only_when_the_pc_does) {
    Rig r;
    r.stats();
    r.frames(100);
    r.go(Page::Buttons);
    r.stats();
    Rect task = geo::keyRect(5);
    r.tap(task.x + 30, task.y + 40);
    CHECK(r.out.count("\"k\":\"task\"") == 1 && r.m().flashing && r.m().answer == Answer::Waiting);
    r.line("{\"t\":\"did\",\"k\":\"snip\",\"ok\":true}");  // another button's answer
    CHECK(r.m().answer == Answer::Waiting);
    r.line("{\"t\":\"did\",\"k\":\"task\",\"ok\":true}");
    CHECK(r.m().answer == Answer::Sent);
    r.waitLinked(1000);
    CHECK(!r.m().flashing);
    r.tap(task.x + 30, task.y + 40);
    r.wait(1500);
    CHECK(r.m().answer == Answer::Failed);
    r.wait(900);
    CHECK(!r.m().flashing);
}

TEST(monitors_off_is_a_plain_tap) {
    Rig r;
    r.stats();
    r.frames(100);
    r.go(Page::Buttons);
    r.stats();
    Rect key = geo::keyRect(7);
    r.tap(key.x + 30, key.y + 40);
    CHECK(r.out.count("\"k\":\"screens\"") == 1);
}

TEST(every_button_answers_all_over_and_no_other_does) {
    static const char* const keys[2][kPageKeys] = {
        {"mic", "all", "back", "play", "skip", "task", "snip", "screens"},
        {"hotkey", "mic", "all", "screens", "back", "play", "skip", "task"}};
    for (int n = 0; n < 2 * kPageKeys; ++n) {
        const bool home = n >= kPageKeys;
        const int i = n % kPageKeys;
        Rect b = home ? geo::homeRect(i) : geo::keyRect(i);
        for (int corner = 0; corner < 4; ++corner) {
            Rig r;
            r.stats();
            r.frames(100);
            if (!home) r.go(Page::Buttons);
            r.stats();
            r.tap(corner & 1 ? b.x + b.w - 3 : b.x + 2, corner & 2 ? b.y + b.h - 3 : b.y + 2);
            char wanted[24];
            snprintf(wanted, sizeof wanted, "\"k\":\"%s\"", keys[home][i]);
            CHECK(r.out.count("\"btn\"") == 1 && r.out.count(wanted) == 1);
        }
    }
}

TEST(volume_follows_the_finger_at_a_limited_rate) {
    Rig r;
    r.line("{\"t\":\"audio\",\"vol\":50}");
    r.frames(100);
    r.go(Page::Buttons);
    r.line("{\"t\":\"audio\",\"vol\":50}");
    r.drag(30, 150, 30, 73, 600);
    CHECK(r.m().volume == 83 && r.app.page() == int(Page::Buttons));
    int sent = r.out.count("\"vol\"");
    CHECK(sent >= 3 && sent <= 13);  // about one per 66 ms, and the last
    CHECK(r.out.count("\"v\":83,\"end\":true") == 1);
    r.line("{\"t\":\"audio\",\"vol\":20}");  // stale: still settling
    CHECK(r.m().volume == 83);
    r.wait(600);
    r.line("{\"t\":\"audio\",\"vol\":20}");
    CHECK(r.m().volume == 20);
}

TEST(a_sideways_move_on_the_volume_strip_is_a_swipe) {
    Rig r;
    r.line("{\"t\":\"audio\",\"vol\":50}");
    r.frames(100);
    r.go(Page::Buttons);
    r.line("{\"t\":\"audio\",\"vol\":50}");
    r.drag(30, 100, 270, 104);
    r.frames(1200);
    CHECK(r.app.page() == int(Page::Home) && r.m().volume == 50);
}

TEST(newest_question_comes_first) {
    Rig r;
    r.sessions();
    CHECK(r.app.newestNeed() == 2);
    AiList list = r.app.aiList();
    CHECK(list.count == 3 && list.items[0].row == 2 && list.items[0].card && list.items[1].row == 0);
    r.wait(120000);
    CHECK(r.app.minutes(2) == 3);
}

TEST(tapping_an_ai_opens_it_on_the_pc) {
    Rig r;
    r.sessions();
    r.frames(100);
    r.go(Page::Ai);
    r.sessions();
    r.tap(100, 40);
    CHECK(r.out.count("\"t\":\"open\",\"id\":\"c3\"") == 1);
    CHECK_STR(r.m().note.name, "Deck");
    CHECK_STR(r.m().note.line, "Opening on your PC");
    CHECK(r.out.tones == 0);
}

TEST(alert_chimes_once_guards_and_answers) {
    Rig r;
    r.alert("a1");
    r.alert("a1");
    CHECK(r.out.chimes == 1 && r.out.count("\"ack\"") == 2 && r.m().alerting);
    r.tap(100, 205);  // too soon to be meant
    CHECK(r.m().alerting && r.out.count("open") == 0);
    r.open();
    CHECK(!r.m().alerting && r.out.count("\"t\":\"open\",\"id\":\"a1\"") == 1);
    r.alert("a1");  // already answered: no second time
    CHECK(!r.m().alerting && r.out.chimes == 1);
    r.line("{\"t\":\"clear\",\"id\":\"a1\"}");
    r.alert("a1");
    CHECK(r.m().alerting && r.out.chimes == 2);
}

TEST(an_alert_takes_the_touch_in_progress) {
    Rig r;
    r.line("{\"t\":\"audio\",\"mic\":false}");
    r.frames(100);
    r.finger(true, 80, 205, 100);
    r.alert("a1");
    r.frames(600);
    r.finger(false, 80, 205, 100);
    CHECK(r.m().alerting && r.out.count("open") == 0 && r.out.count("btn") == 0);
}

TEST(nothing_under_a_closing_alert_answers) {
    Rig r;
    r.alert("a1");
    r.frames(600);
    r.line("{\"t\":\"clear\",\"id\":\"a1\"}");
    CHECK(r.m().alertShown > 0.9f);
    r.tap(121, 127);
    CHECK(r.out.count("btn") == 0);
}

TEST(a_note_goes_after_a_while_and_opens_its_page) {
    Rig r;
    r.line("{\"t\":\"note\",\"name\":\"Disk\",\"line\":\"Nearly full\",\"warn\":true,\"go\":\"more\"}");
    r.line("{\"t\":\"note\",\"name\":\"Image model\",\"line\":\"x\"}");  // does not cut the warning short
    CHECK_STR(r.m().note.name, "Disk");
    r.frames(400);
    r.tap(100, 20);
    r.frames(1200);
    CHECK(r.app.page() == int(Page::More) && !r.m().note.name[0]);
    r.line("{\"t\":\"note\",\"name\":\"Image model\",\"line\":\"x\"}");
    r.waitLinked(4000);
    CHECK(!r.m().note.name[0]);
}

TEST(lists_scroll_and_stop_at_the_end) {
    Rig r;
    std::string rows;
    for (int i = 0; i < kInfoRows; ++i)
        rows += std::string(i ? "," : "") + "[\"row\",\"v\",0]";
    r.line("{\"t\":\"info\",\"s\":[" + rows + "]}");
    r.frames(100);
    r.go(Page::More);
    r.line("{\"t\":\"info\",\"s\":[" + rows + "]}");
    int page = int(Page::More);
    CHECK(r.m().overflow[page] == kInfoRows * geo::kInfoH - kBodyH);
    r.drag(160, 190, 160, 10);
    r.drag(160, 190, 160, 10);
    r.drag(160, 190, 160, 10);
    CHECK(r.m().scroll[page] == r.m().overflow[page] && r.app.page() == page);
}

TEST(samples_history_every_two_seconds) {
    Rig r;
    r.line("{\"t\":\"stats\",\"cpu\":40,\"temp\":null,\"ram\":3,\"gpu\":4}");
    r.waitLinked(6000);
    CHECK(r.m().history[0][kHistory - 1] == 1 && r.m().history[0][0] == kNoSample);
}

TEST(later_answers_one_alert_and_the_next_waits_its_turn) {
    Rig r;
    r.alert("a1");
    r.alert("b2");
    CHECK(r.out.chimes == 2);
    r.frames(600);
    r.tap(260, 205);
    CHECK(r.out.count("\"t\":\"later\",\"id\":\"a1\"") == 1 && r.m().alerting);
    CHECK_STR(r.m().alert.id, "b2");
    r.tap(260, 205);  // guarded again
    CHECK(r.m().alerting);
}

TEST(a_row_that_stops_needing_closes_its_alert_memory) {
    Rig r;
    r.alert("a1");
    r.frames(600);
    r.tap(260, 205);
    r.line("{\"t\":\"ai\",\"n\":1,\"s\":[[\"a1\",\"Home\",\"work\"]]}");
    r.alert("a1");
    CHECK(r.m().alerting);
}

TEST(hi_forgets_what_the_pc_will_resend) {
    Rig r;
    r.sessions();
    r.line("{\"t\":\"audio\",\"mic\":true,\"all\":false}");
    r.alert("a1");
    r.line("{\"t\":\"hi\",\"v\":1}");
    CHECK(r.m().total == -1 && r.m().audio.mic == -1 && !r.m().alerting);
}

TEST(flip_calibration_and_led) {
    Rig r;
    r.line("{\"t\":\"flip\",\"on\":true}");
    CHECK(r.out.flips.size() == 1 && r.out.flips[0]);
    r.app.setCalibrating(true, 1, 2);
    r.line("{\"t\":\"note\",\"name\":\"n\"}");
    CHECK(r.app.calibrating() && !r.m().note.name[0]);
    r.app.setCalibrating(false);
    CHECK(!r.app.led(r.now).lit());
    r.alert("a1");
    r.now += kFlashPeriodMs - r.now % kFlashPeriodMs;
    CHECK(r.app.led(r.now).r == 255 && !r.app.led(r.now + kFlashOnMs).lit());
}

TEST(a_short_swipe_turns_the_page_and_a_move_back_cancels) {
    Rig r;
    r.stats();
    r.frames(100);
    r.drag(200, 100, 168, 104, 250);  // 32 px, slow
    r.frames(1200);
    CHECK(r.app.page() == int(Page::Buttons));
    r.stats();
    r.drag(100, 100, 124, 100, 250);  // 24 px: not enough
    r.frames(1200);
    CHECK(r.app.page() == int(Page::Buttons));
    r.stats();
    r.finger(true, 100, 100, 40);
    for (int x = 100; x <= 190; x += 3) r.finger(true, x, 100, 10);
    for (int x = 190; x >= 160; x -= 3) r.finger(true, x, 100, 10);
    r.finger(true, 160, 100, 120);
    r.finger(false, 160, 100, 160);
    r.frames(1200);
    CHECK(r.app.page() == int(Page::Buttons));
}

TEST(a_wandering_tap_still_presses_and_near_misses_snap) {
    Rig r;
    r.line("{\"t\":\"audio\",\"mic\":false}");
    r.frames(100);
    r.finger(true, 121, 127, 60);
    for (int x = 121; x <= 133; ++x) r.finger(true, x, 127, 10);
    r.finger(false, 133, 127, 160);
    CHECK(r.out.count("\"k\":\"mic\"") == 1 && r.app.page() == int(Page::Home));
    r.tap(82, 104);  // just off its corner
    CHECK(r.out.count("\"k\":\"mic\"") == 2);
}

// Presses on Monitors off that slide a little, then ones long enough to be a swipe or a drag.
TEST(a_press_that_slides_a_little_is_a_tap) {
    struct { int x0, y0, x1, y1; uint32_t ms; bool tap; } cases[] = {
        {280, 155, 264, 146, 100, true}, {282, 168, 266, 176, 80, true}, {280, 150, 280, 172, 100, true},
        {260, 150, 220, 150, 60, false}, {200, 150, 160, 150, 150, false}, {230, 170, 230, 125, 150, false},
    };
    for (const auto& c : cases) {
        Rig r;
        r.stats();
        r.frames(100);
        r.go(Page::Buttons);
        r.stats();
        int before = r.out.count("\"btn\"");
        r.drag(c.x0, c.y0, c.x1, c.y1, c.ms);
        r.waitLinked(800);
        CHECK(r.out.count("\"btn\"") == before + (c.tap ? 1 : 0));
        CHECK(!c.tap || r.app.page() == int(Page::Buttons));
    }
}

TEST(a_slid_press_on_a_list_opens_the_row_under_it_and_leaves_the_list_alone) {
    Rig r;
    r.line(kAsk);
    r.frames(100);
    r.go(Page::Ai);
    r.line(kAsk);
    r.drag(100, 150, 100, 130);
    CHECK(r.out.count("\"t\":\"open\",\"id\":\"a1\"") == 1 && r.m().scroll[int(Page::Ai)] == 0);
}

TEST(an_alert_that_arrives_under_a_sliding_finger_is_not_answered) {
    Rig r;
    r.stats();
    r.frames(100);
    r.go(Page::Buttons);
    r.stats();
    r.finger(true, 160, 200 - 20, 60);
    r.finger(true, 178, 180, 60);
    r.alert("a1");
    r.finger(true, 178, 180, 500);
    r.finger(false, 178, 180, 160);
    CHECK(r.out.count("\"open\"") == 0 && r.out.count("\"later\"") == 0 && r.out.count("\"btn\"") == 0);
}

TEST(the_bar_answers_on_touch_down_and_scrubs) {
    Rig r;
    r.stats();
    r.frames(100);
    r.finger(true, 270, 194, 40);
    CHECK(r.app.page() == int(Page::More));
    r.finger(true, 150, 194, 100);
    CHECK(r.app.page() == int(Page::Buttons));
    r.finger(false, 150, 194, 160);
    CHECK(r.app.page() == int(Page::Buttons));
}

TEST(touches_are_reported_only_while_asked) {
    Rig r;
    r.line("{\"t\":\"audio\",\"mic\":false}");
    r.frames(100);
    r.tap(121, 127);
    CHECK(r.out.count("\"t\":\"touch\"") == 0);
    r.line("{\"t\":\"trace\",\"on\":true}");
    r.tap(121, 127);
    r.finger(false, 0, 0, 100);
    CHECK(r.out.count("\"t\":\"touch\"") == 1);
    CHECK(r.out.count("\"x0\":121,\"y0\":127,\"x1\":121,\"y1\":127") == 1);
    CHECK(r.out.count("\"zmin\":1500,\"zmax\":1500") == 1);
    CHECK(r.out.count("\"gaps\":0,\"kind\":\"tap\",\"hit\":\"mic\"") == 1);
    r.drag(250, 100, 100, 100);
    r.finger(false, 0, 0, 100);
    CHECK(r.out.count("\"kind\":\"swipe\"") == 1);
    r.tap(20, 220);
    r.finger(false, 0, 0, 100);
    CHECK(r.out.count("\"kind\":\"bar\"") == 1);
}

TEST(a_rail_reading_at_lift_off_turns_nothing) {
    // a tap whose last point is a rail reading in the far corner
    for (uint32_t gap : {5u, 0u}) {
        Rig r;
        r.line("{\"t\":\"trace\",\"on\":true}");
        r.frames(100);
        r.finger(true, 77, 88, 90);
        r.finger(false, 0, 0, gap);
        r.finger(true, 319, 0, 5);
        r.finger(false, 0, 0, 160);
        CHECK(r.out.count("\"kind\":\"tap\",\"hit\":\"stat\"") == 1);
        CHECK(r.out.count("\"kind\":\"swipe\"") == 0);
    }
    CHECK(atRail({4095, 2000}) && atRail({2000, 3}) && !atRail({300, 3800}));
}

TEST(a_tap_of_25_ms_counts) {
    Rig r;
    r.line("{\"t\":\"audio\",\"mic\":false}");
    r.frames(100);
    for (int ms : {25, 10}) {
        r.finger(true, 121, 127, ms);
        r.finger(false, 121, 127, 160);
    }
    CHECK(r.out.count("\"k\":\"mic\"") == 2);
}

TEST(a_press_on_an_alert_that_ends_does_not_answer_the_next) {
    Rig r;
    r.alert("a1");
    r.alert("b2");
    r.frames(600);
    r.finger(true, 100, 205, 60);
    r.line("{\"t\":\"clear\",\"id\":\"a1\"}");
    r.finger(true, 100, 205, 600);
    r.finger(false, 100, 205, 160);
    CHECK(r.out.count("\"open\"") == 0 && r.m().alerting);
}

TEST(a_touch_from_just_before_an_alert_does_not_answer_it) {
    Rig r;
    r.frames(100);
    r.now += 3;
    r.alert("a1");
    uint32_t before = r.now - 2;
    r.app.touch(true, {100, 205}, 1500, before);
    r.finger(true, 100, 205, 60);
    r.finger(false, 100, 205, 160);
    CHECK(r.out.count("\"open\"") == 0 && r.m().alerting);
}

TEST(only_an_alert_lights_the_led) {
    Rig r;
    r.line("{\"t\":\"note\",\"name\":\"Backup\",\"icon\":\"backup\",\"go\":\"more\"}");
    CHECK(!r.app.led(r.now + 200).lit());
}

TEST(a_ready_row_without_a_page_says_it_was_seen_and_a_working_one_nothing) {
    Rig r;
    std::string rows = "{\"t\":\"ai\",\"n\":2,\"s\":[[\"a\",\"Chat\",\"done\"],[\"b\",\"Code\",\"work\"]]}";
    r.line(rows);
    r.frames(100);
    r.go(Page::Ai);
    r.line(rows);
    r.tap(100, 60);
    CHECK(!r.m().note.name[0]);
    r.tap(100, 20);
    CHECK_STR(r.m().note.line, "Marked as seen");
    CHECK(r.out.count("\"t\":\"open\",\"id\":\"a\"") == 1);
}

namespace {

// A straight drag that strays 6 px sideways over its first 10 px.
void stroke(Rig& r, int x0, int y0, int x1, int y1, int ms) {
    float dx = float(x1 - x0), dy = float(y1 - y0), length = std::hypot(dx, dy);
    r.finger(true, x0, y0, 30);
    for (int t = 5; t <= ms; t += 5) {
        float part = float(t) / ms, d = part * length;
        float off = d < 10 ? 6 * std::sin(3.14159265f * d / 10) : 0;
        r.finger(true, int(std::lround(x0 + dx * part - off * dy / length)),
                 int(std::lround(y0 + dy * part + off * dx / length)), 5);
    }
    r.finger(true, x1, y1, 10);
    r.finger(false, x1, y1, 160);
    r.frames(1500);
}

// Home with a full list of AIs on every page that scrolls.
void crowd(Rig& r) {
    r.line("{\"t\":\"ai\",\"n\":8,\"s\":[[\"a\",\"A\",\"work\",1],[\"b\",\"B\",\"work\",1],"
           "[\"c\",\"C\",\"work\",1],[\"d\",\"D\",\"work\",1],[\"e\",\"E\",\"work\",1],"
           "[\"f\",\"F\",\"work\",1],[\"g\",\"G\",\"work\",1],[\"h\",\"H\",\"work\",1]]}");
    r.frames(100);
}

}  // namespace

TEST(leaning_vertical_drags_turn_no_page) {
    const int drags[2][5] = {{280, 150, 276, 80, 280}, {250, 135, 268, 70, 250}};
    for (const auto& d : drags)
        for (Page page : {Page::Home, Page::Ai}) {
            Rig r;
            crowd(r);
            r.go(page);
            crowd(r);
            stroke(r, d[0], d[1], d[2], d[3], d[4]);
            CHECK(r.app.page() == int(page));
            if (page == Page::Ai) CHECK(r.m().scroll[int(page)] > 20);
        }
}

TEST(short_and_quick_swipes_turn_the_page) {
    // from, to, milliseconds: long and level, slanted, short, and a flick
    const int swipes[6][5] = {{230, 120, 50, 105, 160}, {230, 120, 60, 130, 90},
                              {170, 130, 240, 150, 95}, {240, 135, 170, 130, 50},
                              {140, 90, 290, 105, 140}, {260, 125, 220, 122, 60}};
    for (const auto& s : swipes) {
        Rig r;
        r.stats();
        r.frames(100);
        stroke(r, s[0], s[1], s[2], s[3], s[4]);
        CHECK(r.app.page() == int(Page::Home) + (s[2] < s[0] ? 1 : -1));
    }
}

TEST(a_slanted_drag_does_nothing) {
    for (int dx : {-70, 70}) {
        Rig r;
        r.line("{\"t\":\"audio\",\"mic\":false}");
        r.frames(100);
        stroke(r, 121, 127, 121 + dx, 57, 150);  // from the Mic button
        CHECK(r.app.page() == int(Page::Home) && r.out.count("\"k\":\"mic\"") == 0);
    }
}

TEST(a_volume_drag_turns_the_page_only_when_sideways) {
    Rig r;
    r.line("{\"t\":\"audio\",\"mic\":false,\"vol\":50}");
    r.frames(100);
    r.go(Page::Buttons);
    r.line("{\"t\":\"audio\",\"mic\":false,\"vol\":50}");
    stroke(r, 30, 150, 34, 76, 200);
    CHECK(r.app.page() == int(Page::Buttons));
    CHECK(r.out.count("\"v\":78,\"end\":true") == 1);
    stroke(r, 30, 100, 180, 104, 120);
    CHECK(r.app.page() == int(Page::Home));
}

namespace {

std::string infoRows(const char* levels) {
    std::string s = "{\"t\":\"info\",\"s\":[";
    const char* names[3] = {"C: free", "D: free", "E: free"};
    for (int i = 0; i < 3; ++i)
        s += std::string(i ? "," : "") + "[\"" + names[i] + "\",\"v\"," + levels[i] + ",\"disk\"]";
    return s + "]}";
}

// On the More page, with these three rows.
void onMore(Rig& r, const char* levels) {
    r.line(infoRows(levels));
    r.frames(100);
    r.go(Page::More);
    r.line(infoRows(levels));
}


}  // namespace

TEST(tapping_a_flagged_row_clears_it_and_moves_nothing) {
    Rig r;
    onMore(r, "001");
    CHECK(r.m().infoOrder[0] == 2 && !r.m().clearAll && r.app.flags() == 1);
    r.tap(160, 17);
    CHECK(r.out.count("{\"t\":\"clear\",\"p\":\"more\",\"k\":\"E: free\"}") == 1);
    CHECK(r.app.flags() == 0 && r.m().infoOrder[0] == 2 && r.m().infoCount == 3);
    r.tap(160, 17);  // a neutral row does nothing
    CHECK(r.out.count("\"clear\"") == 1);
    r.line(infoRows("101"));  // the PC decides again, in place
    CHECK(r.app.flags() == 2 && r.m().infoOrder[0] == 2 && !r.m().clearAll);
    r.go(Page::Home);
    CHECK(r.m().infoOrder[0] == 0 && r.m().infoOrder[1] == 2 && r.m().clearAll);
}

TEST(clear_all_clears_each_and_keeps_its_space_until_the_page_is_left) {
    Rig r;
    onMore(r, "111");
    CHECK(r.m().clearAll);
    r.tap(160, 17);
    CHECK(r.out.count("\"p\":\"more\"") == 3 && r.app.flags() == 0 && r.m().clearAll);
    r.tap(160, 17);
    CHECK(r.out.count("\"p\":\"more\"") == 3);
    r.go(Page::Home);
    CHECK(!r.m().clearAll);
}

TEST(opening_a_page_clears_nothing) {
    Rig r;
    r.line(infoRows("111"));
    r.line(kAsk);
    r.stats();
    r.frames(100);
    for (Page p : {Page::Ai, Page::Pc, Page::More}) r.go(p), r.stats();
    CHECK(r.out.count("\"clear\"") == 0 && r.app.newestNeed() == 1);
}

TEST(a_hot_tile_tapped_stays_quiet_until_it_cools_and_heats_again) {
    Rig r;
    auto cpu = [&](int v) { r.line("{\"t\":\"stats\",\"cpu\":" + std::to_string(v) + "}"); };
    cpu(99);
    r.frames(100);
    r.go(Page::Pc);
    cpu(99);
    CHECK(r.app.flagged(0));
    r.tap(40, 160);
    CHECK(!r.app.flagged(0) && r.out.count("\"clear\"") == 0);
    cpu(91), cpu(99);  // not yet 5 below
    CHECK(!r.app.flagged(0));
    cpu(89), cpu(99);
    CHECK(r.app.flagged(0));
}

TEST(one_that_needs_you_clears_from_its_card) {
    Rig r;
    r.line(kAsk);
    r.frames(100);
    r.go(Page::Ai);
    r.line(kAsk);
    r.tap(274, 24);  // Clear on the newest
    CHECK(r.out.count("{\"t\":\"clear\",\"p\":\"ai\",\"k\":\"b2\"}") == 1);
    CHECK(r.out.count("\"open\"") == 0 && r.app.newestNeed() == 0);
    AiList list = r.app.aiList();
    // the older one moves up at once and the cleared one is a small row below
    CHECK(list.items[0].row == 0 && list.items[0].card);
    CHECK(list.items[1].row == 1 && !list.items[1].card && list.items[1].h == geo::kRowH);
    r.wait(400);
    r.tap(100, 40);  // the rest of the older card opens it and clears it
    CHECK(r.out.count("\"t\":\"open\",\"id\":\"a1\"") == 1 && r.app.newestNeed() == -1);
    r.line(kAsk);
    CHECK(r.app.newestNeed() == 1);
    r.line("{\"t\":\"ai\",\"n\":1,\"s\":[[\"b2\",\"New\",\"need\",1,\"ai\",false,1]]}");
    CHECK(r.app.newestNeed() == -1 && r.m().rows[0].cleared);
}

TEST(every_project_is_listed_and_opens_with_a_tap) {
    Rig r;
    const std::string rows =
        "{\"t\":\"ai\",\"n\":6,\"s\":[[\"i1\",\"One\",\"idle\"],[\"w1\",\"Two\",\"work\"],"
        "[\"t1\",\"Three\",\"wait\"],[\"i2\",\"Four\",\"idle\"],[\"i3\",\"Five\",\"idle\"],[\"d1\",\"Six\",\"done\"]]";
    r.line(rows + "}");
    r.frames(100);
    r.go(Page::Ai);
    r.line(rows + "}");
    AiList list = r.app.aiList();
    CHECK(list.count == 6 && list.height == 3 * geo::kRowH + 2 * geo::kQuietH);
    CHECK(list.items[0].row == 2 && list.items[1].row == 5 && list.items[2].row == 1);
    CHECK(list.items[3].quiet && list.items[4].x == 160 && list.items[5].x == 0);
    CHECK(r.app.newestNeed() == -1 && !r.m().alerting);  // waiting is not an alarm
    const int y = 3 * geo::kRowH + geo::kQuietH / 2;
    r.tap(60, y);
    CHECK(r.out.count("\"t\":\"open\",\"id\":\"i1\"") == 1);
    r.wait(400);
    r.tap(260, y);
    CHECK(r.out.count("\"t\":\"open\",\"id\":\"i2\"") == 1);
    r.line(rows + ",\"lost\":\"Port 8765 is taken\"}");  // the strip moves all down
    CHECK(r.app.aiList().items[0].y == geo::kLostH);
    CHECK(r.app.aiList().height == list.height + geo::kLostH);
}

TEST(a_restarted_pc_app_leaves_no_old_state) {
    Rig r;
    r.line("{\"t\":\"game\",\"s\":\"busy\"}");
    r.frames(100);
    r.line("{\"t\":\"hi\"}");
    CHECK(r.m().game == Game::Unknown && !r.m().panel);
}

TEST(a_bounce_after_clearing_does_not_reach_the_next_card) {
    Rig r;
    r.line(kAsk);
    r.frames(100);
    r.go(Page::Ai);
    r.line(kAsk);
    r.tap(274, 24);
    r.tap(274, 24);
    CHECK(r.out.count("\"t\":\"clear\"") == 1 && r.app.newestNeed() == 0);
    r.wait(400);
    r.tap(274, 24);
    CHECK(r.out.count("\"t\":\"clear\"") == 2 && r.app.newestNeed() == -1);
}

TEST(later_on_an_alert_clears_its_row) {
    Rig r;
    r.line(kAsk);
    r.line("{\"t\":\"alert\",\"id\":\"b2\",\"name\":\"New\"}");
    r.frames(600);
    r.tap(260, 205);
    CHECK(r.out.count("\"t\":\"later\",\"id\":\"b2\"") == 1 && r.m().rows[1].cleared);
}

TEST(clearing_is_named_in_the_trace) {
    Rig r;
    r.line("{\"t\":\"trace\",\"on\":true}");
    onMore(r, "111");
    r.tap(160, 52);
    r.finger(false, 0, 0, 100);
    r.tap(160, 17);
    r.finger(false, 0, 0, 100);
    CHECK(r.out.count("\"hit\":\"clear\"") == 1 && r.out.count("\"hit\":\"clearall\"") == 1);
}

namespace {
const char* kBusy =
    "{\"t\":\"game\",\"s\":\"busy\",\"why\":\"Shops is using your graphics card\",\"use\":[240,90,null,4],"
    "\"tuned\":true}";
void openPanel(Rig& r) {
    r.line(kBusy);
    r.frames(600);  // the last one has closed
    r.tap(300, 220);
    r.line(kBusy);
    r.frames(500);
}
}  // namespace

TEST(the_gaming_bar_opens_its_panel_and_more_stays_reachable) {
    Rig r;
    openPanel(r);
    CHECK(r.m().panel && r.m().panelShown == 1 && r.app.page() == int(Page::Home));
    CHECK(r.m().why.use[0] == 240 && r.m().why.use[2] == -1 && r.m().why.tuned);
    r.tap(120, 220);  // a tab and a key lie under this
    CHECK(r.app.page() == int(Page::Home) && r.out.count("\"btn\"") == 0);
    CHECK(r.out.count("{\"t\":\"fit\",\"v\":\"fine\"}") == 1);
    r.tap(300, 20);
    r.frames(500);
    CHECK(!r.m().panel);
    r.tap(272, 220);
    CHECK(!r.m().panel && r.app.page() == int(Page::More));
}

TEST(a_verdict_is_answered_and_can_be_undone) {
    Rig r;
    openPanel(r);
    r.tap(240, 210);
    CHECK(r.out.count("\"v\":\"lag\"") == 1 && !r.m().judged);
    r.line("{\"t\":\"fit\",\"line\":\"Stricter now\",\"undo\":true}");
    CHECK(r.m().judged && !strcmp(r.m().verdict, "Stricter now"));
    r.tap(230, 20);  // Reset is gone once a verdict is in
    CHECK(r.out.count("\"v\":\"reset\"") == 0);
    r.tap(80, 210);
    CHECK(r.out.count("\"v\":\"undo\"") == 1);
    r.line("{\"t\":\"fit\",\"line\":\"Back as it was\"}");
    r.tap(80, 210);  // nothing left to undo
    CHECK(r.out.count("\"v\":\"undo\"") == 1);
    r.tap(240, 210);
    CHECK(!r.m().panel);
}

TEST(the_gaming_panel_leaves_by_a_pull_by_time_and_for_an_alert) {
    Rig r;
    openPanel(r);
    r.drag(100, 60, 104, 130);
    CHECK(!r.m().panel && r.app.page() == int(Page::Home));
    openPanel(r);
    r.drag(250, 110, 60, 110);  // sideways: no page turns under it
    r.frames(500);
    CHECK(r.m().panel && r.app.page() == int(Page::Home));
    r.waitLinked(46000);
    CHECK(!r.m().panel);
    openPanel(r);
    r.alert("a1");
    CHECK(!r.m().panel && r.m().alerting);
    r.line("{\"t\":\"clear\",\"id\":\"a1\"}");
    r.frames(800);
    openPanel(r);
    r.wait(6000);  // the PC is gone
    CHECK(!r.m().panel);
}

TEST(a_bounce_on_the_gaming_bar_judges_nothing) {
    Rig r;
    r.line(kBusy);
    r.frames(100);
    for (int i = 0; i < 3; ++i) {
        r.finger(true, 300, 220, 25);
        r.finger(false, 300, 220, 60);
    }
    CHECK(r.m().panel && r.out.count("fit") == 0);
}

TEST(a_press_stays_with_its_project_when_the_list_changes) {
    const char* before = "{\"t\":\"ai\",\"n\":2,\"s\":[[\"a\",\"A\",\"done\",1],[\"b\",\"B\",\"done\",1]]}";
    const char* swapped = "{\"t\":\"ai\",\"n\":2,\"s\":[[\"b\",\"B\",\"done\",1],[\"a\",\"A\",\"done\",1]]}";
    // the same places, but A is now the second in the message: C went away above the fold
    const char* moved = "{\"t\":\"ai\",\"n\":2,\"s\":[[\"b\",\"B\",\"work\",1],[\"a\",\"A\",\"done\",1]]}";
    for (const char* after : {swapped, moved}) {
        Rig r;
        r.line(before);
        r.frames(100);
        r.go(Page::Ai);
        r.line(before);
        r.finger(true, 150, 20, 60);
        r.line(after);
        r.finger(false, 150, 20, 160);
        CHECK(r.out.count("\"id\":\"b\"") == 0);
        CHECK(r.out.count("\"id\":\"a\"") == (after == moved ? 1 : 0));
    }
}

TEST(a_finger_on_an_alert_that_ends_does_not_answer_the_next) {
    Rig r;
    r.alert("a1");
    r.alert("b2");
    r.frames(600);
    r.finger(true, 100, 205, 60);
    r.line("{\"t\":\"clear\",\"id\":\"a1\"}");
    r.finger(false, 100, 205, 160);
    CHECK(r.out.count("\"t\":\"open\"") == 0 && r.m().alerting);
}

TEST(a_touch_stamped_before_an_alert_does_not_answer_it) {
    Rig r;
    r.stats();
    r.frames(600);
    r.alert("a1");
    for (uint32_t t : {r.now - 10, r.now - 5, r.now}) r.app.touch(true, {100, 205}, 1500, t);
    r.finger(false, 100, 205, 160);
    CHECK(r.out.count("\"t\":\"open\"") == 0);
}

TEST(answering_an_alert_leaves_the_list_within_its_length) {
    Rig r;
    const char* rows = "{\"t\":\"ai\",\"n\":5,\"s\":[[\"a1\",\"A\",\"need\",1,\"Q\"],[\"b\",\"B\",\"work\",1],"
                       "[\"c\",\"C\",\"work\",1],[\"d\",\"D\",\"work\",1],[\"e\",\"E\",\"work\",1]]}";
    r.line(rows);
    r.frames(100);
    r.go(Page::Ai);
    r.line(rows);
    r.drag(150, 180, 150, 60);
    CHECK(r.m().scroll[int(Page::Ai)] > 40);
    r.alert("a1");
    r.open();
    CHECK(r.m().scroll[int(Page::Ai)] == r.m().overflow[int(Page::Ai)]);
    CHECK(r.m().overflow[int(Page::Ai)] == 5 * geo::kRowH - kBodyH);
}

TEST(a_list_that_shrinks_under_a_scrolling_finger_stays_in_reach) {
    Rig r;
    crowd(r);
    r.go(Page::Ai);
    crowd(r);
    r.drag(150, 180, 150, 40);
    crowd(r);
    CHECK(r.m().scroll[int(Page::Ai)] > 40);
    r.finger(true, 150, 100, 60);
    for (int y = 100; y >= 82; y -= 3) r.finger(true, 150, y, 10);
    r.line("{\"t\":\"ai\",\"n\":1,\"s\":[[\"a\",\"A\",\"work\",1]]}");
    r.finger(false, 150, 82, 160);
    CHECK(r.m().scroll[int(Page::Ai)] == 0);
}

TEST(what_is_scrolled_away_does_not_answer) {
    Rig r;
    std::string rows = "{\"t\":\"info\",\"s\":[[\"A\",\"x\",1],[\"B\",\"x\",1],[\"C\",\"x\",0],[\"D\",\"x\",0],"
                       "[\"E\",\"x\",0],[\"F\",\"x\",0],[\"G\",\"x\",0]]}";
    r.line(rows);
    r.frames(100);
    r.go(Page::More);
    r.tap(160, 50);  // A, which stays where it is
    CHECK(r.out.count("\"k\":\"A\"") == 1);
    r.drag(150, 150, 150, 94);
    int scrolled = r.m().scroll[int(Page::More)];  // "Clear all" is just out of sight, B is not at the top
    CHECK(scrolled >= geo::kClearAllH && scrolled < 2 * geo::kClearAllH - 15);
    r.tap(160, 2);
    CHECK(r.out.count("\"k\":\"B\"") == 0);
}

TEST(a_finger_down_when_the_screen_goes_dark_is_let_go) {
    Rig r;
    r.stats();
    r.frames(100);
    r.go(Page::Buttons);
    r.finger(true, 250, 100, 30);
    for (int x = 250; x >= 150; x -= 5) r.finger(true, x, 100, 5);
    r.wait(31000);
    CHECK(r.app.dark());
    r.finger(false, 150, 100, 100);
    r.stats();
    r.frames(1500);
    CHECK(r.m().position == float(int(Page::Buttons)));
}

TEST(a_page_caught_past_the_first_still_turns_forward) {
    Rig r;
    r.stats();
    r.frames(100);
    r.go(Page::Ai);
    r.stats();
    r.finger(true, 10, 40, 30);
    for (int x = 10; x <= 310; x += 15) {
        r.finger(true, x, 40, 5);
        r.app.render(r.screen, r.now);
    }
    r.finger(false, 310, 40, 160);
    r.stats();
    r.drag(220, 40, 120, 40, 80);
    r.frames(1500);
    CHECK(r.app.page() == int(Page::Home));
}

TEST(a_row_of_more_is_cleared_first_and_then_opens_its_page) {
    Rig r;
    r.line("{\"t\":\"info\",\"s\":[[\"PC on for\",\"2 h\",0,\"clock\"],[\"D: free\",\"8 GB\",1,\"disk\",true]]}");
    r.go(Page::More);
    r.tap(100, geo::kInfoH / 2);  // the flagged one is first
    CHECK(r.out.count("\"t\":\"clear\"") == 1 && r.out.count("\"t\":\"page\"") == 0);
    r.frames(400);
    r.tap(100, geo::kInfoH / 2);
    CHECK(r.out.count("{\"t\":\"page\",\"k\":\"D: free\"}") == 1);
    CHECK(!std::strcmp(r.m().note.name, "D: free"));
    r.frames(4000);
    r.tap(100, geo::kInfoH * 3 / 2);  // nothing is behind this one
    CHECK(r.out.count("\"t\":\"page\"") == 1);
}

TEST(the_song_is_shown_until_the_pc_says_otherwise) {
    Rig r;
    r.line("{\"t\":\"media\",\"on\":true,\"title\":\"Song\",\"artist\":\"Someone\"}");
    CHECK(r.m().playing && !std::strcmp(r.m().song, "Song") && !std::strcmp(r.m().artist, "Someone"));
    r.line("{\"t\":\"media\",\"on\":false}");
    CHECK(!r.m().song[0] && !r.m().playing);
}

TEST(nothing_to_press_is_smaller_than_a_finger_needs) {
    for (int i = 0; i < kPageKeys; ++i) {
        const Rect a = geo::keyRect(i);
        CHECK(a.w >= 40 && a.h >= 40 && a.x + a.w <= kScreenW && a.y + a.h <= kBodyH - 4);
        for (int j = 0; j < i; ++j) {
            const Rect b = geo::keyRect(j);
            CHECK(a.x >= b.x + b.w || b.x >= a.x + a.w || a.y >= b.y + b.h || b.y >= a.y + a.h);
        }
    }
    for (int i = 0; i < kPageKeys; ++i) CHECK(geo::homeRect(i).w >= 40 && geo::homeRect(i).h >= 40);
    for (const Rect& r : {geo::kVolume, geo::kAlertGo, geo::kAlertLater, geo::kPanelLeft, geo::kPanelRight})
        CHECK(r.w >= 40 && r.h >= 40);
    CHECK(geo::kInfoH >= 40 && geo::kRowH >= 40 && geo::kQuietH >= 40 && geo::kClearAllH >= 40);
}

TEST(what_came_in_pixels_ends_clear) {
    // every way there must end in the picture that a fresh drawing gives
    Rig r;
    r.stats();
    r.frames(1500);
    auto whole = [&] {
        std::vector<uint16_t> seen(r.panel.px, r.panel.px + kScreenW * kScreenH);
        r.screen.invalidateAll();
        r.app.render(r.screen, r.now);
        return !memcmp(seen.data(), r.panel.px, sizeof r.panel.px);
    };
    CHECK(whole());
    r.go(Page::Buttons);
    CHECK(whole());
    r.drag(280, 100, 60, 100), r.frames(1000);
    CHECK(whole());
    r.alert("a1"), r.frames(150);
    CHECK(r.m().alertShown < 1);
    r.frames(400);
    CHECK(whole());
    r.tap(240, 205), r.frames(400);
    CHECK(whole() && r.m().alertShown == 0);
}

TEST(a_notice_keeps_its_title_until_it_is_gone) {
    Rig r;
    r.stats();
    r.frames(1000);
    r.line(R"({"t":"note","name":"Nice title here","line":"x"})");
    r.frames(600);
    std::vector<uint16_t> title;
    for (int y = 6; y < 20; ++y)
        for (int x = 50; x < 90; ++x) title.push_back(r.panel.px[y * kScreenW + x]);
    r.tap(200, 25);
    bool leaving = false;
    for (int i = 0; i < 6; ++i) {
        r.frames(10);
        if (r.m().noteShown < 0.25f || r.m().noteShown >= 1) continue;
        leaving = true;  // the wipe has not reached the title yet
        size_t n = 0;
        bool same = true;
        for (int y = 6; y < 20; ++y)
            for (int x = 50; x < 90; ++x) same &= title[n++] == r.panel.px[y * kScreenW + x];
        CHECK(same);
    }
    CHECK(leaving);
}

TEST(may_need_you_and_not_sure_are_told_apart_and_put_down_with_a_tap) {
    Rig r;
    r.line("{\"t\":\"ai\",\"n\":3,\"s\":[[\"a\",\"Sure\",\"work\",2],[\"b\",\"Silent\",\"odd\",130],"
           "[\"c\",\"Asks\",\"maybe\",1]]}");
    CHECK(r.m().rows[1].state == State::Odd && r.m().rows[2].state == State::Maybe);
    AiList list = r.app.aiList();
    CHECK(list.items[0].row == 2 && list.items[1].row == 0 && list.items[2].row == 1);
    CHECK(!list.items[0].card && !r.m().alerting && r.app.newestNeed() < 0);
    r.go(Page::Ai);
    r.tap(100, geo::kRowH / 2);
    CHECK(r.out.count("{\"t\":\"open\",\"id\":\"c\"}") == 1);
    CHECK(!std::strcmp(r.m().note.line, "Marked as seen"));
}
