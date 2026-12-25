// Draws the real UI into a 320x240 image per scenario and writes PPM files.
#include <cstdio>
#include <string>

#include "input.h"
#include "ui.h"

using namespace deck;

namespace {

struct Frame : Sink {
    uint16_t px[kScreenW * kScreenH] = {};
    uint16_t buf[kStripPixels];
    uint16_t* acquire() override { return buf; }
    void send(const Rect& a, const uint16_t* p) override {
        for (int y = 0; y < a.h; ++y)
            for (int x = 0; x < a.w; ++x) px[(a.y + y) * kScreenW + a.x + x] = *p++;
    }
    void save(const std::string& path) const {
        FILE* f = std::fopen(path.c_str(), "wb");
        if (!f) return;
        std::fprintf(f, "P6\n%d %d\n255\n", kScreenW, kScreenH);
        for (uint16_t c : px) {
            int r = c >> 11, g = (c >> 5) & 63, b = c & 31;
            unsigned char rgb[3] = {static_cast<unsigned char>(r << 3 | r >> 2),
                                    static_cast<unsigned char>(g << 2 | g >> 4),
                                    static_cast<unsigned char>(b << 3 | b >> 2)};
            std::fwrite(rgb, 1, 3, f);
        }
        std::fclose(f);
    }
};

struct Silent : Output {
    void send(const char*) override {}
    void chime() override {}
    void tone(bool) override {}
    void flip(bool) override {}
};

struct Shot {
    Silent out;
    App app{out, "0.4.0", "ili9341"};
    Ui ui{app};
    Frame frame;
    Compositor screen{frame, ui, kBarH};
    uint32_t now = 1000;
    std::string dir;

    explicit Shot(const std::string& d) : dir(d) { app.begin(now); }
    void line(const std::string& s) {
        app.onLine(s.data(), s.size(), now);
        app.tick(now);
    }
    // Time passes; the PC keeps talking, so nothing goes unknown.
    void run(uint32_t ms) {
        for (uint32_t t = 0; t < ms; t += 10) {
            now += 10;
            if (app.model().connected && now % 1000 == 0) line("{\"t\":\"up\"}"), line(keep);
            app.tick(now);
            app.render(screen, now);
        }
    }
    std::string keep = "{\"t\":\"game\",\"s\":\"free\"}";
    void finger(bool down, int x, int y, uint32_t ms) {
        for (uint32_t t = 0; t < ms; t += 5) {
            now += 5;
            app.touch(down, {int16_t(x), int16_t(y)}, down ? 1500 : 0, now);
            app.tick(now);
            app.render(screen, now);
        }
    }
    void tap(int x, int y) {
        finger(true, x, y, 60);
        finger(false, x, y, 100);
    }
    void go(Page page) {
        tap(geo::tabX(int(page)) + geo::kTabW / 2, 220);
        run(1200);
    }
    void save(const char* name) {
        app.tick(now);
        app.render(screen, now);
        frame.save(dir + "/" + name + ".ppm");
    }

