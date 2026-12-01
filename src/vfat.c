#include "vfat.h"

#include <string.h>

// Layout: sector 0 boot, FAT 1 and 2 (5 sectors each), the root directory (4 sectors, 64 entries), then the clusters
#define FAT_SECTORS 5U
#define FAT1_LBA 1U
#define FAT2_LBA (FAT1_LBA + FAT_SECTORS)
#define ROOT_LBA (FAT2_LBA + FAT_SECTORS)
#define ROOT_SECTORS 4U
#define DATA_LBA (ROOT_LBA + ROOT_SECTORS)
#define SMALL_CLUSTERS 32U  // INFO 2, SETTINGS 2, LOG 4, CAL 24
#define SHOT_BASE (2U + SMALL_CLUSTERS)
#define LAST_CLUSTER (SHOT_BASE + VFAT_SHOTS * VFAT_SHOT_CLUSTERS - 1U)
#define DATA_CLUSTERS (LAST_CLUSTER - 1U)
#define TOTAL_SECTORS (DATA_LBA + DATA_CLUSTERS)
#define FAT_DATE ((2026U - 1980U) << 9 | 11U << 5 | 30U)  // 2026-11-30: a fixed date, there is no clock

_Static_assert(FAT_SECTORS * VFAT_SECTOR >= (LAST_CLUSTER + 1U) * 3U / 2U + 2U, "the FAT holds every cluster");
_Static_assert(DATA_CLUSTERS < 4085U, "a FAT12 volume has fewer than 4085 clusters");
_Static_assert(VFAT_INFO_SIZE + VFAT_SETTINGS_SIZE + VFAT_LOG_SIZE + VFAT_CAL_SIZE == SMALL_CLUSTERS * VFAT_SECTOR, "fixed files fill their clusters");
_Static_assert(ROOT_SECTORS * 16U >= 1U + 4U + VFAT_SHOTS, "the root directory holds every entry");

static const uint32_t small_base[4] = {2, 4, 6, 10};
static const uint32_t small_size[4] = {VFAT_INFO_SIZE, VFAT_SETTINGS_SIZE, VFAT_LOG_SIZE, VFAT_CAL_SIZE};

static struct {
    const struct vfat_snap *snap;  // kept by pointer: the caller owns it and does not change it while mounted
    vfat_read_fn read;
    void *ctx;
    uint32_t id;
} V;

void vfat_set(const struct vfat_snap *snap, vfat_read_fn read, void *ctx, uint32_t volume_id) {
    V.snap = snap;
    if (read) {
        V.read = read;
        V.ctx = ctx;
    }
    V.id = volume_id;
}

uint32_t vfat_sectors(void) { return TOTAL_SECTORS; }

static uint32_t first_cluster(unsigned f) { return f < 4 ? small_base[f] : SHOT_BASE + (f - VFAT_SHOT0) * VFAT_SHOT_CLUSTERS; }
static bool present(unsigned f) { return f < 4 || V.snap->seq[f - VFAT_SHOT0] != 0; }
static uint32_t size_of(unsigned f) {
    if (f < 4) return small_size[f];
    uint32_t n = V.snap->seq[f - VFAT_SHOT0] ? V.snap->size[f] : 0;
    return n > VFAT_SHOT_MAX ? VFAT_SHOT_MAX : n;
}
static uint32_t clusters_of(unsigned f) { return (size_of(f) + VFAT_SECTOR - 1U) / VFAT_SECTOR; }

// The file a data cluster belongs to, and its index within the file; false for a free cluster
static bool owner_of(uint32_t c, unsigned *f, uint32_t *idx) {
    unsigned g;
    if (c < 2U || c > LAST_CLUSTER) return false;
    if (c < SHOT_BASE) {
        for (g = 0; g < 3 && c >= small_base[g + 1]; g++) {
        }
    } else {
        g = VFAT_SHOT0 + (c - SHOT_BASE) / VFAT_SHOT_CLUSTERS;
    }
    uint32_t i = c - first_cluster(g);
    if (i >= clusters_of(g)) return false;
    *f = g;
    *idx = i;
    return true;
}

static uint32_t fat_entry(uint32_t c) {
    unsigned f;
    uint32_t i;
    if (c == 0) return 0xFF8U;  // media descriptor
    if (c == 1) return 0xFFFU;
    if (!owner_of(c, &f, &i)) return 0;
    return i + 1U == clusters_of(f) ? 0xFFFU : c + 1U;
}

static void fat_sector(uint32_t n, uint8_t *out) {
    for (uint32_t k = 0; k < VFAT_SECTOR; k += 1) {
        uint32_t byte = n * VFAT_SECTOR + k, pair = byte / 3U, e0 = fat_entry(2U * pair), e1 = fat_entry(2U * pair + 1U);
        switch (byte % 3U) {
        case 0: out[k] = (uint8_t)e0; break;
        case 1: out[k] = (uint8_t)(e0 >> 8 | (e1 & 0xFU) << 4); break;
        default: out[k] = (uint8_t)(e1 >> 4); break;
        }
    }
}

