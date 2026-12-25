// Pin maps. https://www.lcdwiki.com/2.8inch_ESP32-32E_Display
#pragma once

#if defined(BOARD_E32R28T) == defined(BOARD_CYD)
#error "define exactly one of BOARD_E32R28T or BOARD_CYD"
#endif

namespace board {

constexpr int kLcdSck = 14, kLcdMosi = 13, kLcdMiso = 12, kLcdCs = 15, kLcdDc = 2;
constexpr int kBacklight = 21;  // high = on

// Display performance choices, each to be confirmed on the panel.
constexpr unsigned long kLcdWriteHz = 40000000;  // the SCK/MOSI pins allow 80 MHz
constexpr int kPanelClocks = -1;  // FRMCTR1 clocks per line, 0x10..0x1F; -1 keeps the library's
enum class TearSync { None, LeftToRight, RightToLeft };  // wait for the scan, then draw this way
constexpr TearSync kTearSync = TearSync::None;
constexpr int kTouchClk = 25, kTouchMosi = 32, kTouchMiso = 39, kTouchCs = 33, kTouchIrq = 36;
constexpr int kLedGreen = 16, kLedBlue = 17;  // RGB LED is active low
constexpr int kBoot = 0;                      // low while pressed
// GPIO26 is DAC channel 1, wired to the speaker amplifier.

#if defined(BOARD_E32R28T)
constexpr int kLedRed = 22;
constexpr int kAmpEnable = 4;  // low = amplifier on
#else
constexpr int kLedRed = 4;
constexpr int kAmpEnable = -1;
#endif

}  // namespace board
