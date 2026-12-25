// Plain data shared by the protocol, the app logic and the renderer.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace deck {

constexpr int kMaxRows = 16;
constexpr size_t kIdLen = 8;
constexpr size_t kNameLen = 24;
constexpr size_t kWhyLen = 40;
constexpr size_t kLostLen = 60;
constexpr size_t kSongLen = 60;
constexpr int kInfoRows = 12;
constexpr size_t kLabelLen = 18;
constexpr size_t kValueLen = 20;
constexpr char kDegree = '\x7f';  // degree sign inside stored text

// Need is a prompt or a question; Wait is anything else that waits for the person. Maybe has
// ended and may ask something. Odd has said nothing for too long to know.
enum class State : uint8_t { Idle, Work, Done, Fail, Need, Wait, Maybe, Odd };
enum class Button : uint8_t { Mic, All, Task, Play, Snip, Screens, Back, Skip, Hotkey };
constexpr int kButtons = 9;

// Icon keys accepted from the PC, in this order.
enum class InfoIcon : uint8_t {
    None, Printer, Globe, App, Model, Disk, Server, Film, Warning, Backup, Cube, Ai, Temp,
    Check, Stop, Clock, Gpu
};
constexpr const char* kInfoIconKeys[] = {"printer", "globe", "app", "model", "disk", "server",
                                         "film", "warning", "backup", "cube", "ai", "temp",
                                         "check", "stop", "clock", "gpu"};

// One AI: its flag only. What it says never reaches the board.
struct Session {
    char id[kIdLen + 1];
    char name[kNameLen + 1];
    State state;
    int16_t minutes;  // in this state, -1 unknown
    InfoIcon icon;
    bool opens;    // a tap opens something on the PC
    bool cleared;  // needs you, but already dealt with: shown, not flagged
};

struct Alert {
    char id[kIdLen + 1];
    char name[kNameLen + 1];
    bool opens;
};

enum class Page : int8_t { None = -1, Ai, Home, Buttons, Pc, More };
constexpr int kPages = 5;

// A banner at the top of the screen.
struct Note {
    char name[kNameLen + 1];
    char line[kWhyLen + 1];
    InfoIcon icon;
    Page go;
    bool warn, hot;
};

enum class Game : uint8_t { Unknown, Free, Busy };
constexpr size_t kReasonLen = 80;
constexpr size_t kTitleLen = 28;
constexpr int kUses = 4;  // graphics card, graphics memory, processor, memory

// Why the gaming bar has its colour, for the panel behind it.
struct GameWhy {
    char reason[kReasonLen + 1];
    int16_t use[kUses];          // percent of the limit, -1 unknown
    char last[kTitleLen + 1];    // the game a verdict is about, empty for right now
    bool tuned;                  // the limits are not the normal ones
};

struct InfoRow {
    char label[kLabelLen + 1];
    char value[kValueLen + 1];
    uint8_t level;  // 1 = worth a look
    InfoIcon icon;
    bool opens;  // a tap opens something on the PC
};

// A reading at or above this is flagged; a cleared flag returns once the
// reading has been kHotAgain below it and risen again.
constexpr int kHotAt[4] = {95, 85, 92, 101};  // CPU %, temperature, RAM %, GPU never
constexpr int kHotAgain = 5;

struct Stats {
    int16_t cpu, temp, ram, gpu;  // -1 = unknown
};

struct Audio {
    int8_t mic, all;  // -1 unknown, 0 live, 1 muted
    int8_t volume;    // 0..100, -1 unknown
};

}  // namespace deck
