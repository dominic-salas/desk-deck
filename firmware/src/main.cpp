// Desk dashboard: glue between the hardware and the portable code in lib/core.
#include <Arduino.h>
#include <Preferences.h>

#include "app.h"
#include "board.h"
#include "chime.h"
#include "input.h"
#include "link.h"
#include "outbox.h"
#include "panel.h"
#include "touch.h"
#include "ui.h"
#ifdef DECK_DIAG
#include "diag.h"
#endif

namespace {

constexpr const char* kVersion = "0.4.0";
constexpr uint32_t kBootHoldMs = 2000;
constexpr uint32_t kCalibrationIdleMs = 30000;
constexpr uint8_t kFullLight = 255;

Lcd lcd;
Touch touch;
Chime chime;
Preferences prefs;
deck::Debouncer debouncer;  // calibration taps, in raw coordinates
deck::LineReader reader;
deck::Calibration calibration = deck::defaultCalibration();
uint8_t colourMode = 0;
bool flipped = false;
TouchReader reader0;
PanelSink sink(lcd);
#ifdef DECK_DIAG
Timing timing;
#endif

void setFlip(bool on);

struct Link : deck::Output {
    void send(const char* line) override { outbox.send(line); }
    void flip(bool on) override { setFlip(on); }
#ifdef DECK_DIAG
    // silent: the tests raise many alerts
    void chime() override { ++timing.chimesAsked; }
    void tone(bool hot) override { ++(hot ? timing.hotAsked : timing.tonesAsked); }
#else
    void chime() override { ::chime.start(millis()); }
    void tone(bool hot) override {
        if (hot)
            ::chime.startHot(millis());
        else
            ::chime.startSoft(millis());
    }
#endif
} serialLink;

deck::App* app = nullptr;  // made once the panel is known
deck::Compositor* screen = nullptr;

void loadSettings() {
    prefs.begin("deck", false);
    deck::Calibration saved;
    if (prefs.getBytesLength("cal4") == sizeof saved &&
        prefs.getBytes("cal4", &saved, sizeof saved) == sizeof saved && saved.sane())
        calibration = saved;
    colourMode = prefs.getUChar("colour", 0) & 3;
    flipped = prefs.getBool("flip", false);
}

struct Calibrating {
    int step = 0;
    deck::Point raw[deck::kCalPoints] = {};
    uint32_t lastTap = 0;

