// Putting the stored FPGA image (gwstore.h) into the FPGA's flash, or stock's image back, with no computer (owner,
// 2026-12-19; docs/gateware.md "Install from the scope"). Hardware-free over fpgaflash.h, whose rules hold here too. Stock's
// image is known by its CRC alone: without it in the golden slot, or in the primary one to copy it from, nothing is
// written. A unit's first install proves the way back before it: stock's image written anew from golden and checked
// (AGENTS.md), remembered in gwstore.h's mark. A cut at any point leaves a slot with stock's image, and the same install
// run again ends well.
#ifndef GWINSTALL_H
#define GWINSTALL_H

#include <stdbool.h>
#include <stdint.h>

#include "gwstore.h"

// CRC-32 of the whole slot (FF_SLOT) with stock's V8 image: the owner's HDS25S and HDS242S, and the HDS272S V8.8.2 package
#define GWI_STOCK_CRC 0xE9967213U
// The HDS2202S board's: the V2.5.1 package's image, and the one HDS2202S's read back (docs/hds2202s.md)
#define GWI_STOCK_CRC_LS 0x8DFE9E1DU
// The HDS2102's, board "_LS": the V4.7.1 package's image, never read from a scope (docs/hds2102.md)
#define GWI_STOCK_CRC_LS100 0x0CCF1CFCU
#define GWI_MAP_VERSION 1  // the register map this firmware drives (scope_hw_fh.c MAP_VERSION)
// An image's header says for which board it is, beside the map: the balls differ, so one board's never goes into the other
#define GWI_BOARD_LS 0x100U
#define GWI_BOARD_LS100 0x200U  // the HDS2102's: no such image is built, and gateware.c refuses all there
#define GWI_STR_(x) #x
#define GWI_STR(x) GWI_STR_(x)
#define GWI_MAP_TEXT "FPGA-MAP:" GWI_STR(GWI_MAP_VERSION)  // in the firmware's file: tools/oscupdate.py

enum gwi_target { GWI_STOCK, GWI_FREEHDS };
enum gwi_state { GWI_IDLE, GWI_BUSY, GWI_DONE, GWI_FAILED };

struct gwi_status {
    enum gwi_state state;
    enum gwi_target target;
    int permille;
    bool lasting;     // FAILED: trying again can't help (no known stock image, or the proof failed)
    const char *msg;  // DONE, FAILED: one line of the box (30 characters at most); else ""
};

// BLOCKED: why nothing may be written now (battery, generator, model), NULL if it may. STOCK_CRC: this board's, above.
// MAP: what an image's header must say (gws_info.version), GWI_MAP_VERSION and the board
void gwi_init(const char *(*blocked)(void), uint32_t stock_crc, uint32_t map);
bool gwi_fits(const struct gws_info *i);   // the stored image is for this board and this firmware's map
const char *gwi_start(enum gwi_target t);  // NULL: started; else why not
bool gwi_active(void);
void gwi_status(struct gwi_status *st);
void gwi_poll(void);                       // every main-loop pass, after ff_poll

#endif
