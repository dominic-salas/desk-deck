// Engine measurements for the E32R28T_diag build.
//   {"t":"diag","bench":"full","mode":"dma","frames":60}   whole pages every frame
//   {"t":"diag","bench":"partial","mode":"dma"}            one value each frame
//   {"t":"diag","bench":"replay","trace":"flick"}          a built-in touch trace
//   {"t":"diag","bench":"record","ms":5000}                stream touch samples
//   {"t":"diag","bench":"soak","mhz":80,"split":1,"ms":60000}   write, read back
// Modes: none (paint only), sync, dma, cores (sent by a task on the other core).
// Optional: "mhz" (40 or 80), "split" (commands at 40), "clocks" (FRMCTR1),
// "tear" (0, 1 or 2).
#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>

#include "board.h"
#include "compositor.h"
#include "link.h"
#include "demo.h"
#include "panel.h"
#include "touch.h"
#include "tracker.h"
#include "traces.h"

namespace bench {

enum class Mode { None, Sync, Dma, Cores };

class BenchSink : public deck::Sink {
public:
    // split: pixel data at this clock, commands at 40 MHz; 0 sends both alike.
    BenchSink(Lcd& lcd, Mode mode, board::TearSync tear, uint32_t split)
        : lcd_(lcd), mode_(mode), tear_(tear), split_(split) {
        if (mode_ == Mode::Cores) {
            queue_ = xQueueCreate(2, sizeof(Job));
            free_ = xSemaphoreCreateCounting(2, 2);
            xTaskCreatePinnedToCore(run, "send", 4096, this, 5, nullptr, 0);
        } else if (mode_ != Mode::None) {
            lcd_.startWrite();
        }
    }
    ~BenchSink() {
        finish();
        if (mode_ == Mode::Cores) {
            // the task ends itself, so nothing it still uses is deleted under it
            owner_ = xTaskGetCurrentTaskHandle();
            Job quit{{}, nullptr};
            xQueueSend(queue_, &quit, portMAX_DELAY);
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            vQueueDelete(queue_);
            vSemaphoreDelete(free_);
        } else if (mode_ != Mode::None) {
            lcd_.endWrite();
        }
    }

    void begin() override {
        if (tear_ == board::TearSync::None) return;
        finish();
        bool open = mode_ == Mode::Sync || mode_ == Mode::Dma;
        if (open) lcd_.endWrite();
        lcd_.waitScanStart();
        if (open) lcd_.startWrite();
    }

    uint16_t* acquire() override {
        // send() waits for the previous transfer before it starts the next, so
        // the buffer handed out here is no longer being read.
        if (mode_ == Mode::Cores && !taken_) {
            xSemaphoreTake(free_, portMAX_DELAY);
            taken_ = true;
        }
        return strips[turn_];
    }

    void send(const deck::Rect& r, const uint16_t* px) override {
        uint16_t* mine = const_cast<uint16_t*>(px);
        switch (mode_) {
            case Mode::None:
                break;
            case Mode::Sync:
                lcd_.pushImage(r.x, r.y, r.w, r.h, reinterpret_cast<const lgfx::rgb565_t*>(px));
                break;
            case Mode::Dma:
                swapBytes(mine, size_t(r.w) * r.h);
                push(r, px);
                break;
            case Mode::Cores: {
                swapBytes(mine, size_t(r.w) * r.h);
                Job job{r, px};
                xQueueSend(queue_, &job, portMAX_DELAY);
                taken_ = false;
                break;
            }
        }
        turn_ ^= 1;
    }

    // Returns once everything sent is on the panel.
    void finish() {
        if (mode_ == Mode::Dma) lcd_.waitDMA();
        if (mode_ == Mode::Cores) {
            if (taken_) xSemaphoreGive(free_), taken_ = false;
            xSemaphoreTake(free_, portMAX_DELAY);
            xSemaphoreTake(free_, portMAX_DELAY);
            xSemaphoreGive(free_);
            xSemaphoreGive(free_);
        }
    }

private:
    void push(const deck::Rect& r, const uint16_t* px) {
        auto* wire = reinterpret_cast<const lgfx::swap565_t*>(px);
        if (split_)
            lcd_.pushSplit(r.x, r.y, r.w, r.h, wire, split_);
        else
            lcd_.pushImageDMA(r.x, r.y, r.w, r.h, wire);
    }

