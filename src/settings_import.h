// Which log holds the settings at boot, and the one-time copy of the internal pages into the data flash's ring
// (docs/plan-layout.md 5.4). Hardware-free: tests/test_settings_import.c cuts the power at every step of it.
#ifndef SETTINGS_IMPORT_H
#define SETTINGS_IMPORT_H

#include <stdbool.h>

#include "settings_log.h"

enum store_src {
    STORE_RING,             // the ring already held a valid record
    STORE_IMPORTED,         // the ring was empty: the newest internal record was copied into it and read back equal
    STORE_RING_EMPTY,       // the ring and the internal pages hold no record: defaults, the ring takes the first save
    STORE_INTERNAL_NO_SPI,  // the data flash is not usable: the internal pages as before C1
    STORE_INTERNAL_IMPORT,  // the copy failed or did not read back equal: the internal pages, the ring left as it is
    STORE_NONE,             // no data flash and no internal pages (layout V2): defaults, nothing is kept
};

struct settings_store {
    const struct slog_flash *log;  // read and written from here on
    enum store_src src;
};

// SPI is NULL when the data flash did not pass its gate; INTERNAL is NULL in layout V2, where the internal pages are
// gone (only the migration image has them, read-only). The internal log is never written here.
void settings_pick_store(const struct slog_flash *spi, const struct slog_flash *internal, struct settings_store *out);
bool settings_store_is_ring(enum store_src src);
// The settings are in the ring and nothing valid is left only in the internal pages: the ring holds the record the
// internal pages' newest one became (or there was none), so overwriting those pages loses nothing
bool settings_store_import_done(enum store_src src);
const char *settings_store_text(enum store_src src);

#endif
