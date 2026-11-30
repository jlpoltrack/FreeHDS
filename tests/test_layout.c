// The relationships the migration relies on (docs/plan-layout.md 2.1, 6): compile-time checks of layout.h and
// layout_v1.h, so a change of either one that breaks the migration fails the build of this test.
#include <stdio.h>

#include "layout.h"

// V2 geometry
_Static_assert(APP_BASE == STAGE0_BASE + STAGE0_SIZE, "the main image follows stage 0");
_Static_assert(APP_BASE + APP_MAX == SLOT_A_BASE, "the main image ends at slot A'");
_Static_assert(SLOT_A_BASE + SLOT_SIZE == SLOT_B_BASE && SLOT_B_BASE + SLOT_SIZE == COMMIT_PAGE, "A', B', the commit page");
_Static_assert(COMMIT_PAGE + FLASH_PAGE == FLASH_END, "the per-unit pages follow the commit page");
_Static_assert(SLOT_A_BASE == 0x08064800U && SLOT_B_BASE == 0x08070800U && APP_MAX == 0x57800U, "the plan's addresses");
_Static_assert(SLOT_HEADER_OFF + FLASH_PAGE == SLOT_SIZE, "the header page is the slot's last");
_Static_assert(STAGE0_TAG_OFF + sizeof(struct stage0_tag) <= STAGE0_SIZE, "the tag sits inside the stage 0 page");
_Static_assert(STAGE0_TAG_OFF % 16 == 0, "the tag is aligned");
// V1 as frozen
_Static_assert(V1_STAGE0_BASE == STAGE0_BASE, "stage 0 stays where Owon's bootloader jumps");
_Static_assert(V1_SLOT_A_BASE == V1_STAGE0_BASE + FLASH_PAGE && V1_SLOT_B_BASE == V1_SLOT_A_BASE + V1_SLOT_SIZE &&
                   V1_APP_BASE == V1_SLOT_B_BASE + V1_SLOT_SIZE,
               "V1: stage 0, slot A, slot B, the main image");
_Static_assert(V1_SETTINGS_BASE + V1_SETTINGS_PAGES * FLASH_PAGE == V1_COMMIT_PAGE, "V1: the settings below the commit page");
_Static_assert(V1_COMMIT_PAGE == COMMIT_PAGE, "the commit page is shared: the loader's and stage 0's code stay as they are");
_Static_assert(V1_APP_MAX == 0x56800U, "V1's room for the main image");
// The migration: M is linked at the V1 address and ends below slot A' (254 KB), so an old loader installs it and the V2
// slots can be written under it; the new main image N overlaps exactly the old slots and the old main image
_Static_assert(V1_APP_BASE + (SLOT_A_BASE - V1_APP_BASE) == SLOT_A_BASE && SLOT_A_BASE - V1_APP_BASE == 0x3F800U,
               "M's room is 254 KB");
_Static_assert(SLOT_A_BASE - V1_APP_BASE < V1_APP_MAX, "the V1 loader takes everything M can be");
_Static_assert(SLOT_A_BASE >= V1_APP_BASE && V1_SETTINGS_BASE >= SLOT_B_BASE, "the old settings pages lie inside slot B'");
_Static_assert(V1_SETTINGS_BASE + V1_SETTINGS_PAGES * FLASH_PAGE <= SLOT_B_BASE + SLOT_SIZE, "both of them");
_Static_assert(V1_SETTINGS_BASE > SLOT_B_BASE && V1_SETTINGS_BASE < SLOT_B_BASE + SLOT_SIZE - FLASH_PAGE,
               "the first old page is in B's image area, the second is its header page");
_Static_assert(V1_SETTINGS_BASE + FLASH_PAGE == SLOT_B_BASE + SLOT_HEADER_OFF, "the second old page is slot B''s header page");
_Static_assert(APP_BASE <= V1_SLOT_A_BASE && APP_BASE + APP_MAX >= V1_APP_BASE + 0x3F800U,
               "N covers the old slots A and B and the room of M");
_Static_assert(V1_SLOT_A_BASE < SLOT_A_BASE && V1_APP_BASE < SLOT_A_BASE, "the V2 slot area is above the old slots and image start");
// the fast flash: N's room starts right after stage 0, the first 256 KB are the code area
_Static_assert(FLASH_ZERO_WAIT_END - APP_BASE == 0x33000U, "204 KB of zero-wait flash from the main image's base");
_Static_assert(LOADER_VERSION_DEFAULT > V1_LOADER_VERSION, "a V2 loader has a newer version than the last V1 one");

int main(void) {
    printf("layout: V2 image %#x-%#x (%u KB), slots A' %#x B' %#x, commit %#x; M at %#x up to %#x (%u KB)\n", APP_BASE,
           APP_BASE + APP_MAX, (unsigned)APP_MAX / 1024U, SLOT_A_BASE, SLOT_B_BASE, COMMIT_PAGE, V1_APP_BASE, SLOT_A_BASE,
           (unsigned)(SLOT_A_BASE - V1_APP_BASE) / 1024U);
    printf("layout V2 constants: OK\n");
    return 0;
}