    struct Job {
        deck::Rect r;
        const uint16_t* px;
    };
    static void run(void* self) {
        BenchSink& sink = *static_cast<BenchSink*>(self);
        for (Job job;;) {
            xQueueReceive(sink.queue_, &job, portMAX_DELAY);
            if (!job.px) {
                xTaskNotifyGive(sink.owner_);
                vTaskDelete(nullptr);
            }
            sink.lcd_.startWrite();
            sink.push(job.r, job.px);
            sink.lcd_.waitDMA();
            sink.lcd_.endWrite();
            xSemaphoreGive(sink.free_);
        }
    }

    Lcd& lcd_;
    Mode mode_;
    board::TearSync tear_;
    uint32_t split_;
    int turn_ = 0;
    bool taken_ = false;
    QueueHandle_t queue_ = nullptr;
    SemaphoreHandle_t free_ = nullptr;
    TaskHandle_t owner_ = nullptr;
};

struct Frames {
    uint32_t count = 0, total = 0, worst = 0, over16 = 0, over25 = 0;
    void add(uint32_t us) {
        ++count;
        total += us;
        if (us > worst) worst = us;
        if (us > 16700) ++over16;
        if (us > 25000) ++over25;  // below the 40 fps floor
    }
    void report(JsonDocument& out) const {
        out["frames"] = count;
        out["avgUs"] = count ? total / count : 0;
        out["worstUs"] = worst;
        out["over16ms"] = over16;
        out["dropped"] = over25;
    }
};

struct Setup {
    Mode mode;
    board::TearSync tear;
    uint32_t split;
    bool rightToLeft() const { return tear == board::TearSync::RightToLeft; }
};

inline void drawFrames(Lcd& lcd, Setup setup, bool partial, int frames, JsonDocument& out) {
    deck::DemoScene scene;
    BenchSink sink(lcd, setup.mode, setup.tear, setup.split);
    deck::Compositor compositor(sink, scene, deck::DemoScene::kBarH, setup.rightToLeft());
    compositor.frame({0, 0, 1}, deck::DemoScene::kPages);
    sink.finish();
    Frames stats;
    for (int i = 1; i <= frames; ++i) {
        uint32_t start = micros();
        if (partial) {
            scene.value = i % 100;
            compositor.invalidate(deck::DemoScene::valueArea());
            compositor.frame({0, 0, 1}, deck::DemoScene::kPages);
        } else {
            int offset = (i * 23) % 320;
            scene.position = offset / 320.0f;
            compositor.invalidate(deck::DemoScene::barArea());
            compositor.frame({0, -offset, 1}, deck::DemoScene::kPages);
        }
        sink.finish();
        stats.add(micros() - start);
        if (i % 8 == 0) delay(1);
    }
    stats.report(out);
}

inline void replay(Lcd& lcd, Setup setup, const deck::Trace& trace, JsonDocument& out) {
    deck::DemoScene scene;
    BenchSink sink(lcd, setup.mode, setup.tear, setup.split);
    deck::Compositor compositor(sink, scene, deck::DemoScene::kBarH, setup.rightToLeft());
    deck::Tracker tracker;
    deck::Pager pager(deck::DemoScene::kPages, deck::Edge::RubberBand);
    deck::PagerTouch bind;
    compositor.frame(pager.visible(), deck::DemoScene::kPages);
    sink.finish();
    Frames stats;
    uint32_t began = millis(), fed = 0, stepped = micros(), lastShown = 0;
    float shownAt = 0;
    for (uint32_t ms = 0; ms < trace.lengthMs; ms = millis() - began) {
        for (; fed <= ms; fed += 5) {
            deck::TraceSample s = deck::traceAt(trace, fed);
            bind.apply(tracker.sample(s.down, s.at, s.z, 1000 + fed), pager);
        }
        uint32_t now = micros();
        pager.step((now - stepped) / 1e6f);
        stepped = now;
        scene.position = pager.position() / deck::Pager::kWidth;
        if (scene.position != shownAt) compositor.invalidate(deck::DemoScene::barArea());
        shownAt = scene.position;
        if (compositor.frame(pager.visible(), deck::DemoScene::kPages)) {
            sink.finish();
            uint32_t shown = micros();
            // the interval between frames of one movement
            if (lastShown && shown - lastShown < 100000) stats.add(shown - lastShown);
            lastShown = shown;
        } else {
            delay(1);
        }
    }
    stats.report(out);
    out["page"] = pager.page();
}

// Random strips over the whole screen, each read back at the slow read clock.
// Many wrong pixels in few strips points at a lost or garbled command.
inline void soak(Lcd& lcd, Setup setup, uint32_t ms, JsonDocument& out) {
    static uint16_t back[deck::kStripPixels];
    BenchSink sink(lcd, Mode::Dma, board::TearSync::None, setup.split);
    uint32_t began = millis(), seed = 0x1234567, pixels = 0, wrong = 0, badStrips = 0;
    for (int i = 0; millis() - began < ms; ++i) {
        uint16_t* px = sink.acquire();
        for (size_t k = 0; k < deck::kStripPixels; ++k) {
            seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
            px[k] = uint16_t(seed);
        }
        deck::Rect r{int16_t((i % 10) * deck::kStripW), 0, deck::kStripW, 240};
        sink.send(r, px);  // leaves the buffer in wire order
        sink.finish();
        lcd.endWrite();
        lcd.readRect(r.x, r.y, r.w, r.h, reinterpret_cast<lgfx::swap565_t*>(back));
        lcd.startWrite();
        uint32_t bad = 0;
        for (size_t k = 0; k < deck::kStripPixels; ++k) bad += back[k] != px[k];
        pixels += deck::kStripPixels;
        wrong += bad;
        badStrips += bad != 0;
        delay(1);
    }
    out["pixels"] = pixels;
    out["wrong"] = wrong;
    out["badStrips"] = badStrips;
}

inline void record(Touch& touch, const deck::Calibration& cal, bool flipped, uint32_t ms) {
    uint32_t began = millis();
    bool was = false;
    while (millis() - began < ms) {
        deck::Point raw{0, 0};
        int z = 0;
        bool down = touch.readSteady(raw, &z);
        if (down || was) {
            deck::Point at = down ? deck::orient(cal.map(raw), flipped) : deck::Point{0, 0};
            Serial.printf("{\"t\":\"trace\",\"s\":[%lu,%d,%d,%d]}\n",
                          static_cast<unsigned long>(millis() - began), at.x, at.y, down ? z : 0);
        }
        was = down;
        delay(5);
    }
}

inline void run(JsonDocument& in, JsonDocument& out, Lcd& lcd, Touch& touch,
                const deck::Calibration& cal, bool flipped) {
    const char* what = in["bench"] | "";
    const char* name = in["mode"] | "dma";
    Setup setup;
    setup.mode = !strcmp(name, "none")    ? Mode::None
                 : !strcmp(name, "sync")  ? Mode::Sync
                 : !strcmp(name, "cores") ? Mode::Cores
                                          : Mode::Dma;
    setup.tear = board::TearSync(constrain(in["tear"] | int(board::kTearSync), 0, 2));
    uint32_t mhz = (in["mhz"] | int(board::kLcdWriteHz / 1000000)) >= 80 ? 80 : 40;
    out["bench"] = what;
    out["mode"] = name;
    out["mhz"] = mhz;
    setup.split = (in["split"] | 0) ? mhz * 1000000 : 0;
    out["split"] = setup.split != 0;
    lcd.initDMA();
    lcd.setWriteClock(mhz * 1000000);
    if (in["clocks"].is<int>()) lcd.setFrameClocks(uint8_t(constrain(in["clocks"] | 0x13, 0x10, 0x1F)));
    if (!strcmp(what, "full") || !strcmp(what, "partial")) {
        drawFrames(lcd, setup, what[0] == 'p', constrain(in["frames"] | 60, 1, 600), out);
    } else if (!strcmp(what, "replay")) {
        const deck::Trace* trace = deck::findTrace(in["trace"] | "flick");
        if (trace) replay(lcd, setup, *trace, out);
    } else if (!strcmp(what, "soak")) {
        soak(lcd, setup, constrain(in["ms"] | 10000, 100, 120000), out);
    } else if (!strcmp(what, "record")) {
        record(touch, cal, flipped, constrain(in["ms"] | 5000, 100, 30000));
    }
    lcd.setWriteClock(board::kLcdWriteHz);
    out["heap"] = ESP.getFreeHeap();
}

}  // namespace bench
