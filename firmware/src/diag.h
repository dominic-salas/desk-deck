// Test commands for the E32R28T_diag build only. Not part of the protocol.
//   {"t":"diag"}                      status and timing since the last status
//   {"t":"diag","px":[[x,y],...]}     read pixels back from display memory
//   {"t":"diag","tap":[x,y]}          press and release at a screen point
//   {"t":"diag","touch":true}         raw touch words, last raw point, calibration
//   {"t":"diag","sound":true}         play the chime once
//   {"t":"diag","bench":...}          engine measurements, see bench.h
#pragma once
#include <ArduinoJson.h>

#include "outbox.h"
#include "app.h"
#include "bench.h"
#include "link.h"

struct Timing {
    uint32_t loops = 0, maxLoopUs = 0, maxPaintUs = 0, chimesAsked = 0, tonesAsked = 0, hotAsked = 0;
};

inline bool handleDiag(const char* line, size_t length, Lcd& lcd, deck::App& app,
                       deck::Compositor& screen, Chime& chime, Timing& timing, Touch& touch,
                       TouchReader& reader, const deck::Debouncer& finger,
                       const deck::Calibration& cal, bool flipped) {
    if (strncmp(line, "{\"t\":\"diag\"", 11) != 0) return false;
    JsonDocument in, out;
    if (deserializeJson(in, line, length)) return true;
    out["t"] = "diag";
    if (in["bench"].is<const char*>()) {
        reader.pause(true);
        bench::run(in, out, lcd, touch, cal, flipped);
        reader.pause(false);
        screen.invalidateAll();
        timing.loops = timing.maxLoopUs = timing.maxPaintUs = 0;
    } else if (in["px"].is<JsonArrayConst>()) {
        for (JsonVariantConst at : in["px"].as<JsonArrayConst>()) {
            uint8_t rgb[3] = {};
            lcd.readRectRGB(at[0] | 0, at[1] | 0, 1, 1, rgb);
            char hex[8];
            snprintf(hex, sizeof hex, "%02x%02x%02x", rgb[0], rgb[1], rgb[2]);
            out["px"].add(hex);
        }
    } else if (in["tap"].is<JsonArrayConst>()) {
        deck::Point at{int16_t(in["tap"][0] | 0), int16_t(in["tap"][1] | 0)};
        uint32_t now = millis();
        for (uint32_t t = 0; t <= 200; t += 5) app.touch(t < 60, at, t < 60 ? 1500 : 0, now + t);
        out["tapped"] = true;
    } else if (in["touch"] | false) {
        reader.pause(true);
        for (int i = 0; i < 4; ++i)
            for (int command : {0x84, 0xF4, 0xA4, 0xE4, 0xB0, 0xC0}) out["words"].add(touch.word(command));
        touch.word(0x90);  // pen interrupt back on
        reader.pause(false);
        out["raw"].add(finger.point().x);
        out["raw"].add(finger.point().y);
        for (float v : {cal.a, cal.b, cal.c, cal.d, cal.e, cal.f}) out["cal"].add(v);
    } else if (in["sound"] | false) {
        chime.start(millis());
        out["sound"] = true;
    } else {
        const deck::Model& v = app.model();
        out["up"] = millis();
        out["heap"] = ESP.getFreeHeap();
        out["minHeap"] = ESP.getMinFreeHeap();
        out["loops"] = timing.loops;
        out["maxLoopUs"] = timing.maxLoopUs;
        out["maxPaintUs"] = timing.maxPaintUs;
        out["linked"] = v.connected;
        out["total"] = v.total;
        out["cpu"] = v.stats.cpu;
        out["mic"] = v.audio.mic;
        out["page"] = app.page();
        out["alert"] = v.alerting;
        out["vol"] = v.volume;
        out["led"] = app.ledLit();
        out["light"] = ledcRead(board::kBacklight);
        out["playing"] = chime.playing();
        out["amp"] = board::kAmpEnable < 0 ? -1 : digitalRead(board::kAmpEnable);
        out["chimes"] = timing.chimesAsked;
        out["tones"] = timing.tonesAsked;
        out["hotTones"] = timing.hotAsked;
        out["id04"] = lcd.id04();
        out["idD3"] = lcd.idD3();
        out["rot"] = lcd.getRotation();
        out["w"] = lcd.width();
        out["h"] = lcd.height();
        timing.loops = timing.maxLoopUs = timing.maxPaintUs = 0;
    }
    String text;
    serializeJson(out, text);
    outbox.send(text.c_str());
    return true;
}
