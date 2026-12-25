// The board side of the display and the touch: DMA strips, and touch read on the
// other core so that drawing never delays it.
#pragma once
#include <Arduino.h>

#include "board.h"
#include "compositor.h"
#include "panel.h"
#include "touch.h"

alignas(4) inline DMA_ATTR uint16_t strips[2][deck::kStripPixels];

inline void swapBytes(uint16_t* px, size_t count) {
    uint32_t* words = reinterpret_cast<uint32_t*>(px);
    for (size_t i = 0; i < count / 2; ++i) {
        uint32_t v = words[i];
        words[i] = ((v & 0x00FF00FFu) << 8) | ((v >> 8) & 0x00FF00FFu);
    }
    if (count & 1) px[count - 1] = __builtin_bswap16(px[count - 1]);
}

class PanelSink : public deck::Sink {
public:
    explicit PanelSink(Lcd& lcd) : lcd_(lcd) {}

    // The buffer changes only when one is sent, so a skipped strip never hands
    // out the one still being transferred.
    uint16_t* acquire() override { return strips[turn_]; }

    void send(const deck::Rect& r, const uint16_t* px) override {
        open();
        swapBytes(const_cast<uint16_t*>(px), size_t(r.w) * r.h);
        // waits for the previous transfer before it starts this one
        lcd_.pushImageDMA(r.x, r.y, r.w, r.h, reinterpret_cast<const lgfx::swap565_t*>(px));
        turn_ ^= 1;
    }

    void begin() override {
        if (board::kTearSync == board::TearSync::None) return;
        finish();
        lcd_.waitScanStart();
    }

    // Returns once everything sent is on the panel.
    void finish() {
        if (!open_) return;
        lcd_.waitDMA();
        lcd_.endWrite();
        open_ = false;
    }

private:
    void open() {
        if (open_) return;
        lcd_.startWrite();
        open_ = true;
    }

    Lcd& lcd_;
    int turn_ = 0;
    bool open_ = false;
};

struct TouchSample {
    deck::Point raw;
    int16_t z;
    bool down;
    uint32_t ms;
};

// Reads the panel every 4 ms on core 0 and queues what it saw.
class TouchReader {
public:
    void begin(Touch& touch) {
        touch_ = &touch;
        queue_ = xQueueCreate(64, sizeof(TouchSample));
        xTaskCreatePinnedToCore(run, "touch", 3072, this, 2, &task_, 0);
    }
    bool next(TouchSample& out) { return xQueueReceive(queue_, &out, 0) == pdTRUE; }
    // While paused the caller may use the controller itself.
    void pause(bool on) {
        paused_ = on;
        if (on) delay(10);
    }

private:
    static void run(void* self) {
        TouchReader& me = *static_cast<TouchReader*>(self);
        for (;;) {
            if (!me.paused_) {
                TouchSample s{};
                int z = 0;
                s.down = me.touch_->readSteady(s.raw, &z);
                s.z = int16_t(z > 32767 ? 32767 : z);
                s.ms = millis();
                xQueueSend(me.queue_, &s, 0);  // dropped if the loop stalls
            }
            vTaskDelay(pdMS_TO_TICKS(4));
        }
    }

    Touch* touch_ = nullptr;
    QueueHandle_t queue_ = nullptr;
    TaskHandle_t task_ = nullptr;
    volatile bool paused_ = false;
};
