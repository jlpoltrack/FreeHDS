// Deep-memory read: the whole acquisition record of one channel, as stock's CSV export reads it (08023F00).
// Sequence and evidence: Tools-Bench hds25s/docs/fpga-registers.md, "Whole record". Not in stock's SCPI.
#ifndef DEEPREAD_H
#define DEEPREAD_H

#include <stdbool.h>
#include <stdint.h>

#define DEEP_LEN 8000U   // values per channel: stock's 8K record (reg 0x1A, table 08046A9C)
#define DEEP_BLOCK 600U  // stock's block (0803EFCC caps each at 0x258); two discarded reads before each
#define DEEP_TIMEOUT_MS 1000U  // per ready flag (0x4E, 0x3B), as stock's 080237F0

struct deep_info {
    uint32_t reads, timeouts;  // records read, given up
    uint32_t mode_wait_ms, ready_wait_ms;  // last waits for 0x4E and 0x3B
    uint16_t block;            // values per block (DEEP_BLOCK unless changed for a hardware check)
    bool stopped_for_pair;     // the last pair read stopped a running acquisition and restarted it
};

// n (<= DEEP_LEN) values of CH1 or CH2, signed counts (25 per division, as the screen readout).
// Returns n, or -1 if a ready flag didn't come; the acquisition setup is restored either way.
int deep_read(int ch, int8_t *dst, unsigned n);

// Before reading both channels of one record: stops a running acquisition (true if it did), so both
// reads see the same record. deep_resume(true) restarts it.
bool deep_hold(void);
void deep_resume(bool was_running);

bool deep_set_block(unsigned n);  // 1 .. DEEP_LEN: to test whether stock's discarded reads drop samples
void deep_info(struct deep_info *i);

// The one record buffer (DEEP_LEN bytes), shared by the SCPI reply and the decoders' raw input
int8_t *deep_buffer(void);

#endif
