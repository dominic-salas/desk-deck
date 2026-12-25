// Built-in touch traces for replay. Synthetic: shaped like a resistive panel
// (jitter, dropouts, spikes), not recordings.
#pragma once
#include <stdint.h>

#include "input.h"

namespace deck {

struct Key {
    uint16_t ms;
    int16_t x, y;
    bool down;  // false: nothing is touching until the next key
};

struct Trace {
    const char* name;
    const Key* keys;
    int count;
    uint16_t lengthMs;  // including the settle afterwards
};

struct TraceSample {
    bool down;
    Point at;
    int z;
};

extern const Trace kTraces[];
extern const int kTraceCount;
TraceSample traceAt(const Trace& trace, uint32_t ms);
const Trace* findTrace(const char* name);

}  // namespace deck
