#include "gfx.h"

#include <string.h>

// Palette chosen for the UI (docs/internals.md "UI toolkit"); C2, C3 and C7 are stock's, as the FPGA layer uses them
const uint16_t gfx_palette[13] = {
    0x0884, 0x1927, 0xFF20, 0x6E3E, 0x228F, 0xE75E, 0x8CD6,
    0x4A69, 0xFC87, 0x4EF0, 0xEA28, 0xA45F, 0xF396,
};

static uint8_t *fb;
static gfx_rect_t clip = {0, 0, GFX_W - 1, GFX_H - 1};
static uint8_t dirty[(GFX_H + 7) / 8];

uint16_t gfx_rgb565(uint8_t value) {
    value &= 0x0F;
    return value == UI_WHITE ? 0xFFFF : value >= UI_BG ? gfx_palette[value - UI_BG] : 0x0000;
}

static void mark(int y0, int y1) {
    for (int y = y0; y <= y1; y++) {
        dirty[y >> 3] |= (uint8_t)(1U << (y & 7));
    }
}

void gfx_init(uint8_t *frame) {
    fb = frame;
    gfx_clip_reset();
    gfx_dirty_all();
}

uint8_t *gfx_frame(void) { return fb; }

void gfx_clip_reset(void) {
    clip = (gfx_rect_t){0, 0, GFX_W - 1, GFX_H - 1};
}

void gfx_clip(int x, int y, int w, int h) {
    int x1 = x + w - 1, y1 = y + h - 1;
    clip.x0 = (int16_t)(x < 0 ? 0 : x);
    clip.y0 = (int16_t)(y < 0 ? 0 : y);
    clip.x1 = (int16_t)(x1 >= GFX_W ? GFX_W - 1 : x1);
    clip.y1 = (int16_t)(y1 >= GFX_H ? GFX_H - 1 : y1);
}

gfx_rect_t gfx_clip_get(void) { return clip; }
void gfx_clip_set(gfx_rect_t r) { clip = r; }

static inline void put(int x, int y, uint8_t c) {
    uint8_t *p = &fb[(y * GFX_W + x) >> 1];
    *p = (x & 1) ? (uint8_t)((*p & 0xF0) | c) : (uint8_t)((*p & 0x0F) | (c << 4));
}

void gfx_clear(uint8_t c) {
    c &= 0x0F;
    memset(fb, (c << 4) | c, GFX_FRAME_BYTES);
    gfx_dirty_all();
}

void gfx_pixel(int x, int y, uint8_t c) {
    if (x < clip.x0 || x > clip.x1 || y < clip.y0 || y > clip.y1) {
        return;
    }
    put(x, y, c & 0x0F);
    mark(y, y);
}

uint8_t gfx_get(int x, int y) {
    if (x < 0 || y < 0 || x >= GFX_W || y >= GFX_H) {
        return 0;
    }
    uint8_t b = fb[(y * GFX_W + x) >> 1];
    return (x & 1) ? (b & 0x0F) : (b >> 4);
}

// One row, already clipped: odd first and even last pixels by nibble, the rest by bytes
static void span(int x0, int x1, int y, uint8_t c) {
    if (x0 & 1) {
        put(x0++, y, c);
    }
    if (x0 <= x1 && !(x1 & 1)) {
        put(x1--, y, c);
    }
    if (x0 < x1) {
        memset(&fb[(y * GFX_W + x0) >> 1], (c << 4) | c, (size_t)(x1 - x0 + 1) >> 1);
    }
}

void gfx_fill(int x, int y, int w, int h, uint8_t c) {
    int x0 = x < clip.x0 ? clip.x0 : x, x1 = x + w - 1 > clip.x1 ? clip.x1 : x + w - 1;
    int y0 = y < clip.y0 ? clip.y0 : y, y1 = y + h - 1 > clip.y1 ? clip.y1 : y + h - 1;
    if (x0 > x1 || y0 > y1) {
        return;
    }
    for (int j = y0; j <= y1; j++) {
        span(x0, x1, j, c & 0x0F);
    }
    mark(y0, y1);
}

void gfx_hline(int x, int y, int w, uint8_t c) { gfx_fill(x, y, w, 1, c); }

void gfx_vline(int x, int y, int h, uint8_t c) {
    if (x < clip.x0 || x > clip.x1) {
        return;
    }
    int y0 = y < clip.y0 ? clip.y0 : y, y1 = y + h - 1 > clip.y1 ? clip.y1 : y + h - 1;
    for (int j = y0; j <= y1; j++) {
        put(x, j, c & 0x0F);
    }
    if (y0 <= y1) {
        mark(y0, y1);
    }
}