    void stats(const char* v = "\"cpu\":23,\"temp\":61,\"ram\":58,\"gpu\":41") {
        line(std::string("{\"t\":\"stats\",") + v + "}");
    }
    void usual() {
        line("{\"t\":\"time\",\"epoch\":1798130520,\"off\":-300}");
        line(keep);
        stats();
        line("{\"t\":\"audio\",\"mic\":false,\"all\":false,\"vol\":62}");
    }
    void ai(const char* rows, int n = 5) {
        line("{\"t\":\"ai\",\"n\":" + std::to_string(n) + ",\"s\":[" + rows + "]}");
    }
    void info() {
        line("{\"t\":\"info\",\"s\":[[\"GPU memory\",\"9.2 of 24 GB\",0,\"gpu\"],"
             "[\"GPU temperature\",\"61\u00b0\",0,\"temp\"],[\"Models loaded\",\"2\",0,\"model\"],"
             "[\"C: free\",\"212 GB of 931 GB\",0,\"disk\",true],[\"D: free\",\"1.4 TB of 1.8 TB\",0,\"disk\",true],"
             "[\"PC on for\",\"3 days\",0,\"clock\"]]}");
    }
};

const char* const kCalm =
    "[\"b\",\"Local model\",\"work\",12,\"model\"],[\"c\",\"Coding agent\",\"work\",3,\"ai\",true],"
    "[\"d\",\"Image model\",\"done\",40,\"film\"],[\"e\",\"Overnight job\",\"idle\",300]";
const char* const kNeed =
    "[\"a1\",\"Coding agent\",\"need\",4,\"ai\",true],"
    "[\"b\",\"Local model\",\"work\",12,\"model\"],[\"c\",\"Research agent\",\"need\",22],"
    "[\"d\",\"Image model\",\"done\",40,\"film\"],[\"f\",\"Overnight job\",\"fail\",7],"
    "[\"e\",\"Translator\",\"idle\",300],[\"g\",\"Notes writer\",\"work\",90]";
}  // namespace

