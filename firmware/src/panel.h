// The display, with the controller chosen from register 0x04 at boot.
#pragma once
#include <Arduino.h>
#include <LovyanGFX.hpp>
#include <soc/spi_reg.h>

#include "board.h"
#include "orientation.h"

class Lcd : public lgfx::LGFX_Device {
public:
    // Returns false if the display library could not start.
    bool begin() {
        auto bus = bus_.config();
        bus.spi_host = SPI2_HOST;
        bus.spi_mode = 0;
        bus.freq_write = board::kLcdWriteHz;
        bus.freq_read = 16000000;
        bus.spi_3wire = false;
        bus.use_lock = true;
        bus.dma_channel = SPI_DMA_CH_AUTO;
        bus.pin_sclk = board::kLcdSck;
        bus.pin_mosi = board::kLcdMosi;
        bus.pin_miso = board::kLcdMiso;
        bus.pin_dc = board::kLcdDc;
        bus_.config(bus);

        pinMode(board::kLcdCs, OUTPUT);
        digitalWrite(board::kLcdCs, HIGH);
        bus_.init();
        delay(120);  // the panel shares the chip's reset line
        id04_ = readRegister(0x04);
        idD3_ = readRegister(0xD3);
        status_ = readRegister(0x09);
        st7789_ = (id04_ & 0xFF) == 0x85;
        panel_ = st7789_ ? static_cast<lgfx::Panel_LCD*>(&st_) : &ili_;

        panel_->setBus(&bus_);
        auto cfg = panel_->config();
        cfg.pin_cs = board::kLcdCs;
        cfg.pin_rst = -1;
        cfg.pin_busy = -1;
        cfg.panel_width = cfg.memory_width = 240;
        cfg.panel_height = cfg.memory_height = 320;
        cfg.offset_x = cfg.offset_y = 0;
        cfg.offset_rotation = 0;
        cfg.dummy_read_pixel = 8;
        cfg.dummy_read_bits = 1;
        cfg.readable = true;
        cfg.invert = false;
        cfg.rgb_order = false;
        cfg.dlen_16bit = false;
        cfg.bus_shared = false;
        panel_->config(cfg);
        setPanel(panel_);
        if (!init()) return false;
        if (board::kPanelClocks >= 0) setFrameClocks(uint8_t(board::kPanelClocks));
        return true;
    }

    // Saved colour mode: bit 0 inverts, bit 1 swaps red and blue.
    // Normal orientation is landscape rotation 3; flipped turns it 180 degrees.
    void apply(uint8_t mode, bool flipped) {
        auto cfg = panel_->config();
        cfg.rgb_order = mode & 2;
        panel_->config(cfg);
        setRotation(flipped ? kFlippedRotation : kDeskRotation);  // also rewrites the RGB/BGR bit
        invertDisplay(mode & 1);
    }

    void setWriteClock(uint32_t hz) {
        auto cfg = bus_.config();
        cfg.freq_write = hz;
        bus_.config(cfg);
    }

    void setFrameClocks(uint8_t clocks) {
        startWrite();
        writeCommand(0xB1);
        writeData(0x00);
        writeData(clocks);
        endWrite();
    }

    // Line the panel is refreshing, 0..319. Not inside startWrite().
    int scanline() {
        uint32_t v = panel_->readCommand(0x45, 0, 4);
        return int(((v & 0x03) << 8) | ((v >> 8) & 0xFF));
    }
    // Returns as the scan starts over, or after 20 ms.
    void waitScanStart() {
        uint32_t began = micros();
        int last = scanline();
        while (micros() - began < 20000) {
            int line = scanline();
            if (line + 60 < last) break;
            last = line;
        }
    }

    // One block with the window commands at 40 MHz and only the pixels at the
    // faster clock: a bit error then spoils pixels, never where they land.
    // Call inside startWrite(); the buffer must hold wire-order pixels.
    void pushSplit(int x, int y, int w, int h, const lgfx::swap565_t* pixels, uint32_t hz) {
        waitDMA();
        bus_.wait();
        setClockRegister(40000000);
        setAddrWindow(x, y, w, h);
        bus_.wait();
        setClockRegister(hz);
        pushPixelsDMA(pixels, w * h);
    }

    const char* panelName() const { return st7789_ ? "st7789" : "ili9341"; }
    uint32_t id04() const { return id04_; }
    uint32_t idD3() const { return idD3_; }
    uint32_t status() const { return status_; }  // nonzero shows reads work

private:
    static void setClockRegister(uint32_t hz) {
        // the APB clock itself (80 MHz) or half of it; 2 is SPI2_HOST
        REG_WRITE(SPI_CLOCK_REG(2), hz >= 80000000 ? 0x80000000u : 0x00001001u);
    }

    // Same read sequence LovyanGFX uses for its own autodetection.
    uint32_t readRegister(uint8_t command) {
        bus_.beginTransaction();
        digitalWrite(board::kLcdCs, HIGH);
        bus_.writeCommand(0, 8);
        bus_.wait();
        digitalWrite(board::kLcdCs, LOW);
        bus_.writeCommand(command, 8);
        bus_.beginRead(1);
        uint32_t value = 0;
        for (int i = 0; i < 4; ++i) value |= (bus_.readData(8) & 0xFF) << (i * 8);
        bus_.endTransaction();
        digitalWrite(board::kLcdCs, HIGH);
        return value;
    }

    lgfx::Bus_SPI bus_;
    lgfx::Panel_ILI9341 ili_;
    lgfx::Panel_ST7789 st_;
    lgfx::Panel_LCD* panel_ = nullptr;
    uint32_t id04_ = 0, idD3_ = 0, status_ = 0;
    bool st7789_ = false;
};
