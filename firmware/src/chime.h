// Soft tones from the DAC's cosine generator, without blocking: two notes when
// someone is needed, one for a notice.
#pragma once
#include <Arduino.h>
#include <driver/dac_cosine.h>

#include "board.h"

class Chime {
public:
    void begin() { amp(false); }

    void start(uint32_t now) { play(now, 880, 1175); }
    void startSoft(uint32_t now) { play(now, 660, 0); }
    void startHot(uint32_t now) { play(now, 660, 880); }

    void tick(uint32_t now) {
        static constexpr uint32_t kWakeMs = 30, kFirstMs = 130, kSecondMs = 220;
        if (step_ == 1 && now - since_ >= kWakeMs) {
            tone(first_);
            advance(now);
        } else if (step_ == 2 && now - since_ >= kFirstMs) {
            silence();
            if (second_) {
                tone(second_);
                advance(now);
            } else {
                finish();
            }
        } else if (step_ == 3 && now - since_ >= kSecondMs) {
            silence();
            finish();
        }
    }

    bool playing() const { return step_ != 0; }

private:
    void play(uint32_t now, uint32_t first, uint32_t second) {
        if (step_ != 0) return;
        first_ = first;
        second_ = second;
        amp(true);
        step_ = 1;
        since_ = now;
    }

    void finish() {
        amp(false);
        step_ = 0;
    }

    void advance(uint32_t now) {
        ++step_;
        since_ = now;
    }

    void amp(bool on) {
        if (board::kAmpEnable < 0) return;
        pinMode(board::kAmpEnable, OUTPUT);
        digitalWrite(board::kAmpEnable, on ? LOW : HIGH);
    }

    void tone(uint32_t hz) {
        dac_cosine_config_t cfg = {};
        cfg.chan_id = DAC_CHAN_1;  // GPIO26
        cfg.freq_hz = hz;
        cfg.clk_src = DAC_COSINE_CLK_SRC_DEFAULT;
        cfg.atten = DAC_COSINE_ATTEN_DB_12;  // quarter amplitude
        if (dac_cosine_new_channel(&cfg, &handle_) != ESP_OK) {
            handle_ = nullptr;
            return;
        }
        dac_cosine_start(handle_);
    }

    void silence() {
        if (!handle_) return;
        dac_cosine_stop(handle_);
        dac_cosine_del_channel(handle_);
        handle_ = nullptr;
    }

    dac_cosine_handle_t handle_ = nullptr;
    int step_ = 0;
    uint32_t since_ = 0;
    uint32_t first_ = 0, second_ = 0;
};