int main(int argc, char** argv) {
    std::string dir = argc > 1 ? argv[1] : ".";
    const std::string alert =
        "{\"t\":\"alert\",\"id\":\"a1\",\"name\":\"Coding agent\",\"opens\":true}";
    {
        Shot s(dir);
        s.usual(), s.ai(kCalm, 4), s.info(), s.run(1500), s.save("home");
        s.go(Page::Ai), s.save("ai_calm");
        s.go(Page::Buttons), s.save("buttons");
        s.go(Page::Pc), s.run(20000), s.stats("\"cpu\":71,\"temp\":66,\"ram\":60,\"gpu\":90"),
            s.run(20000), s.stats("\"cpu\":35,\"temp\":58,\"ram\":61,\"gpu\":20"), s.run(20000),
            s.save("pc");
        s.go(Page::More), s.save("more");
    }
    {
        Shot s(dir);
        s.usual(), s.run(500), s.go(Page::More);
        s.line("{\"t\":\"info\",\"s\":[[\"WWWWWWWWWWWWWWWWWW\",\"MMMMMMMMMMMMMMMMMMMM\",0,\"disk\"]]}");
        s.run(200), s.save("more_widest");
    }
    {
        Shot s(dir);
        s.usual(), s.ai(kNeed, 7), s.run(1500), s.save("home_need");
        s.go(Page::Ai), s.save("ai_need");
        s.tap(100, 40), s.run(400), s.save("ai_opening");
    }
    {
        Shot s(dir);
        s.usual(), s.ai(kNeed, 7), s.info();
        s.stats("\"cpu\":100,\"temp\":105,\"ram\":100,\"gpu\":100");
        s.line("{\"t\":\"audio\",\"mic\":true,\"all\":true,\"vol\":40}");
        s.keep = "{\"t\":\"game\",\"s\":\"busy\"}", s.line(s.keep);
        s.run(1500), s.save("home_hot_muted");
        s.line("{\"t\":\"media\",\"on\":true,\"title\":\"A long song title that does not fit in the line\","
               "\"artist\":\"An artist with friends\"}");
        s.go(Page::Home), s.save("home_playing");
        s.go(Page::Buttons), s.save("buttons_muted");
        s.go(Page::Pc), s.save("pc_hot");
    }
    {
        Shot s(dir);
        s.usual();
        s.ai("[\"a\",\"Coding agent\",\"maybe\",4],[\"b\",\"Overnight job\",\"odd\",190,\"clock\"],"
             "[\"c\",\"Research agent\",\"wait\",2],[\"d\",\"A rather long name here\",\"maybe\",75]", 4);
        s.line("{\"t\":\"media\",\"on\":true,\"title\":\"Song title\",\"artist\":\"Artist\"}");
        s.run(1500), s.save("home_unsure");
        s.go(Page::Ai), s.save("ai_unsure");
        s.go(Page::Buttons), s.save("buttons_song");
        s.ai("[\"b\",\"Overnight job\",\"odd\",190,\"clock\"]", 1);
        s.go(Page::Home), s.save("home_not_sure");
        s.info(), s.run(100), s.go(Page::More), s.tap(100, 140), s.run(400), s.save("more_opening");
    }
    {
        Shot s(dir);
        s.usual(), s.run(500);
        s.now += 6000;  // the PC goes quiet
        s.save("home_no_pc");
        s.go(Page::Ai), s.save("ai_no_pc");
        s.go(Page::Buttons), s.save("buttons_no_pc");
        s.go(Page::Pc), s.save("pc_no_pc");
    }
    {
        Shot s(dir);
        s.usual(), s.ai(kNeed, 7), s.line(alert), s.run(130), s.save("alert_opening");
        s.run(700), s.save("alert");
    }
    {
        Shot s(dir);
        s.line("{\"t\":\"alert\",\"id\":\"a1\",\"name\":\"WWWWWWWWWWWWWWWWWWWWWWWW\"}");
        s.run(700), s.save("alert_widest");
    }
    {
        Shot s(dir);
        s.usual(), s.ai(kCalm, 4), s.run(1000);
        s.line("{\"t\":\"note\",\"name\":\"Disk nearly full\",\"line\":\"C: has 8 GB left\","
               "\"icon\":\"disk\",\"go\":\"more\",\"warn\":true}");
        s.run(400), s.save("note_warn");
    }
    {
        Shot s(dir);
        s.usual(), s.ai(kNeed, 7), s.run(1000);
        s.finger(true, 280, 100, 40);
        for (int x = 280; x >= 120; x -= 8) s.finger(true, x, 100, 10);
        s.finger(true, 120, 100, 60), s.save("swiping");
    }
    {
        Shot s(dir);
        s.usual(), s.run(500), s.go(Page::Buttons);
        Rect r = geo::keyRect(5);
        s.tap(r.x + 30, r.y + 30), s.line("{\"t\":\"did\",\"k\":\"task\",\"ok\":true}");
        s.run(100), s.save("sent");
        s.run(1500), s.tap(r.x + 30, r.y + 30), s.line("{\"t\":\"did\",\"k\":\"task\",\"ok\":false}");
        s.run(100), s.save("failed");
    }
    for (const char* levels : {"000", "100", "111"}) {
        Shot s(dir);
        std::string rows = "{\"t\":\"info\",\"s\":[[\"C: free\",\"8 GB of 465 GB\"," + std::string(1, levels[0]) +
                           ",\"disk\"],[\"D: free\",\"40 GB of 931 GB\"," + std::string(1, levels[1]) +
                           ",\"disk\"],[\"E: free\",\"3 GB of 120 GB\"," + std::string(1, levels[2]) +
                           ",\"disk\"]]}";
        std::string n = std::to_string((levels[0] - '0') + (levels[1] - '0') + (levels[2] - '0'));
        s.usual(), s.line(rows), s.run(500), s.go(Page::More), s.line(rows), s.run(100);
        s.save(("more_" + n + "_flags").c_str());
        s.tap(160, 17), s.run(300), s.save(("more_" + n + "_cleared").c_str());
    }
    {
        const char* const all =
            "[\"b\",\"Coding agent\",\"work\",12,\"app\"],[\"c\",\"Report writer\",\"wait\",3,\"server\"],"
            "[\"d\",\"Local model\",\"done\",40,\"model\"],[\"e\",\"Night batch\",\"work\",1,\"clock\"],"
            "[\"f\",\"Vision model\",\"idle\"],[\"g\",\"Transcriber\",\"idle\"],"
            "[\"h\",\"Translator\",\"idle\"],[\"i\",\"Test runner\",\"idle\"],"
            "[\"j\",\"Second model\",\"idle\"],[\"k\",\"Notes helper\",\"idle\"],"
            "[\"l\",\"A rather long name here\",\"idle\"],[\"m\",\"Search helper\",\"idle\"]";
        Shot s(dir);
        s.usual(), s.ai(all, 12), s.run(1500), s.save("home_all");
        s.go(Page::Ai), s.save("ai_all");
        for (int y = 170; y >= 30; y -= 7) s.finger(true, 150, y, 10);
        s.finger(false, 0, 0, 200), s.run(800), s.save("ai_all_below");
        s.line("{\"t\":\"ai\",\"n\":1,\"lost\":\"Port 8765 is taken, so no AI can report.\","
               "\"s\":[[\"b\",\"Coding agent\",\"idle\"]]}");
        s.run(300), s.save("ai_lost");
        s.go(Page::Home), s.save("home_lost");
    }
    {
        Shot s(dir);
        s.usual(), s.ai("", 0), s.run(500), s.go(Page::Ai), s.save("ai_none");
    }
    {
        Shot s(dir);
        s.usual(), s.ai(kNeed, 7), s.run(500), s.go(Page::Ai), s.save("ai_before_clear");
        s.tap(274, 24), s.run(300), s.save("ai_after_clear");
        s.run(200), s.tap(274, 24), s.run(300), s.save("ai_both_cleared");
        for (int y = 170; y >= 30; y -= 7) s.finger(true, 150, y, 10);
        s.finger(false, 0, 0, 100), s.run(800), s.save("ai_cleared_below");
    }
    {
        Shot s(dir);
        s.usual(), s.ai(kNeed, 7), s.run(500);
        s.line("{\"t\":\"info\",\"s\":[[\"C: free\",\"8 GB of 465 GB\",1,\"disk\"]]}");
        s.stats("\"cpu\":100,\"temp\":105,\"ram\":100,\"gpu\":100"), s.run(1000);
        s.save("bar_all_flags");
        s.keep = "{\"t\":\"game\",\"s\":\"busy\"}", s.line(s.keep), s.run(100), s.save("gaming_busy");
        s.keep = "{\"t\":\"game\",\"s\":\"unknown\"}", s.line(s.keep), s.run(100), s.save("gaming_unknown");
        s.keep = "{\"t\":\"game\",\"s\":\"free\"}", s.line(s.keep), s.run(100), s.save("gaming_free");
    }
    {
        Shot s(dir);
        s.usual(), s.ai(kCalm, 4);
        s.keep = "{\"t\":\"game\",\"s\":\"busy\",\"why\":\"Blender is using 60% of your graphics card.\","
                 "\"use\":[300,117,38,20],\"tuned\":true}";
        s.line(s.keep), s.run(1000), s.tap(300, 220), s.run(80), s.save("panel_opening");
        s.run(700), s.save("panel_busy");
        s.tap(230, 210);
        s.line("{\"t\":\"fit\",\"undo\":true,\"line\":\"It will turn yellow a little sooner: at 16% of your graphics card, not 20%.\"}");
        s.run(200), s.save("panel_judged");
    }
    for (const char* state : {"free", "unknown"}) {
        Shot s(dir);
        s.usual();
        bool free = state[0] == 'f';
        s.keep = std::string("{\"t\":\"game\",\"s\":\"") + state + "\",\"why\":\"" +
                 (free ? "Backups and python hold 1.4 GB of graphics memory, which leaves enough." : "The graphics card can't be read.") +
                 "\",\"use\":" + (free ? "[12,45,8,0]" : "[null,null,8,20]") + ",\"last\":\"Marvel Rivals\"}";
        s.line(s.keep), s.run(1000), s.tap(300, 220), s.run(700), s.save((std::string("panel_") + state).c_str());
    }
    {
        Shot s(dir);
        s.app.setCalibrating(true, 0, 0);
        s.run(50), s.save("calibration");
    }
    return 0;
}