    void start(uint32_t now) {
        step = 0;
        lastTap = now;
        app->setCalibrating(true, 0, colourMode);
    }
    void tap(deck::Point p, uint32_t now) {
        raw[step++] = p;
        lastTap = now;
        if (step == deck::kCalPoints) {
            deck::Calibration solved;
            if (deck::solveCalibration(raw, flipped, solved)) {
                calibration = solved;
                prefs.putBytes("cal4", &solved, sizeof solved);
                app->setCalibrating(false);
                return;
            }
            step = 0;  // the taps did not fit: start over
        }
        app->setCalibrating(true, step, colourMode);
    }
} calibrating;

void setFlip(bool on) {
    if (on == flipped) return;
    flipped = on;
    prefs.putBool("flip", flipped);
    lcd.apply(colourMode, flipped);
    screen->invalidateAll();
    if (app->calibrating()) calibrating.start(millis());  // taps so far are void
}

void pollTouch() {
    TouchSample s;
    while (reader0.next(s)) {
        if (app->calibrating()) {
            if (debouncer.sample(s.down, s.raw, s.ms) == deck::TouchEvent::Release)
                calibrating.tap(debouncer.point(), s.ms);
            continue;
        }
        debouncer.sample(s.down, s.raw, s.ms);
        deck::Point at = s.down ? deck::orient(calibration.map(s.raw), flipped) : deck::Point{0, 0};
        app->touch(s.down, at, s.z, s.ms);
    }
}

// Hold BOOT for 2 s to calibrate; tap it there to change the colour mode.
void pollBoot(uint32_t now) {
    static bool wasDown = false, used = false;
    static uint32_t since = 0;
    bool down = digitalRead(board::kBoot) == LOW;
    if (down && !wasDown) {
        since = now;
        used = false;
    } else if (down && !used && now - since >= kBootHoldMs) {
        used = true;
        calibrating.start(now);
    } else if (!down && wasDown && !used && now - since >= 30 && app->calibrating()) {
        colourMode = (colourMode + 1) & 3;
        prefs.putUChar("colour", colourMode);
        lcd.apply(colourMode, flipped);
        calibrating.lastTap = now;
        app->setCalibrating(true, calibrating.step, colourMode);
        screen->invalidateAll();
    }
    wasDown = down;
    if (app->calibrating() && now - calibrating.lastTap >= kCalibrationIdleMs)
        app->setCalibrating(false);
}

void pollSerial() {
    // in blocks, because byte by byte is slow, and bounded, so that a flood of input cannot
    // stall touch and drawing
    static uint8_t block[512];
    for (int budget = 8192; budget > 0;) {
        const int waiting = Serial.available();
        const size_t got = waiting > 0 ? Serial.read(block, waiting < int(sizeof block) ? waiting : sizeof block) : 0;
        if (!got) return;
        budget -= int(got);
        for (size_t i = 0; i < got; ++i) {
            if (!reader.feed(char(block[i]))) continue;
#ifdef DECK_DIAG
            if (handleDiag(reader.line(), reader.length(), lcd, *app, *screen, chime, timing, touch,
                           reader0, debouncer, calibration, flipped)) continue;
#endif
            app->onLine(reader.line(), reader.length(), millis());
        }
    }
}

void applyOutputs(uint32_t now) {
    static int light = -1;
    static uint32_t led = 0;
    int wantLight = app->dark() ? 0 : kFullLight;
    if (wantLight != light) ledcWrite(board::kBacklight, light = wantLight);
    deck::Rgb c = app->led(now);
    uint32_t want = uint32_t(c.r) << 16 | uint32_t(c.g) << 8 | c.b;
    if (want != led) {
        led = want;
        ledcWrite(board::kLedRed, 255 - c.r);  // active low
        ledcWrite(board::kLedGreen, 255 - c.g);
        ledcWrite(board::kLedBlue, 255 - c.b);
    }
}

}  // namespace

void setup() {
    chime.begin();  // amplifier off before anything else
    for (int pin : {board::kLedRed, board::kLedGreen, board::kLedBlue}) {
        ledcAttach(pin, 5000, 8);
        ledcWrite(pin, 255);  // off
    }
    pinMode(board::kBoot, INPUT_PULLUP);

    Serial.setRxBufferSize(4096);
    Serial.setTxBufferSize(512);
    Serial.begin(115200);
    outbox.begin();

    loadSettings();
    bool ready = lcd.begin();
    lcd.apply(colourMode, flipped);
    lcd.fillScreen(TFT_BLACK);
    lcd.initDMA();
    ledcAttach(board::kBacklight, 5000, 8);
    touch.begin();
    reader0.begin(touch);

    Serial.printf("\ndeck %s panel=%s init=%d id04=0x%08lx idD3=0x%08lx id09=0x%08lx colour=%u flip=%d\n", kVersion,
                  lcd.panelName(), int(ready), static_cast<unsigned long>(lcd.id04()),
                  static_cast<unsigned long>(lcd.idD3()), static_cast<unsigned long>(lcd.status()), colourMode, int(flipped));

    static deck::App instance(serialLink, kVersion, lcd.panelName());
    static deck::Ui ui(instance);
    static deck::Compositor compositor(sink, ui, deck::kBarH,
                                       board::kTearSync == board::TearSync::RightToLeft);
    app = &instance;
    screen = &compositor;
    app->begin(millis());
}

void loop() {
#ifdef DECK_DIAG
    uint32_t started = micros();
#endif
    pollSerial();
    pollTouch();
    uint32_t now = millis();
    pollBoot(now);
    app->tick(now);
    chime.tick(now);
    applyOutputs(now);
#ifdef DECK_DIAG
    uint32_t paint = micros();
#endif
    app->render(*screen, millis());
    sink.finish();
#ifdef DECK_DIAG
    uint32_t end = micros();
    ++timing.loops;
    if (end - paint > timing.maxPaintUs) timing.maxPaintUs = end - paint;
    if (end - started > timing.maxLoopUs) timing.maxLoopUs = end - started;
#endif
    delay(1);
}
