// A fixed pseudo-random scene of text (fonts, scales, zooms, clips, boxes) drawn with whichever gfx.c is linked;
// writes the frame, the dirty rows and the returned x positions to a file. test_gfx_fast.py runs it for the
// reference gfx.c and for the one built with GFX_FAST and compares the files byte for byte.
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "ui/fonts.h"
#include "ui/gfx.h"

static uint32_t rng = 12345;
static unsigned rnd(unsigned n) {
    rng = rng * 1664525U + 1013904223U;
    return (rng >> 8) % n;
}

static void text_for(const gfx_font_t *f, char *out, int n) {
    for (int i = 0; i < n; i++) {
        if (f->chars) {
            out[i] = f->chars[rnd((unsigned)strlen(f->chars))];
        } else {
            unsigned r = rnd(100);
            out[i] = r < 85 ? (char)(0x20 + rnd(0x5F)) : (char)(0x80 + rnd(f->extra));
        }
    }
    out[n] = 0;
}

int main(int argc, char **argv) {
    static uint8_t frame[GFX_FRAME_BYTES];
    if (argc < 2) return 2;
    gfx_init(frame);
    const gfx_font_t *fonts[3] = {&font_small, &font_medium, &font_large};
    static const int zn[] = {1, 3, 2, 1, 5, 2, 1, 4}, zd[] = {1, 2, 3, 2, 4, 1, 3, 3};
    FILE *out = fopen(argv[1], "wb");
    if (!out) return 2;
    for (int i = 0; i < 3000; i++) {
        if (i % 97 == 0) {
            gfx_clip_reset();
            gfx_clear((uint8_t)rnd(16));
            gfx_dirty_clear();
        }
        if (rnd(4) == 0) gfx_clip((int)rnd(340) - 10, (int)rnd(260) - 10, (int)rnd(200) + 1, (int)rnd(120) + 1);
        else if (rnd(6) == 0) gfx_clip_reset();
        const gfx_font_t *f = fonts[rnd(10) == 0 ? 2 : rnd(2)];
        char s[24];
        text_for(f, s, f == &font_large ? 1 + (int)rnd(5) : 1 + (int)rnd(12));
        int x = (int)rnd(380) - 40, y = (int)rnd(300) - 50;
        uint8_t c = (uint8_t)rnd(32);  // above 15 too: masked
        int ret;
        switch (rnd(6)) {
        case 0: ret = gfx_text(x, y, s, f, c); break;
        case 1: ret = gfx_text_scaled(x, y, s, f, c, 1 + (int)rnd(3)); break;
        case 2: {
            unsigned k = rnd(8);
            ret = gfx_text_zoom(x, y, s, f, c, zn[k], zd[k]);
            break;
        }
        case 3: {
            unsigned k = rnd(8), m = rnd(8);
            ret = gfx_text_zoom_xy(x, y, s, f, c, zn[k], zd[k], zn[m], zd[m]);
            break;
        }
        case 4: ret = gfx_text_box(x, y, (int)rnd(120), (int)rnd(40), s, f, c, (int)rnd(3)); break;
        default: ret = gfx_text(x, y, s, f, c); break;
        }
        fwrite(&ret, sizeof ret, 1, out);
        if (i % 50 == 49) {
            fwrite(frame, 1, sizeof frame, out);
            for (int r = 0; r < GFX_H; r++) fputc(gfx_row_dirty(r), out);
        }
    }
    fwrite(frame, 1, sizeof frame, out);
    for (int r = 0; r < GFX_H; r++) fputc(gfx_row_dirty(r), out);
    fclose(out);
    return 0;
}
