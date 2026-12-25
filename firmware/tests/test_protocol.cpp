#include <string>

#include "protocol.h"
#include "test.h"

using namespace deck;

static bool parse(const std::string& s, Message& m) { return parseLine(s.data(), s.size(), m); }

static int feedAll(LineReader& r, const std::string& s, std::string* last) {
    int lines = 0;
    for (char c : s)
        if (r.feed(c)) {
            ++lines;
            last->assign(r.line(), r.length());
        }
    return lines;
}

TEST(reader_splits_lines_and_keeps_partial) {
    LineReader r;
    std::string last;
    CHECK(feedAll(r, "abc", &last) == 0);
    CHECK(feedAll(r, "def\r\nxy\n\n", &last) == 2);
    CHECK(last == "xy");
}

TEST(reader_drops_oversized_line_then_recovers) {
    LineReader r;
    std::string last;
    CHECK(feedAll(r, std::string(kMaxLine, 'a') + "\n", &last) == 1);
    CHECK(last.size() == kMaxLine);
    CHECK(feedAll(r, std::string(kMaxLine + 1, 'b') + "\n", &last) == 0);
    CHECK(feedAll(r, std::string(50000, 'c'), &last) == 0);
    CHECK(feedAll(r, "tail\nok\n", &last) == 1);
    CHECK(last == "ok");
}

TEST(rejects_malformed) {
    Message m;
    CHECK(!parse("", m));
    CHECK(!parse("rst:0x1 (POWERON_RESET)", m));
    CHECK(!parse("{\"t\":\"hi\"", m));
    CHECK(!parse("{\"t\":\"hi\"} trailing", m));
    CHECK(!parse("[1,2]", m));
    CHECK(!parse("{\"t\":5}", m));
    CHECK(!parse("{\"t\":\"nope\"}", m));
    CHECK(!parse(std::string(600, '[') + std::string(400, ']'), m));
    CHECK(!parse(std::string("{\"t\":\"hi\"}\0x", 12), m));
}

TEST(parses_hi_and_ignores_unknown_keys) {
    Message m;
    CHECK(parse("{\"t\":\"hi\",\"v\":1,\"extra\":{\"a\":[1]}} \r", m));
    CHECK(m.type == MsgType::Hi);
}

TEST(parses_stats_with_nulls_and_junk) {
    Message m;
    CHECK(parse("{\"t\":\"stats\",\"cpu\":23,\"temp\":null,\"ram\":\"x\",\"gpu\":41}", m));
    CHECK(m.stats.cpu == 23 && m.stats.temp == -1 && m.stats.ram == -1 && m.stats.gpu == 41);
    CHECK(parse("{\"t\":\"stats\",\"cpu\":100000,\"temp\":-4}", m));
    CHECK(m.stats.cpu == 999 && m.stats.temp == -1 && m.stats.gpu == -1);
}

TEST(parses_audio) {
    Message m;
    CHECK(parse("{\"t\":\"audio\",\"mic\":true,\"all\":null}", m));
    CHECK(m.audio.mic == 1 && m.audio.all == -1);
    CHECK(parse("{\"t\":\"audio\",\"mic\":false,\"all\":1}", m));
    CHECK(m.audio.mic == 0 && m.audio.all == -1);
}

TEST(parses_ai_rows) {
    Message m;
    CHECK(parse("{\"t\":\"ai\",\"n\":7,\"s\":[[\"a1\",\"Local model\",\"need\"],"
                "[\"b2\",\"Writer\",\"work\"],[\"c\",\"x\",\"fail\"],[\"d\",\"y\",\"done\"],"
                "[\"e\",\"z\",\"weird\"],[\"f\",\"sixth\",\"idle\"]]}",
                m));
    CHECK(m.total == 7 && m.count == 6);
    CHECK_STR(m.rows[0].id, "a1");
    CHECK_STR(m.rows[0].name, "Local model");
    CHECK(m.rows[0].state == State::Need && m.rows[1].state == State::Work);
    CHECK(m.rows[2].state == State::Fail && m.rows[3].state == State::Done);
    CHECK(m.rows[4].state == State::Idle);
}

