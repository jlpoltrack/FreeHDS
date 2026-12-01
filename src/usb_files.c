#include "usb_files.h"

#include <string.h>

#include "log.h"
#include "shots.h"
#include "vfat.h"

static struct {
    struct usbfs_cfg cfg;
    struct vfat_snap snap;
    bool snapped, ejected, gone, gone_seen, changed;
    uint32_t sig, gone_at, now;
    // the shot being read: its index in the snapshot, and when it was last read
    int stream;
    uint32_t stream_t;
    // LOG.TXT: the view taken at the start of a read, and where the next sector of it begins
    struct log_view lv;
    bool lv_valid;
    uint32_t lv_next;
} F;

static void end_stream(void) {
    if (F.stream >= 0) shots_stream_end();
    F.stream = -1;
}

static void snapshot(void) {
    memset(&F.snap, 0, sizeof F.snap);
    end_stream();
    unsigned n = shots_count();
    if (n > VFAT_SHOTS) n = VFAT_SHOTS;
    for (unsigned i = 0; i < n; i++) {
        struct shot_info si;
        if (!shots_info(i + 1U, &si)) continue;
        F.snap.seq[i] = si.seq;
        F.snap.size[VFAT_SHOT0 + i] = si.bytes;
    }
    F.sig = shots_signature();
    F.lv_valid = false;
    if (F.cfg.refresh) F.cfg.refresh();
    vfat_set(&F.snap, NULL, NULL, F.cfg.volume_id);  // the callback is set once, in usbfs_init
    F.snapped = true;
}

// --- file data -------------------------------------------------------------------------------------------------

static bool read_shot(unsigned i, uint32_t off, uint8_t *dst, uint32_t n) {
    if (F.stream != (int)i) {
        end_stream();
        unsigned k = 0, count = shots_count();
        for (unsigned j = 1; j <= count; j++) {  // by number: a Save since the snapshot moved the list
            struct shot_info si;
            if (shots_info(j, &si) && si.seq == F.snap.seq[i]) k = j;
        }
        if (!k || !shots_stream_begin(k) || shots_stream_len() != F.snap.size[VFAT_SHOT0 + i]) {
            end_stream();
            return false;  // recycled, or no longer what the directory says
        }
        F.stream = (int)i;
    }
    F.stream_t = F.now;
    return shots_read(off, dst, n);
}

static bool fs_read(void *ctx, unsigned file, uint32_t off, uint8_t *dst, uint32_t n) {
    (void)ctx;
    struct tw w;
    switch (file) {
    case VFAT_INFO:
    case VFAT_SETTINGS:
        tw_init(&w, dst, off, n);
        (file == VFAT_INFO ? F.cfg.info : F.cfg.settings)(&w);
        tw_pad(&w, file == VFAT_INFO ? VFAT_INFO_SIZE : VFAT_SETTINGS_SIZE);
        return true;
    case VFAT_LOG: {
        if (off == 0 || !F.lv_valid || off != F.lv_next) {
            log_view(&F.lv);
            F.lv_valid = true;
        }
        uint32_t k = log_view_read(&F.lv, off, dst, n);
        for (uint32_t i = k; i < n; i++) dst[i] = off + i == VFAT_LOG_SIZE - 1U ? '\n' : ' ';
        F.lv_next = off + n;
        return true;
    }
    case VFAT_CAL:
        memcpy(dst, F.cfg.cal + off, n);
        return true;
    default: return read_shot(file - VFAT_SHOT0, off, dst, n);
    }
}

// --- the medium ------------------------------------------------------------------------------------------------

static enum msc_media op_media(void *ctx) {
    (void)ctx;
    if (F.ejected) return MSC_ABSENT;
    if (F.gone) {
        uint32_t away = F.now - F.gone_at;
        if (away < USBFS_GONE_MS || (!F.gone_seen && away < USBFS_LOOSE_MS)) {
            F.gone_seen = true;
            return MSC_ABSENT;
        }
        F.gone = false;
        snapshot();
        return MSC_CHANGED;
    }
    if (!F.snapped) snapshot();
    if (F.changed) {
        F.changed = false;
        return MSC_CHANGED;
    }
    return MSC_READY;
}

static uint32_t op_sectors(void *ctx) {
    (void)ctx;
    return vfat_sectors();
}

static bool op_read(void *ctx, uint32_t lba, uint8_t *dst) {
    (void)ctx;
    return vfat_read_sector(lba, dst);
}

static void op_eject(void *ctx, bool load) {
    (void)ctx;
    if (load && F.ejected) {
        F.ejected = false;
        F.changed = true;
        F.snapped = false;
    } else if (!load) {
        F.ejected = true;
        end_stream();
    }
}

static const struct msc_ops ops = {op_media, op_sectors, op_read, op_eject, NULL};

const struct msc_ops *usbfs_ops(void) { return &ops; }

void usbfs_init(const struct usbfs_cfg *cfg) {
    memset(&F, 0, sizeof F);
    F.cfg = *cfg;
    F.stream = -1;
    vfat_set(&F.snap, fs_read, NULL, cfg->volume_id);
}

void usbfs_reset(void) {
    end_stream();
    F.snapped = F.ejected = F.gone = F.gone_seen = F.changed = false;
    F.lv_valid = false;
}

void usbfs_poll(uint32_t now, uint32_t last_cmd, bool busy) {
    F.now = now;
    if (F.stream >= 0 && now - F.stream_t > USBFS_STREAM_MS && !busy) end_stream();
    if (F.snapped && !F.gone && !F.ejected && !busy && now - last_cmd >= USBFS_QUIET_MS && shots_signature() != F.sig) {
        end_stream();
        F.gone = true;
        F.gone_seen = false;
        F.gone_at = now;
        log_printf("usb drive: medium away for a changed shot list");  // macOS ignores it: docs/todo.md
    }
}
