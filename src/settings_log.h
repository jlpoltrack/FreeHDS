// Append-only log of versioned, CRC-checked records across two flash pages (docs/internals.md "Settings
// storage"). Hardware-free: flash goes through the ops below (flash.c on the scope, a fake in tests/test_settings_log.c).
// Record: magic, sequence, version, length, payload padded to 4 bytes, CRC-32 of all before it. The valid record
// with the highest sequence wins. A full or damaged page: the new record goes to the other page (erased first if
// needed), then the old page is erased. A power cut at any point leaves the previous record readable.
#ifndef SETTINGS_LOG_H
#define SETTINGS_LOG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SLOG_MAGIC 0x5453534FU  // "OSST"
#define SLOG_HEADER 12U         // magic, sequence, version, length
#define SLOG_MAX 128U           // payload bytes at most

struct slog_flash {
    const uint8_t *mem;  // both pages as the CPU reads them, page 0 first
    uint32_t addr;       // flash address of page 0, passed to erase and program
    uint32_t page;       // bytes per page
    bool (*erase)(uint32_t addr);                              // one page, verified
    bool (*program)(uint32_t addr, const void *data, size_t n);  // half-words onto erased flash, verified
};

// The newest valid record's payload into OUT if it has VERSION and LEN; false otherwise (none, or another
// version or size: the caller's defaults apply)
bool slog_read(const struct slog_flash *f, uint16_t version, void *out, uint16_t len);
// Appends a record; false if nothing could be written (the previous record still stands)
bool slog_write(const struct slog_flash *f, uint16_t version, const void *data, uint16_t len);
// True when the next write of LEN bytes will erase a page (up to 800 ms each on the GD32F303)
bool slog_write_erases(const struct slog_flash *f, uint16_t len);

#endif