TEST(ai_skips_bad_rows_and_fixes_total) {
    Message m;
    CHECK(parse("{\"t\":\"ai\",\"s\":[1,[\"a\"],[\"123456789\",\"long id\",\"idle\"],"
                "[\"\",\"no id\",\"idle\"],[\"ok\",\"Fine\",\"idle\"]]}",
                m));
    CHECK(m.count == 2 && m.total == 2);  // ["a"] is a row with an empty name
    CHECK_STR(m.rows[1].id, "ok");
    CHECK(!parse("{\"t\":\"ai\",\"n\":1}", m));
}

TEST(text_is_bounded_and_printable) {
    Message m;
    CHECK(parse("{\"t\":\"note\",\"name\":\"abcdefghijklmnopqrstuvwxyz0123\","
                "\"line\":\"61\xc2\xb0 caf\xc3\xa9\\n\\tx \\u2014\"}",
                m));
    CHECK(std::strlen(m.note.name) == kNameLen);
    CHECK_STR(m.note.line,
              "61\x7f"
              " caf?x ?");
}

TEST(alert_and_clear_need_id) {
    Message m;
    CHECK(!parse("{\"t\":\"alert\",\"name\":\"n\"}", m));
    CHECK(!parse("{\"t\":\"clear\"}", m));
    CHECK(!parse("{\"t\":\"clear\",\"id\":\"toolongid\"}", m));
    CHECK(parse("{\"t\":\"clear\",\"id\":\"a1\"}", m));
    CHECK(m.type == MsgType::Clear);
    CHECK_STR(m.alert.id, "a1");
}

TEST(encodes_board_messages) {
    char b[128];
    encodeHello(b, sizeof b, "0.4.0", "ili9341");
    CHECK_STR(b, "{\"t\":\"hello\",\"v\":1,\"fw\":\"0.4.0\",\"panel\":\"ili9341\"}");
    const char* keys[] = {"mic", "all", "task", "play", "snip", "screens", "back", "skip", "hotkey"};
    for (int i = 0; i < kButtons; ++i) {
        encodeButton(b, sizeof b, Button(i));
        CHECK(std::string(b) == std::string("{\"t\":\"btn\",\"k\":\"") + keys[i] + "\"}");
    }
    encodeId(b, sizeof b, "open", "a\"1");
    CHECK_STR(b, "{\"t\":\"open\",\"id\":\"a\\\"1\"}");
    encodeId(b, sizeof b, "ack", "a1");
    CHECK_STR(b, "{\"t\":\"ack\",\"id\":\"a1\"}");
}

TEST(a_note_needs_a_name) {
    Message m;
    CHECK(parse("{\"t\":\"note\",\"name\":\"Local model\",\"line\":\"Opened\"}", m));
    CHECK(m.type == MsgType::Note);
    CHECK_STR(m.note.line, "Opened");
    CHECK(!parse("{\"t\":\"note\",\"line\":\"x\"}", m));
    char b[24];
    encodeBare(b, sizeof b, "up");
    CHECK_STR(b, "{\"t\":\"up\"}");
}

TEST(parses_info_and_hot_notes) {
    Message m;
    std::string rows = "[\"a\",\"1\",0],[\"b\",\"2\",1],[\"\",\"x\",1],[\"c\"]";
    for (int i = 0; i < 12; ++i) rows += ",[\"r\",\"v\",7]";
    CHECK(parse("{\"t\":\"info\",\"s\":[" + rows + "]}", m));
    CHECK(m.type == MsgType::Info && m.infoCount == kInfoRows);
    CHECK(m.info[0].level == 0 && m.info[1].level == 1 && m.info[3].level == 0);
    CHECK_STR(m.info[2].label, "c");
    CHECK(parse("{\"t\":\"info\",\"s\":[[\"abcdefghijklmnopqrstuvwxyz\",\"abcdefghijklmnopqrstuvwxyz\",1]]}", m));
    CHECK(std::strlen(m.info[0].label) == kLabelLen && std::strlen(m.info[0].value) == kValueLen);
    CHECK(!parse("{\"t\":\"info\"}", m));
    CHECK(parse("{\"t\":\"note\",\"name\":\"n\",\"hot\":true}", m) && m.note.hot);
    CHECK(parse("{\"t\":\"note\",\"name\":\"n\"}", m) && !m.note.hot);
}

