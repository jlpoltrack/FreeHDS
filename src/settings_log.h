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
// As slog_read, whatever the record's length: its first CAP bytes (at most) go to OUT and its stored length to *LEN, so
// a build reads the fields of a shorter record (older build) or a longer one (newer build) that it knows
bool slog_read_any(const struct slog_flash *f, uint16_t version, void *out, uint16_t cap, uint16_t *len);

// A payload is a run of blocks (the first is the core, the rest added by later builds, each only ever appended). A block
// is [previous end, end) of the struct and may have a check of its own.
struct slog_block {
    uint16_t end;
    bool (*valid)(const void *block);  // the block as copied into the struct; NULL: always fine
};
// Fills DST (TOTAL bytes) from DEFAULTS, then replaces each block that lies whole inside the stored LEN bytes of REC
// by the stored one, if its check passes (a failing block keeps its defaults alone). A block past LEN keeps its
// defaults, and bytes of REC past TOTAL are ignored. Returns the blocks taken from REC, or -1 if the first (core)
// block is missing or fails: the caller then uses the defaults for everything.
int slog_merge(void *dst, const void *defaults, uint16_t total, const struct slog_block *blocks, int n, const void *rec,
               uint16_t len);

// The length of the newest valid record if it has VERSION, else 0: which of several record layouts is stored
uint16_t slog_newest_len(const struct slog_flash *f, uint16_t version);

// Appends a record; false if nothing could be written (the previous record still stands)
bool slog_write(const struct slog_flash *f, uint16_t version, const void *data, uint16_t len);
// True when the next write of LEN bytes will erase a page (up to 800 ms each on the GD32F303)
bool slog_write_erases(const struct slog_flash *f, uint16_t len);

#endif
