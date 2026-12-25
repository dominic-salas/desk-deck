// The line protocol between the PC and the board (see PROTOCOL.md).
#pragma once
#include "model.h"

namespace deck {

constexpr size_t kMaxLine = 2048;

// Collects bytes into lines. A line longer than kMaxLine is discarded whole.
class LineReader {
public:
    bool feed(char c);  // true when line()/length() hold a complete line
    const char* line() const { return buf_; }
    size_t length() const { return len_; }

private:
    char buf_[kMaxLine + 1] = {};
    size_t len_ = 0;
    bool overflow_ = false;
    bool done_ = false;
};

enum class MsgType : uint8_t {
    Hi, Stats, Audio, Media, Ai, Alert, Clear, Note, Flip, Info, Time, Game, Did, Trace, Fit
};

struct Message {
    MsgType type;
    bool on;  // Flip: turned; Did: ok
    int infoCount;
    InfoRow info[kInfoRows];
    Stats stats;
    Audio audio;
    int total;
    int count;
    char lost[kLostLen + 1];  // Ai: why no AI can report, or empty
    Session rows[kMaxRows];
    Alert alert;  // Clear uses alert.id only
    Note note;
    uint32_t epoch;  // Time
    int16_t offset;  // Time: local minutes from UTC
    Game game;
    GameWhy why;  // Game; Fit uses why.reason for the answer
    bool playing;  // Media
    char song[kSongLen + 1], artist[kSongLen + 1];  // Media
    Button key;  // Did
};

// False for invalid JSON, unknown types and messages without their required id.
bool parseLine(const char* line, size_t length, Message& out);

// Board to PC. Each returns the length written, without a newline.
size_t encodeHello(char* out, size_t cap, const char* fw, const char* panel);
size_t encodeButton(char* out, size_t cap, Button key);
size_t encodeId(char* out, size_t cap, const char* type, const char* id);
size_t encodeBare(char* out, size_t cap, const char* type);  // up
size_t encodeClear(char* out, size_t cap, const char* page, const char* key);
size_t encodePage(char* out, size_t cap, const char* label);  // open what is behind a row of More
size_t encodeFit(char* out, size_t cap, const char* verdict);  // fine, lag, undo, reset
size_t encodeVolume(char* out, size_t cap, int volume, bool end);

}  // namespace deck
