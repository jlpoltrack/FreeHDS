// A read-only FAT12 volume made sector by sector: boot sector, both FATs and the root directory are computed from a
// small snapshot of file sizes, file data comes from a callback. No FAT library, nothing is stored or written.
// Hardware-free (tests/test_vfat.c + test_vfat.py read the image back). docs/internals.md "Composite USB".
//
// Fixed geometry, so a changing file list never moves a cluster: one sector a cluster, files at fixed clusters (INFO,
// SETTINGS, LOG, CAL, then 20 regions of 80 clusters for the shots); the chain of a file is as long as its size.
#ifndef VFAT_H
#define VFAT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define VFAT_SECTOR 512U
#define VFAT_SHOTS 20U  // shots.h SHOT_KEEP
#define VFAT_SHOT_CLUSTERS 80U  // 40,960 bytes: a slot's room for the PNG (shots.h) is 40,704
#define VFAT_SHOT_MAX (VFAT_SHOT_CLUSTERS * VFAT_SECTOR)

enum { VFAT_INFO, VFAT_SETTINGS, VFAT_LOG, VFAT_CAL, VFAT_SHOT0, VFAT_FILES = VFAT_SHOT0 + VFAT_SHOTS };

#define VFAT_INFO_SIZE 1024U
#define VFAT_SETTINGS_SIZE 1024U
#define VFAT_LOG_SIZE 2048U
#define VFAT_CAL_SIZE 12288U  // 0x0807D000-0x0807FFFF

// The files of one mount. The four fixed ones always exist; shot i exists when seq[i] is not 0 (its name is
// SHOT<seq mod 10000>.PNG), and may be empty.
struct vfat_snap {
    uint32_t size[VFAT_FILES];
    uint32_t seq[VFAT_SHOTS];
};

// Reads N bytes of file FILE from OFFSET (offset + n <= its size); false: unreadable (a medium error to the host)
typedef bool (*vfat_read_fn)(void *ctx, unsigned file, uint32_t offset, uint8_t *dst, uint32_t n);

void vfat_set(const struct vfat_snap *snap, vfat_read_fn read, void *ctx, uint32_t volume_id);
uint32_t vfat_sectors(void);                          // the volume's size
bool vfat_read_sector(uint32_t lba, uint8_t *out);    // 512 bytes; false: outside, or the data callback failed
bool vfat_file_of(uint32_t lba, unsigned *file);      // the file whose data sector LBA is (for read-ahead and stream keeping)
void vfat_name(const struct vfat_snap *snap, unsigned file, char name[11]);  // 8.3, blank padded

#endif
