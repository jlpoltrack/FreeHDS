// slots.c judged with layout V2's 48 KB slots (layout.h V2_SLOT_SIZE) under other names (slots_v2.h): the judgement of a
// V2 stage 0 from the same source. The slot addresses and APP_MAX follow SLOT_SIZE, so redefining it is enough.
#include "layout.h"
#undef SLOT_SIZE
#define SLOT_SIZE V2_SLOT_SIZE
#define slots_vectors_ok v2_slots_vectors_ok
#define slots_image_ok v2_slots_image_ok
#define slots_make_header v2_slots_make_header
#define slots_scan v2_slots_scan
#define slots_app_ok v2_slots_app_ok
#define slots_stage0_version v2_slots_stage0_version
#define slots_pick v2_slots_pick
#define slots_boot_target v2_slots_boot_target
#include "../slots.c"

_Static_assert(SLOT_A_BASE == V2_SLOT_A_BASE && SLOT_B_BASE == V2_SLOT_B_BASE && APP_MAX == V2_APP_MAX, "V2's slots");
