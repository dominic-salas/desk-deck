#include "traces.h"

#include <string.h>

namespace deck {

namespace {

const Key kFlick[] = {{0, 250, 110, true}, {30, 248, 110, true}, {110, 170, 112, false}};
const Key kSlow[] = {{0, 290, 100, true}, {100, 290, 100, true}, {1400, 60, 108, true},
                     {1600, 60, 108, false}};
const Key kCatch[] = {{0, 260, 100, true},   {110, 170, 100, false}, {230, 250, 100, true},
                      {340, 150, 100, false}};
const Key kDropout[] = {{0, 260, 100, true},    {80, 225, 100, false}, {185, 175, 101, true},
                        {260, 140, 102, false}, {320, 120, 102, true}, {380, 90, 102, false}};
const Key kNoisyTap[] = {{0, 160, 100, true}, {35, 160, 100, true}, {40, 315, 6, true}, {45, 161, 101, true},
                         {90, 158, 99, true}, {140, 160, 100, false}};
const Key kWiggle[] = {{0, 160, 100, true},    {400, 40, 100, true},  {800, 300, 100, true},
                       {1200, 40, 100, true},  {1600, 280, 100, true}, {2000, 160, 100, false}};

template <int N>
constexpr Trace make(const char* name, const Key (&keys)[N], uint16_t length) {
    return {name, keys, N, length};
}

}  // namespace

const Trace kTraces[] = {make("flick", kFlick, 700),     make("slow", kSlow, 2200),
                         make("catch", kCatch, 1000),    make("dropout", kDropout, 1000),
                         make("noisytap", kNoisyTap, 500), make("wiggle", kWiggle, 2600)};
const int kTraceCount = int(sizeof kTraces / sizeof *kTraces);

const Trace* findTrace(const char* name) {
    for (const Trace& t : kTraces)
        if (!strcmp(t.name, name)) return &t;
    return nullptr;
}

TraceSample traceAt(const Trace& trace, uint32_t ms) {
    int i = 0;
    while (i + 1 < trace.count && trace.keys[i + 1].ms <= ms) ++i;
    const Key& a = trace.keys[i];
    if (!a.down) return {false, {0, 0}, 0};
    float x = a.x, y = a.y;
    if (i + 1 < trace.count) {
        const Key& b = trace.keys[i + 1];
        // a lifting key keeps the finger moving toward it until it leaves
        float part = float(ms - a.ms) / (b.ms - a.ms);
        x += (b.x - a.x) * part;
        y += (b.y - a.y) * part;
    }
    const int8_t jitter[] = {0, 2, -1, 1, -2, 1, 0};
    int j = jitter[(ms / 5) % 7];
    return {true, {int16_t(x + j), int16_t(y - j)}, 1500 - int((ms / 5) % 5) * 60};
}

}  // namespace deck
