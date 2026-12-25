// Drawing into an RGB565 window of the screen, clipped, with an x offset so that
// a page can be painted wherever it currently is.
#pragma once
#include <stddef.h>

#include "assets.h"
#include "layout.h"

namespace deck {

uint16_t blend(uint16_t under, uint16_t over, int alpha);  // alpha 0..15

struct Canvas {
    uint16_t* px;
    Rect area;     // the screen rectangle the buffer holds
    int ox = 0;    // added to every x given to the drawing calls
    Rect clip;     // screen rectangle that may be written, inside area

    Canvas(uint16_t* pixels, const Rect& a) : px(pixels), area(a), clip(a) {}
    // Limits drawing to where the given screen rectangle overlaps the buffer.
    void restrictTo(const Rect& r);
    // Narrows the current clip to a box in drawing coordinates; returns the old clip.
    Rect narrow(int x, int y, int w, int h);

    bool touches(int x, int y, int w, int h) const {
        x += ox;
        return x < clip.x + clip.w && x + w > clip.x && y < clip.y + clip.h && y + h > clip.y;
    }
    void put(int x, int y, uint16_t c, int alpha = 15);
    void fill(int x, int y, int w, int h, uint16_t c);
    // Anti-aliased rounded box with a 1 px border in the edge colour.
    void roundRect(const Rect& r, int radius, uint16_t fill, uint16_t edge);
    void box(const Rect& r, uint16_t fill, uint16_t edge) { roundRect(r, 3, fill, edge); }
    // Round-capped, anti-aliased.
    void line(float x0, float y0, float x1, float y1, float width, uint16_t c);
    // Degrees from 3 o'clock, clockwise. radius is the outer edge.
    void arc(float cx, float cy, float radius, float thickness, float start, float sweep,
             uint16_t c);
    void mask(int x, int y, int w, int h, const uint8_t* bits, uint16_t c);  // 4-bit alpha
    // Turns a box of what is drawn into squares, each the average of what it covers.
    // They are counted from the corner of the screen, so strips of 32 pixels fit together.
    void pixelate(const Rect& r, int size);
};

// Text. x is where the pen starts, base the baseline; all return in pixels.
int textWidth(const Font& f, const char* s);
int textBaseline(const Font& f, int top, int lineHeight);
int drawText(Canvas& c, const Font& f, int x, int base, const char* s, uint16_t colour);
void drawTextCentred(Canvas& c, const Font& f, int cx, int base, const char* s, uint16_t colour);
// Text that does not fit ends in "..".
void drawTextFitted(Canvas& c, const Font& f, int x, int base, const char* s, int maxWidth,
                    uint16_t colour);
// Splits into at most two lines, at a space when there is one. Returns lines used.
int wrapText(const Font& f, const char* s, int maxWidth, char* first, char* second, size_t cap);

}  // namespace deck
