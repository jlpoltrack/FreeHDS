// vfat.c: writes volume images of several file sets and a manifest of each, which test_vfat.py parses as a FAT12 volume
// (boot sector, both FATs, directory, every file's chain and content). Also checks the error path and the geometry.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "vfat.h"

static int fails;
#define CHECK(c)                                                \
    do {                                                        \
        if (!(c)) {                                             \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            fails++;                                            \
        }                                                       \
    } while (0)

static unsigned bad_file = 99;
static unsigned reads;

// What file F holds at OFFSET: test_vfat.py computes the same
static uint8_t pattern(unsigned f, uint32_t off) { return (uint8_t)(f * 131U + off * 7U + (off >> 8) * 13U); }

static bool read_cb(void *ctx, unsigned file, uint32_t off, uint8_t *dst, uint32_t n) {
    (void)ctx;
    reads++;
    if (file == bad_file) return false;
    for (uint32_t i = 0; i < n; i++) dst[i] = pattern(file, off + i);
    return true;
}

static void write_image(const char *dir, const char *name, const struct vfat_snap *snap) {
    char path[512];
    uint8_t sec[VFAT_SECTOR];
    vfat_set(snap, read_cb, NULL, 0x12345678U);
    snprintf(path, sizeof path, "%s/%s.img", dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) {
        printf("FAIL cannot write %s\n", path);
        fails++;
        return;
    }
    for (uint32_t lba = 0; lba < vfat_sectors(); lba++) {
        CHECK(vfat_read_sector(lba, sec));
        fwrite(sec, 1, sizeof sec, f);
    }
    fclose(f);
    snprintf(path, sizeof path, "%s/%s.txt", dir, name);
    f = fopen(path, "w");
    fprintf(f, "sectors %u\n", vfat_sectors());
    for (unsigned i = 0; i < VFAT_FILES; i++) {
        char nm[16] = {0};
        if (i >= VFAT_SHOT0 && !snap->seq[i - VFAT_SHOT0]) continue;
        vfat_name(snap, i, nm);
        char base[9] = {0}, ext[4] = {0};
        for (int k = 0; k < 8; k++) base[k] = nm[k] == ' ' ? 0 : nm[k];
        memcpy(ext, nm + 8, 3);
        for (int k = 0; k < 3; k++) ext[k] = ext[k] == ' ' ? 0 : ext[k];
        snprintf(nm, sizeof nm, "%s.%s", base, ext);
        fprintf(f, "file %u %s %u\n", i, nm, i < 4 ? (i == 0 ? VFAT_INFO_SIZE : i == 1 ? VFAT_SETTINGS_SIZE : i == 2 ? VFAT_LOG_SIZE : VFAT_CAL_SIZE) : snap->size[i] > VFAT_SHOT_MAX ? VFAT_SHOT_MAX : snap->size[i]);
    }
    fclose(f);
}

int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : ".";
    mkdir(dir, 0777);
    struct vfat_snap s;
    memset(&s, 0, sizeof s);
    CHECK(vfat_sectors() == 15U + 1632U);
    write_image(dir, "empty", &s);

    s.seq[0] = 1;
    s.size[VFAT_SHOT0] = 1;
    write_image(dir, "one", &s);

    // sizes around the sector and cluster edges, empty and the largest, a gap in the numbering
    static const uint32_t sizes[] = {0, 511, 512, 513, 1024, 2047, 4096, 40704, 40960, 99999};
    memset(&s, 0, sizeof s);
    for (unsigned i = 0; i < 10; i++) {
        s.seq[i] = 7 + i * 3;
        s.size[VFAT_SHOT0 + i] = sizes[i];
    }
    s.seq[10] = 10000 + 1234;  // a number past four digits: name from seq mod 10000
    s.size[VFAT_SHOT0 + 10] = 777;
    write_image(dir, "mixed", &s);

    // all twenty, then one dropped at the front and one added at the back
    memset(&s, 0, sizeof s);
    for (unsigned i = 0; i < VFAT_SHOTS; i++) {
        s.seq[i] = 100 + i;
        s.size[VFAT_SHOT0 + i] = 40704U - i * 1999U;
    }
    write_image(dir, "full", &s);
    memmove(s.seq, s.seq + 1, (VFAT_SHOTS - 1) * sizeof s.seq[0]);
    memmove(s.size + VFAT_SHOT0, s.size + VFAT_SHOT0 + 1, (VFAT_SHOTS - 1) * sizeof s.size[0]);
    s.seq[VFAT_SHOTS - 1] = 120;
    s.size[VFAT_FILES - 1] = 12345;
    write_image(dir, "rolled", &s);

    // out of range, and the data callback's failure comes back as false
    uint8_t sec[VFAT_SECTOR];
    CHECK(!vfat_read_sector(vfat_sectors(), sec));
    bad_file = VFAT_CAL;
    vfat_set(&s, read_cb, NULL, 1);
    unsigned f = 99;
    bool seen = false;
    for (uint32_t lba = 0; lba < vfat_sectors(); lba++) {
        if (vfat_file_of(lba, &f) && f == VFAT_CAL) {
            CHECK(!vfat_read_sector(lba, sec));
            seen = true;
        }
    }
    CHECK(seen);
    bad_file = 99;
    CHECK(vfat_file_of(15, &f) && f == VFAT_INFO);
    CHECK(!vfat_file_of(14, &f));
    // a free sector in a shot region with no shot reads as zeros and never calls the data callback
    memset(&s, 0, sizeof s);
    vfat_set(&s, read_cb, NULL, 1);
    reads = 0;
    CHECK(vfat_read_sector(15U + 34U - 2U + 5U, sec) && sec[0] == 0 && sec[511] == 0 && reads == 0);

    printf(fails ? "test_vfat: %d failures\n" : "test_vfat: all passed\n", fails);
    return fails ? 1 : 0;
}
