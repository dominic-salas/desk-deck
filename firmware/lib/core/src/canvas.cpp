#include "canvas.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace deck {

uint16_t blend(uint16_t under, uint16_t over, int a) {
    int r = (((under >> 11) * (15 - a)) + ((over >> 11) * a) + 7) / 15;
    int g = ((((under >> 5) & 63) * (15 - a)) + (((over >> 5) & 63) * a) + 7) / 15;
    int b = (((under & 31) * (15 - a)) + ((over & 31) * a) + 7) / 15;
    return uint16_t(r << 11 | g << 5 | b);
}

void Canvas::restrictTo(const Rect& r) {
    int x0 = r.x > area.x ? r.x : area.x, y0 = r.y > area.y ? r.y : area.y;
    int x1 = r.x + r.w < area.x + area.w ? r.x + r.w : area.x + area.w;
    int y1 = r.y + r.h < area.y + area.h ? r.y + r.h : area.y + area.h;
    clip = {int16_t(x0), int16_t(y0), int16_t(x1 > x0 ? x1 - x0 : 0), int16_t(y1 > y0 ? y1 - y0 : 0)};
}

void Canvas::put(int x, int y, uint16_t c, int a) {
    x += ox;
    if (x < clip.x || y < clip.y || x >= clip.x + clip.w || y >= clip.y + clip.h) return;
    uint16_t& p = px[size_t(y - area.y) * area.w + (x - area.x)];
    p = a >= 15 ? c : blend(p, c, a);
}

void Canvas::fill(int x, int y, int w, int h, uint16_t c) {
    x += ox;
    int x0 = x > clip.x ? x : clip.x, y0 = y > clip.y ? y : clip.y;
    int x1 = x + w < clip.x + clip.w ? x + w : clip.x + clip.w;
    int y1 = y + h < clip.y + clip.h ? y + h : clip.y + clip.h;
    for (int j = y0; j < y1; ++j) {
        uint16_t* p = px + size_t(j - area.y) * area.w + (x0 - area.x);
        for (int i = x0; i < x1; ++i) *p++ = c;
    }
}

void Canvas::pixelate(const Rect& r, int size) {
    const Rect old = narrow(r.x, r.y, r.w, r.h), in = clip;
    clip = old;
    if (!in.w || !in.h) return;
    const int skip = size > 8 ? 2 : 1;
    for (int top = in.y / size * size; top < in.y + in.h; top += size)
        for (int left = in.x / size * size; left < in.x + in.w; left += size) {
            const int x0 = left > in.x ? left : in.x, y0 = top > in.y ? top : in.y;
            const int x1 = left + size < in.x + in.w ? left + size : in.x + in.w;
            const int y1 = top + size < in.y + in.h ? top + size : in.y + in.h;
            uint32_t red = 0, green = 0, blue = 0, count = 0;
            for (int y = y0; y < y1; y += skip) {
                const uint16_t* p = px + size_t(y - area.y) * area.w + (x0 - area.x);
                for (int x = x0; x < x1; x += skip, p += skip, ++count)
                    red += *p >> 11, green += (*p >> 5) & 63, blue += *p & 31;
            }
            const uint16_t mean = uint16_t(red / count << 11 | green / count << 5 | blue / count);
            for (int y = y0; y < y1; ++y) {
                uint16_t* p = px + size_t(y - area.y) * area.w + (x0 - area.x);
                for (int x = x0; x < x1; ++x) *p++ = mean;
            }
        }
}

Rect Canvas::narrow(int x, int y, int w, int h) {
    Rect old = clip;
    x += ox;
    int x0 = x > old.x ? x : old.x, y0 = y > old.y ? y : old.y;
    int x1 = x + w < old.x + old.w ? x + w : old.x + old.w;
    int y1 = y + h < old.y + old.h ? y + h : old.y + old.h;
    clip = {int16_t(x0), int16_t(y0), int16_t(x1 > x0 ? x1 - x0 : 0), int16_t(y1 > y0 ? y1 - y0 : 0)};
    return old;
}

