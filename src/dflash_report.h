// The text of :DEBug:DFLASH? (docs/scpi.md): the data flash's identity, state, timings and the newest settings record
// of the ring and of the frozen internal pages, as comma-separated key=value pairs.
#ifndef DFLASH_REPORT_H
#define DFLASH_REPORT_H

#include <stddef.h>
#include <stdint.h>

#include "settings_log.h"

#define REPORT_MIN 512U  // BUF: the text (at most about 330 bytes) and, at its end, 128 bytes to read a record into

// STORE: where settings come from now (no commas in it). INTERNAL: the internal pages' log (NULL in layout V2). Returns the length.
size_t dflash_report(char *buf, size_t cap, const char *store, const struct slog_flash *internal, uint32_t sck_hz);

#endif
