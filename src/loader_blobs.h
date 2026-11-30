// The loader this image carries, linked for slot A and for slot B (generated at build time by tools/mkslots.py)
#ifndef LOADER_BLOBS_H
#define LOADER_BLOBS_H

#include <stdint.h>

extern const uint8_t loader_blob_a[], loader_blob_b[];
extern const uint32_t loader_blob_a_len, loader_blob_b_len;

#endif