void gfx_line(int x0, int y0, int x1, int y1, uint8_t c) {
    if (y0 == y1) {
        gfx_hline(x0 < x1 ? x0 : x1, y0, (x0 < x1 ? x1 - x0 : x0 - x1) + 1, c);
        return;
    }
    if (x0 == x1) {
        gfx_vline(x0, y0 < y1 ? y0 : y1, (y0 < y1 ? y1 - y0 : y0 - y1) + 1, c);
        return;
    }
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        gfx_pixel(x0, y0, c);
        if (x0 == x1 && y0 == y1) {
            break;
        }
        int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

void gfx_rect(int x, int y, int w, int h, uint8_t c) {
    if (w <= 0 || h <= 0) {
        return;
    }
    gfx_hline(x, y, w, c);
    gfx_hline(x, y + h - 1, w, c);
    gfx_vline(x, y + 1, h - 2, c);
    gfx_vline(x + w - 1, y + 1, h - 2, c);
}

void gfx_round_fill(int x, int y, int w, int h, uint8_t c) {
    if (w < 3 || h < 3) {
        gfx_fill(x, y, w, h, c);
        return;
    }
    gfx_fill(x + 1, y, w - 2, 1, c);
    gfx_fill(x, y + 1, w, h - 2, c);
    gfx_fill(x + 1, y + h - 1, w - 2, 1, c);
}

void gfx_hdots(int x, int y, int w, int step, uint8_t c) {
    for (int i = 0; i < w; i += step) {
        gfx_pixel(x + i, y, c);
    }
}

// Glyph index in the font, or -1
static int glyph(const gfx_font_t *f, char ch) {
    unsigned u = (unsigned char)ch;
    if (f->chars) {
        for (int i = 0; f->chars[i]; i++) {
            if ((unsigned char)f->chars[i] == u) {
                return i;
            }
        }
        return -1;
    }
    if (u >= 0x20 && u <= 0x7E) {
        return (int)(u - 0x20);
    }
    if (u >= 0x80 && u < 0x80U + f->extra) {
        return (int)(u - 0x80 + 95);
    }
    return -1;
}

int gfx_char_width(char ch, const gfx_font_t *f) {
    int g = glyph(f, ch);
    if (g < 0) {
        g = glyph(f, ' ');
    }
    int w = g < 0 ? f->width : f->widths ? f->widths[g] : f->width;
    return w + f->spacing;
}

int gfx_text_width(const char *s, const gfx_font_t *f) {
    int w = 0;
    for (; *s; s++) {
        w += gfx_char_width(*s, f);
    }
    return w > 0 ? w - f->spacing : 0;
}

int gfx_text_zoom_xy(int x, int y, const char *s, const gfx_font_t *f, uint8_t c, int xn, int xd, int yn, int yd) {
    for (; *s; s++) {
        int g = glyph(f, *s);
        if (g >= 0) {
            const uint8_t *b = &f->bits[(unsigned)g * f->height * f->row_bytes];
            int gw = f->widths ? f->widths[g] : f->width;
            for (int r = 0; r < f->height; r++, b += f->row_bytes) {
                int y0 = r * yn / yd, y1 = (r + 1) * yn / yd;  // source pixel -> block, edges by rounding down
                for (int col = 0; col < gw; col++) {
                    if (b[col >> 3] & (0x80U >> (col & 7))) {
                        int x0 = col * xn / xd, x1 = (col + 1) * xn / xd;
                        if (xn == xd && yn == yd) {
                            gfx_pixel(x + col, y + r, c);
                        } else {
                            gfx_fill(x + x0, y + y0, x1 - x0, y1 - y0, c);
                        }
                    }
                }
            }
        }
        x += gfx_char_width(*s, f) * xn / xd;
    }
    return x;
}

int gfx_text_zoom(int x, int y, const char *s, const gfx_font_t *f, uint8_t c, int num, int den) {
    return gfx_text_zoom_xy(x, y, s, f, c, num, den, num, den);
}

int gfx_text_scaled(int x, int y, const char *s, const gfx_font_t *f, uint8_t c, int scale) {
    return gfx_text_zoom(x, y, s, f, c, scale, 1);
}

int gfx_text(int x, int y, const char *s, const gfx_font_t *f, uint8_t c) {
    return gfx_text_scaled(x, y, s, f, c, 1);
}

int gfx_text_box(int x, int y, int w, int h, const char *s, const gfx_font_t *f, uint8_t c, int align) {
    int tw = gfx_text_width(s, f);
    int tx = align == GFX_CENTRE ? x + (w - tw) / 2 : align == GFX_RIGHT ? x + w - tw : x;
    if (tw > w) {
        tx = x;  // too long: keep the start, cut the end
    }
    gfx_rect_t old = clip;
    int cx0 = x > old.x0 ? x : old.x0, cy0 = y > old.y0 ? y : old.y0;
    int cx1 = x + w - 1 < old.x1 ? x + w - 1 : old.x1, cy1 = y + h - 1 < old.y1 ? y + h - 1 : old.y1;
    clip = (gfx_rect_t){(int16_t)cx0, (int16_t)cy0, (int16_t)cx1, (int16_t)cy1};
    int end = 0;
    if (cx0 <= cx1 && cy0 <= cy1) {
        end = gfx_text(tx, y + (h - f->height) / 2, s, f, c);
    }
    clip = old;
    return end;
}

bool gfx_row_dirty(int y) {
    return y >= 0 && y < GFX_H && (dirty[y >> 3] & (1U << (y & 7)));
}

bool gfx_dirty_span(int *first, int *last) {
    int a = -1, b = -1;
    for (int y = 0; y < GFX_H; y++) {
        if (gfx_row_dirty(y)) {
            if (a < 0) {
                a = y;
            }
            b = y;
        }
    }
    if (first) {
        *first = a;
    }
    if (last) {
        *last = b;
    }
    return a >= 0;
}

void gfx_dirty_clear(void) { memset(dirty, 0, sizeof dirty); }
void gfx_dirty_all(void) { memset(dirty, 0xFF, sizeof dirty); }

uint64_t gfx_view_hash(const void *view, size_t n) {
    const uint8_t *p = view;
    uint64_t h = 0xCBF29CE484222325ULL;
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x100000001B3ULL;
    return h;
}
