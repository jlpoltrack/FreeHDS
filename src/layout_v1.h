// The frozen flash layout of the first install (V1): loader slots A and B right after stage 0, then the main image and
// the two settings pages. Kept for the migration image (docs/plan-layout.md: M is linked at V1_APP_BASE and reads the
// old settings pages), for the host tests that judge an old flash image, and for the tools that talk to an old
// loader. Never edited: V1 units exist until the migration is done. layout.h selects it as the layout with LAYOUT_V1.
#ifndef LAYOUT_V1_H
#define LAYOUT_V1_H

#define V1_STAGE0_BASE UL(0x0800C800)
#define V1_SLOT_SIZE UL(0xC000)
#define V1_SLOT_A_BASE UL(0x0800D000)
#define V1_SLOT_B_BASE UL(0x08019000)
#define V1_APP_BASE UL(0x08025000)       // the main image: where an old loader starts it, and where M is linked
#define V1_SETTINGS_BASE UL(0x0807B800)  // two pages of settings records, the end of the main image
#define V1_SETTINGS_PAGES UL(2)
#define V1_COMMIT_PAGE UL(0x0807C800)    // the same page in V2
#define V1_APP_MAX (V1_SETTINGS_BASE - V1_APP_BASE)
#define V1_LOADER_VERSION 6              // the last loader of that layout

#endif
