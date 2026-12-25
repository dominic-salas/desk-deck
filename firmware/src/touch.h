// XPT2046 on its own pins, bit-banged.
#pragma once
#include <Arduino.h>

#include "board.h"
#include "input.h"
#include "tracker.h"

class Touch {
public:
    void begin() {
        pinMode(board::kTouchCs, OUTPUT);
        pinMode(board::kTouchClk, OUTPUT);
        pinMode(board::kTouchMosi, OUTPUT);
        pinMode(board::kTouchMiso, INPUT);
        pinMode(board::kTouchIrq, INPUT);
        digitalWrite(board::kTouchCs, HIGH);
        digitalWrite(board::kTouchClk, LOW);
        digitalWrite(board::kTouchCs, LOW);
        convert(0x90);  // leaves the pen interrupt enabled
        digitalWrite(board::kTouchCs, HIGH);
    }

    // True while pressed; raw is the controller's own coordinates.
    bool read(deck::Point& raw, int* pressure = nullptr) {
        if (pressure) *pressure = 0;
        if (digitalRead(board::kTouchIrq) == HIGH) return false;
        digitalWrite(board::kTouchCs, LOW);
        int z = convert(0xB0) + 4095 - convert(0xC0);
        bool pressed = z > kPressure;
        if (pressure) *pressure = z;
        if (pressed) {
            convert(0x90);  // first reading after switching is noisy
            raw.x = int16_t(convert(0x90));
            convert(0xD0);
            raw.y = int16_t(convert(0xD0));
        }
        digitalWrite(board::kTouchCs, HIGH);
        return pressed;
    }

    // Five readings per axis: the middle three averaged, and the sample refused
    // when they spread, as they do while the finger lands or leaves.
    bool readSteady(deck::Point& raw, int* pressure = nullptr) {
        if (pressure) *pressure = 0;
        if (digitalRead(board::kTouchIrq) == HIGH) return false;
        digitalWrite(board::kTouchCs, LOW);
        int z = convert(0xB0) + 4095 - convert(0xC0);
        bool good = z > kPressure;
        if (good) {
            int x = 0, y = 0;
            good = middle(0x90, x) && middle(0xD0, y);
            raw = {int16_t(x), int16_t(y)};
            good = good && !deck::atRail(raw);
        }
        digitalWrite(board::kTouchCs, HIGH);
        if (good && pressure) *pressure = z;
        return good;
    }

#ifdef DECK_DIAG
    // The 16 bits after a command as they came in, to check their alignment.
    uint16_t word(uint8_t command) {
        digitalWrite(board::kTouchCs, LOW);
        uint16_t bits = shift(command);
        digitalWrite(board::kTouchCs, HIGH);
        return bits;
    }
#endif

private:
    static constexpr int kPressure = deck::Tracker::kZHold;
    static constexpr int kSpread = 160;  // raw counts, about 12 px

    bool middle(uint8_t command, int& out) {
        convert(command);  // the first after switching is noisy
        int v[5];
        for (int i = 0; i < 5; ++i) {
            int next = convert(command), j = i;
            for (; j > 0 && v[j - 1] > next; --j) v[j] = v[j - 1];
            v[j] = next;
        }
        out = (v[1] + v[2] + v[3]) / 3;
        return v[3] - v[1] < kSpread;
    }

    int convert(uint8_t command) { return shift(command) >> 4; }

    // Read after each falling edge, the 12 bits come first and then 4 zeros.
    uint16_t shift(uint8_t command) {
        for (int bit = 7; bit >= 0; --bit) {
            digitalWrite(board::kTouchMosi, (command >> bit) & 1);
            clock();
        }
        digitalWrite(board::kTouchMosi, LOW);
        uint16_t bits = 0;
        for (int i = 0; i < 16; ++i) bits = uint16_t(bits << 1 | clock());
        return bits;
    }

    int clock() {
        digitalWrite(board::kTouchClk, HIGH);
        delayMicroseconds(1);
        digitalWrite(board::kTouchClk, LOW);
        int level = digitalRead(board::kTouchMiso);
        delayMicroseconds(1);
        return level;
    }
};