namespace {

float cover(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
int alphaOf(float v) { return int(cover(v) * 15 + 0.5f); }

}  // namespace

void Canvas::roundRect(const Rect& r, int rad, uint16_t fillColour, uint16_t edge) {
    if (!touches(r.x, r.y, r.w, r.h)) return;
    fill(r.x + rad, r.y, r.w - 2 * rad, r.h, edge);
    fill(r.x, r.y + rad, r.w, r.h - 2 * rad, edge);
    fill(r.x + rad, r.y + 1, r.w - 2 * rad, r.h - 2, fillColour);
    fill(r.x + 1, r.y + rad, r.w - 2, r.h - 2 * rad, fillColour);
    for (int j = 0; j < rad; ++j)
        for (int i = 0; i < rad; ++i) {
            float dx = rad - i - 0.5f, dy = rad - j - 0.5f;
            float d = sqrtf(dx * dx + dy * dy);
            int outer = alphaOf(rad - d + 0.5f), inner = alphaOf(rad - 1 - d + 0.5f);
            const int xs[2] = {r.x + i, r.x + r.w - 1 - i}, ys[2] = {r.y + j, r.y + r.h - 1 - j};
            for (int x : xs)
                for (int y : ys) {
                    if (outer) put(x, y, edge, outer);
                    if (inner) put(x, y, fillColour, inner);
                }
        }
}

void Canvas::line(float x0, float y0, float x1, float y1, float width, uint16_t c) {
    float r = width / 2, reach = r + 0.5f;
    int left = int(floorf(fminf(x0, x1) - reach)), right = int(ceilf(fmaxf(x0, x1) + reach));
    int top = int(floorf(fminf(y0, y1) - reach)), bottom = int(ceilf(fmaxf(y0, y1) + reach));
    if (!touches(left, top, right - left + 1, bottom - top + 1)) return;
    // only rows and columns inside the clip are visited
    if (top < clip.y) top = clip.y;
    if (bottom > clip.y + clip.h - 1) bottom = clip.y + clip.h - 1;
    if (left < clip.x - ox) left = clip.x - ox;
    if (right > clip.x + clip.w - 1 - ox) right = clip.x + clip.w - 1 - ox;
    float dx = x1 - x0, dy = y1 - y0, len2 = dx * dx + dy * dy;
    float inverse = len2 > 0 ? 1 / len2 : 0;
    for (int y = top; y <= bottom; ++y) {
        int from = left, to = right;
        if (fabsf(dy) > 0.5f) {  // narrow the row to the neighbourhood of the line
            float at = x0 + dx * (y + 0.5f - y0) / dy;
            float half = reach * sqrtf(len2) / fabsf(dy) + 1;
            if (at - half > from) from = int(at - half);
            if (at + half < to) to = int(at + half);
        }
        for (int x = from; x <= to; ++x) {
            float px_ = x + 0.5f - x0, py = y + 0.5f - y0;
            float t = cover((px_ * dx + py * dy) * inverse);
            float ex = px_ - t * dx, ey = py - t * dy;
            float d2 = ex * ex + ey * ey;
            if (d2 >= reach * reach) continue;
            int a = d2 <= (r - 0.5f) * (r - 0.5f) && r > 0.5f ? 15 : alphaOf(reach - sqrtf(d2));
            if (a) put(x, y, c, a);
        }
    }
}

void Canvas::arc(float cx, float cy, float radius, float thickness, float start, float sweep,
                 uint16_t c) {
    if (sweep <= 0) return;
    float half = thickness / 2, mid = radius - half;
    int left = int(floorf(cx - radius - 1)), right = int(ceilf(cx + radius + 1));
    int top = int(floorf(cy - radius - 1)), bottom = int(ceilf(cy + radius + 1));
    if (!touches(left, top, right - left + 1, bottom - top + 1)) return;
    if (top < clip.y) top = clip.y;
    if (bottom > clip.y + clip.h - 1) bottom = clip.y + clip.h - 1;
    if (left < clip.x - ox) left = clip.x - ox;
    if (right > clip.x + clip.w - 1 - ox) right = clip.x + clip.w - 1 - ox;
    constexpr float kRadians = 0.01745329f;
    float sx = cosf(start * kRadians), sy = sinf(start * kRadians);
    float ex = cosf((start + sweep) * kRadians), ey = sinf((start + sweep) * kRadians);
    float outer = radius + 0.5f, inner = mid - half - 0.5f;
    for (int y = top; y <= bottom; ++y) {
        float py = y + 0.5f - cy;
        for (int x = left; x <= right; ++x) {
            float px_ = x + 0.5f - cx;
            float d2 = px_ * px_ + py * py;
            if (d2 >= outer * outer || (inner > 0 && d2 <= inner * inner)) continue;
            bool inside = sweep >= 360;
            if (!inside) {
                bool afterStart = sx * py - sy * px_ >= 0, beforeEnd = px_ * ey - py * ex >= 0;
                inside = sweep <= 180 ? afterStart && beforeEnd : afterStart || beforeEnd;
            }
            float away;  // distance from the stroke's centre line, round ends included
            if (inside) {
                away = fabsf(sqrtf(d2) - mid);
            } else {
                float ax = px_ - sx * mid, ay = py - sy * mid, bx = px_ - ex * mid, by = py - ey * mid;
                away = sqrtf(fminf(ax * ax + ay * ay, bx * bx + by * by));
            }
            if (int a = alphaOf(half - away + 0.5f)) put(x, y, c, a);
        }
    }
}

void Canvas::mask(int x, int y, int w, int h, const uint8_t* bits, uint16_t c) {
    if (!touches(x, y, w, h)) return;
    int from = clip.x - ox - x, to = clip.x + clip.w - ox - x;
    if (from < 0) from = 0;
    if (to > w) to = w;
    int first = clip.y - y, last = clip.y + clip.h - y;
    if (first < 0) first = 0;
    if (last > h) last = h;
    for (int j = first; j < last; ++j) {
        uint16_t* row = px + size_t(y + j - area.y) * area.w + (x + ox - area.x);
        for (int i = from; i < to; ++i) {
            int n = j * w + i;
            int a = n & 1 ? bits[n / 2] & 15 : bits[n / 2] >> 4;
            if (a) row[i] = a >= 15 ? c : blend(row[i], c, a);
        }
    }
}

namespace {

const Glyph& glyph(const Font& f, char c) {
    unsigned char u = static_cast<unsigned char>(c);
    int i = u == static_cast<unsigned char>(kDegree) ? 95 : u >= 32 && u < 127 ? u - 32 : '?' - 32;
    return f.glyphs[i];
}

int width16(const Font& f, const char* s, size_t n) {
    int w = 0;
    for (size_t i = 0; i < n; ++i) w += glyph(f, s[i]).adv16;
    return w;
}

int drawRun(Canvas& c, const Font& f, int x, int base, const char* text, size_t n, uint16_t colour) {
    int pen = x * 16;
    for (size_t i = 0; i < n; ++i) {
        const Glyph& g = glyph(f, text[i]);
        c.mask((pen + 8) / 16 + g.x, base + g.y, g.w, g.h, f.bits + g.offset, colour);
        pen += g.adv16;
    }
    return (pen + 8) / 16;
}

}  // namespace

int textWidth(const Font& f, const char* s) { return (width16(f, s, strlen(s)) + 8) / 16; }

// Baseline for a CSS-like line box of height lh starting at top.
int textBaseline(const Font& f, int top, int lh) {
    return top + (lh - (f.ascent + f.descent)) / 2 + f.ascent;
}

int drawText(Canvas& c, const Font& f, int x, int base, const char* s, uint16_t colour) {
    return drawRun(c, f, x, base, s, strlen(s), colour);
}

void drawTextCentred(Canvas& c, const Font& f, int cx, int base, const char* s, uint16_t colour) {
    drawText(c, f, cx - textWidth(f, s) / 2, base, s, colour);
}

void drawTextFitted(Canvas& c, const Font& f, int x, int base, const char* text, int maxW,
                    uint16_t colour) {
    size_t n = strlen(text);
    if (width16(f, text, n) <= maxW * 16) {
        drawText(c, f, x, base, text, colour);
        return;
    }
    int room = maxW * 16 - width16(f, "..", 2);
    while (n > 0 && (width16(f, text, n) > room || text[n - 1] == ' ')) --n;
    int end = drawRun(c, f, x, base, text, n, colour);
    drawText(c, f, end, base, "..", colour);
}

int wrapText(const Font& f, const char* text, int maxW, char* first, char* second, size_t cap) {
    size_t n = strlen(text);
    size_t fit = n;
    while (fit > 1 && width16(f, text, fit) > maxW * 16) --fit;
    size_t cut = fit;
    if (fit < n) {
        while (cut > 0 && text[cut] != ' ') --cut;
        if (cut == 0) cut = fit;
    }
    snprintf(first, cap, "%.*s", int(cut), text);
    const char* rest = text + cut;
    while (*rest == ' ') ++rest;
    snprintf(second, cap, "%s", rest);
    return *second ? 2 : 1;
}

}  // namespace deck