static void wr16(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}
static void wr32(uint8_t *p, uint32_t v) {
    wr16(p, v);
    wr16(p + 2, v >> 16);
}

void vfat_name(const struct vfat_snap *snap, unsigned file, char name[11]) {
    static const char fixed[4][11] = {{'I', 'N', 'F', 'O', ' ', ' ', ' ', ' ', 'T', 'X', 'T'},
                                      {'S', 'E', 'T', 'T', 'I', 'N', 'G', 'S', 'T', 'X', 'T'},
                                      {'L', 'O', 'G', ' ', ' ', ' ', ' ', ' ', 'T', 'X', 'T'},
                                      {'C', 'A', 'L', ' ', ' ', ' ', ' ', ' ', 'B', 'I', 'N'}};
    if (file < 4) {
        memcpy(name, fixed[file], 11);
        return;
    }
    uint32_t n = snap->seq[file - VFAT_SHOT0] % 10000U;
    memcpy(name, "SHOT0000PNG", 11);
    for (int i = 7; i >= 4; i--) {
        name[i] = (char)('0' + n % 10U);
        n /= 10U;
    }
}

static void dir_entry(uint8_t *e, const char name[11], unsigned attr, uint32_t cluster, uint32_t size) {
    memset(e, 0, 32);
    memcpy(e, name, 11);
    e[11] = (uint8_t)attr;
    wr16(e + 14, 0);
    wr16(e + 16, FAT_DATE);
    wr16(e + 18, FAT_DATE);
    wr16(e + 24, FAT_DATE);
    wr16(e + 26, cluster);
    wr32(e + 28, size);
}

static void root_sector(uint32_t n, uint8_t *out) {
    memset(out, 0, VFAT_SECTOR);
    // entry 0 the volume label, then the fixed files, then the shots that exist, oldest first
    unsigned e = 0, base = n * 16U;
    for (unsigned f = 0; f <= VFAT_FILES; f++) {
        unsigned file = f == 0 ? 0 : f - 1U;
        if (f > 0 && !present(file)) continue;
        if (e >= base && e < base + 16U) {
            uint8_t *p = out + (e - base) * 32U;
            if (f == 0) {
                dir_entry(p, "OPENHDS    ", 0x08, 0, 0);
            } else {
                char name[11];
                vfat_name(V.snap, file, name);
                dir_entry(p, name, 0x01, size_of(file) ? first_cluster(file) : 0, size_of(file));
            }
        }
        e++;
    }
}

static void boot_sector(uint8_t *b) {
    memset(b, 0, VFAT_SECTOR);
    b[0] = 0xEB;
    b[1] = 0x3C;
    b[2] = 0x90;
    memcpy(b + 3, "OSCOPE  ", 8);
    wr16(b + 11, VFAT_SECTOR);
    b[13] = 1;                  // sectors a cluster
    wr16(b + 14, 1);            // reserved: this sector
    b[16] = 2;                  // FATs
    wr16(b + 17, ROOT_SECTORS * 16U);
    wr16(b + 19, TOTAL_SECTORS);
    b[21] = 0xF8;
    wr16(b + 22, FAT_SECTORS);
    wr16(b + 24, 32);           // geometry for old BIOSes only
    wr16(b + 26, 2);
    b[36] = 0x80;
    b[38] = 0x29;
    wr32(b + 39, V.id);
    memcpy(b + 43, "OPENHDS    ", 11);
    memcpy(b + 54, "FAT12   ", 8);
    b[510] = 0x55;
    b[511] = 0xAA;
}

bool vfat_file_of(uint32_t lba, unsigned *file) {
    uint32_t i;
    return lba >= DATA_LBA && lba < TOTAL_SECTORS && owner_of(2U + lba - DATA_LBA, file, &i);
}

bool vfat_read_sector(uint32_t lba, uint8_t *out) {
    if (lba >= TOTAL_SECTORS) return false;
    if (lba == 0) {
        boot_sector(out);
    } else if (lba < ROOT_LBA) {
        fat_sector((lba - FAT1_LBA) % FAT_SECTORS, out);
    } else if (lba < DATA_LBA) {
        root_sector(lba - ROOT_LBA, out);
    } else {
        unsigned f;
        uint32_t i;
        memset(out, 0, VFAT_SECTOR);
        if (!owner_of(2U + lba - DATA_LBA, &f, &i)) return true;
        uint32_t off = i * VFAT_SECTOR, n = size_of(f) - off;
        if (n > VFAT_SECTOR) n = VFAT_SECTOR;
        return V.read(V.ctx, f, off, out, n);
    }
    return true;
}
