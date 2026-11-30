#include "settings_import.h"

#include <string.h>

bool settings_store_is_ring(enum store_src src) {
    return src == STORE_RING || src == STORE_IMPORTED || src == STORE_RING_EMPTY;
}

bool settings_store_import_done(enum store_src src) { return settings_store_is_ring(src); }

const char *settings_store_text(enum store_src src) {
    switch (src) {
    case STORE_RING: return "data flash ring";
    case STORE_IMPORTED: return "data flash ring (imported from the internal pages)";
    case STORE_RING_EMPTY: return "data flash ring (empty)";
    case STORE_INTERNAL_NO_SPI: return "internal pages (data flash unusable)";
    case STORE_INTERNAL_IMPORT: return "internal pages (import to the data flash failed)";
    case STORE_NONE: return "none (data flash unusable, nothing is kept)";
    }
    return "?";
}

// The newest internal record goes into the ring byte for byte (version, length, payload: the trims, the MCU
// temperature offset and any block a newer build added), and only a read-back that matches lets the ring take over.
// A cut anywhere leaves the ring without a valid record (the next boot imports again) or with the whole copy; the
// internal pages are only read.
void settings_pick_store(const struct slog_flash *spi, const struct slog_flash *internal, struct settings_store *out) {
    out->log = internal;
    out->src = internal ? STORE_INTERNAL_NO_SPI : STORE_NONE;
    if (!spi) return;
    uint8_t cur[SLOG_MAX], old[SLOG_MAX];
    uint16_t cur_ver, cur_len, old_ver, old_len;
    out->log = spi;
    if (slog_read_newest(spi, &cur_ver, cur, sizeof cur, &cur_len)) {
        out->src = STORE_RING;
        return;
    }
    if (!internal || !slog_read_newest(internal, &old_ver, old, sizeof old, &old_len)) {
        out->src = STORE_RING_EMPTY;
        return;
    }
    if (slog_write(spi, old_ver, old, old_len) && slog_read_newest(spi, &cur_ver, cur, sizeof cur, &cur_len) &&
        cur_ver == old_ver && cur_len == old_len && memcmp(cur, old, old_len) == 0) {
        out->src = STORE_IMPORTED;
        return;
    }
    out->log = internal;
    out->src = STORE_INTERNAL_IMPORT;
}