TEST(info_rows_take_an_optional_icon_key) {
    Message m;
    CHECK(parse("{\"t\":\"info\",\"s\":[[\"a\",\"1\",0,\"printer\"],[\"b\",\"2\",1,\"cube\"],"
                "[\"c\",\"3\",0],[\"d\",\"4\",0,\"rocket\"],[\"e\",\"5\",0,7]]}", m));
    CHECK(m.infoCount == 5);
    CHECK(m.info[0].icon == InfoIcon::Printer && m.info[1].icon == InfoIcon::Cube);
    CHECK(m.info[2].icon == InfoIcon::None && m.info[3].icon == InfoIcon::None);
    CHECK(m.info[4].icon == InfoIcon::None);
}

TEST(parses_a_long_list_and_why_no_ai_can_report) {
    Message m;
    std::string rows;
    for (int i = 0; i < 18; ++i)
        rows += (i ? ",[\"" : "[\"") + std::to_string(40000000u + i) + "\",\"An AI name of twenty-four\",\"wait\",123,null,\"ai\"]";
    CHECK(rows.size() > 1024);
    CHECK(parse("{\"t\":\"ai\",\"n\":18,\"lost\":\"Port 8765 is taken\",\"s\":[" + rows + "]}", m));
    CHECK(m.count == kMaxRows && m.total == 18);
    CHECK(m.rows[15].state == State::Wait && m.rows[15].minutes == 123);
    CHECK_STR(m.lost, "Port 8765 is taken");
    CHECK(parse("{\"t\":\"ai\",\"n\":0,\"s\":[]}", m) && !m.lost[0]);
}

TEST(parses_what_the_pages_add) {
    Message m;
    CHECK(parse("{\"t\":\"ai\",\"n\":9,\"s\":[[\"a\",\"A\",\"need\",4,\"model\",true],"
                "[\"b\",\"B\",\"work\",null,\"some words\"],[\"c\",\"C\",\"idle\"],"
                "[\"d\",\"D\",\"done\"],[\"e\",\"E\",\"fail\"],[\"f\",\"F\",\"work\"],"
                "[\"g\",\"G\",\"work\"],[\"h\",\"H\",\"work\"],[\"i\",\"I\",\"work\"]]}", m));
    CHECK(m.count == 9 && m.rows[0].minutes == 4 && m.rows[1].minutes == -1);
    CHECK(m.rows[0].icon == InfoIcon::Model && m.rows[0].opens);
    CHECK(m.rows[1].icon == InfoIcon::None && !m.rows[1].opens);
    CHECK(parse("{\"t\":\"alert\",\"id\":\"a\",\"name\":\"A\",\"opens\":true}", m) && m.alert.opens);
    CHECK(parse("{\"t\":\"audio\",\"vol\":140}", m) && m.audio.volume == 100);
    CHECK(parse("{\"t\":\"audio\"}", m) && m.audio.volume == -1);
    CHECK(parse("{\"t\":\"note\",\"name\":\"Hot\",\"icon\":\"temp\",\"go\":\"pc\",\"warn\":true}", m));
    CHECK(m.note.icon == InfoIcon::Temp && m.note.go == Page::Pc && m.note.warn);
    CHECK(parse("{\"t\":\"time\",\"epoch\":1800000000,\"off\":-300}", m));
    CHECK(m.epoch == 1800000000u && m.offset == -300);
    CHECK(!parse("{\"t\":\"time\"}", m));
    CHECK(parse("{\"t\":\"game\",\"s\":\"busy\"}", m) && m.game == Game::Busy);
    CHECK(parse("{\"t\":\"game\",\"s\":\"?\"}", m) && m.game == Game::Unknown);
    CHECK(parse("{\"t\":\"did\",\"k\":\"snip\",\"ok\":true}", m) && m.key == Button::Snip && m.on);
    CHECK(!parse("{\"t\":\"did\",\"k\":\"nope\",\"ok\":true}", m));
    char b[40];
    encodeVolume(b, sizeof b, 55, false);
    CHECK_STR(b, "{\"t\":\"vol\",\"v\":55}");
    encodeVolume(b, sizeof b, 0, true);
    CHECK_STR(b, "{\"t\":\"vol\",\"v\":0,\"end\":true}");
}
