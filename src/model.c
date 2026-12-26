#include "model.h"

#include "hot.h"

#include <stddef.h>
#include <string.h>

#define REC_MODEL 0x3CU
#define REC_MODEL_LEN 20U

// What follows "HDS2" on each, before the optional S and the end ("HDS2-25-2S_1", "HDS242S_1", "HDS2202S_LS")
static const struct {
    const char *tail, *digits, *end;
    enum model_board board;
} boards[] = {{"-25-2", "25", "_1", BOARD_HDS25}, {"-25", "25", "_1", BOARD_HDS25}, {"42", "242", "_1", BOARD_HDS25},
              {"52", "252", "_1", BOARD_HDS25},   {"72", "272", "_1", BOARD_HDS25}, {"202", "2202", "_LS", BOARD_LS200},
              {"102", "2102", "_LS", BOARD_LS100}};

static void set_name(struct model *m, const char *digits) {
    char *p = m->name;
    memcpy(p, "HDS", 3);
    p += 3;
    while (*digits) *p++ = *digits++;
    if (m->gen) *p++ = 'S';
    *p = 0;
}

SLOW void model_parse(const uint8_t *rec, struct model *m) {
    char s[REC_MODEL_LEN + 1];
    memcpy(s, rec + REC_MODEL, REC_MODEL_LEN);
    s[REC_MODEL_LEN] = 0;
    if (memcmp(s, "HDS2", 4) == 0) {
        for (size_t i = 0; i < sizeof boards / sizeof boards[0]; i++) {
            size_t n = strlen(boards[i].tail);
            if (strncmp(s + 4, boards[i].tail, n) != 0) continue;
            const char *rest = s + 4 + n;
            bool gen = *rest == 'S';
            if (strcmp(rest + gen, boards[i].end) != 0) continue;
            m->known = true;
            m->board = boards[i].board;
            m->gen = gen;
            set_name(m, boards[i].digits);
            return;
        }
    }
    m->known = false;
    m->board = BOARD_HDS25;
    m->gen = true;
    set_name(m, "25");
}

SLOW bool model_takes_image(const struct model *m) { return m->known && m->board != BOARD_LS100; }
