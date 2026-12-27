// SPDX-License-Identifier: GPL-3.0-only
#include "reader_bg.h"
#include "mogo_memory.h"
#include "storage_file.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

static bool live(uint32_t session) {
    return storage_card_io_available() && storage_session_valid(STORAGE_SD, session);
}

const char *reader_bg_basename(const char *path) {
    if (!path || !*path) return "";
    const char *slash = strrchr(path, '/');
    return slash && slash[1] ? slash + 1 : path;
}

typedef struct reader_bg_thumb {
    gallery_path_t path;
    uint32_t revision;
    uint8_t pixels[READER_BG_THUMB_BYTES];
} reader_bg_thumb_t;

static void trim_thumbs(reader_bg_t *bg, unsigned keep) {
    memset(bg->thumbs, 0, sizeof bg->thumbs);
    memset(bg->failed, 0, sizeof bg->failed);
    for (unsigned i = keep; i < READER_BG_RECENT; i++) {
        mogo_free(bg->recent[i]);
        bg->recent[i] = NULL;
    }
}

/* Promote every visible hit before inserting misses. The last entry can
 * then be recycled without invalidating any visible pixel buffer. */
static void show_thumb(reader_bg_t *bg, unsigned slot, unsigned pos, reader_bg_thumb_t *thumb) {
    memmove(bg->recent + 1, bg->recent, pos * sizeof bg->recent[0]);
    bg->recent[0] = thumb;
    bg->thumbs[slot] = thumb->pixels;
}

static void reuse_thumbs(reader_bg_t *bg) {
    memset(bg->thumbs, 0, sizeof bg->thumbs);
    memset(bg->failed, 0, sizeof bg->failed);
    if (bg->offline || !live(bg->session)) return;
    for (unsigned slot = 0; slot < READER_BG_SLOTS; slot++) {
        unsigned idx = bg->page * READER_BG_SLOTS + slot;
        if (idx >= bg->count) break;
        const char *path = bg->paths[idx];
        for (unsigned i = 0; i < READER_BG_RECENT && bg->recent[i]; i++) {
            reader_bg_thumb_t *thumb = bg->recent[i];
            if (!strcmp(path, thumb->path) && !storage_file_writers(path) &&
                thumb->revision == storage_path_revision(path)) {
                show_thumb(bg, slot, i, thumb);
                break;
            }
        }
    }
}

void reader_bg_init(reader_bg_t *bg, const char *saved_path) {
    memset(bg, 0, sizeof *bg);
    if (saved_path && *saved_path && strlen(saved_path) < sizeof bg->active_path)
        strcpy(bg->active_path, saved_path);
}

void reader_bg_release_full(reader_bg_t *bg) {
    mogo_free(bg->full);
    bg->full = NULL;
    bg->full_path[0] = 0;
    bg->full_session = 0;
    bg->full_revision = 0;
    bg->full_rotation = 0;
}

void reader_bg_release_cache(reader_bg_t *bg) {
    reader_bg_release_full(bg);
    trim_thumbs(bg, 0);
}

void reader_bg_clear_active(reader_bg_t *bg) {
    bg->active_path[0] = 0;
    reader_bg_release_full(bg);
}

static void scan_dir(reader_bg_t *bg, const char *folder) {
    if (!live(bg->session)) return;
    DIR *d = opendir(folder);
    if (!d) return;
    struct dirent *ent;
    while (live(bg->session) && (ent = readdir(d))) {
        if (!gallery_filename(ent->d_name)) continue;
        gallery_path_t path;
        int n = snprintf(path, sizeof path, "%s/%s", folder, ent->d_name);
        if (n < 0 || (size_t)n >= sizeof path) continue;
        struct stat st;
        if (stat(path, &st) || !S_ISREG(st.st_mode)) continue;
        bool dup = false;
        for (unsigned i = 0; i < bg->count; i++)
            if (!strcmp(bg->paths[i], path)) { dup = true; break; }
        if (dup) continue;
        if (bg->count >= GALLERY_LIMIT) break;
        strcpy(bg->paths[bg->count++], path);
    }
    closedir(d);
}

static int cmp_name(const void *a, const void *b) {
    const char *sa = reader_bg_basename((const char *)a);
    const char *sb = reader_bg_basename((const char *)b);
    int r = strcasecmp(sa, sb);
    return r ? r : strcmp((const char *)a, (const char *)b);
}

static void scan_paths(reader_bg_t *bg, const char *root) {
    bg->count = 0;
    bg->page = 0;
    if (!bg->paths) bg->paths = mogo_calloc(GALLERY_LIMIT, sizeof *bg->paths);
    if (!bg->paths) { bg->offline = true; return; }
    storage_lock();
    bg->offline = !storage_card_io_available();
    uint32_t session = storage_card_session();
    if (bg->session != session || bg->offline) trim_thumbs(bg, 0);
    bg->session = session;
    bg->revision = storage_revision();
    if (!bg->offline) {
        static const char *const dirs[] = {
            "/pictures/backgrounds", "/pictures/wallpapers", "/pictures/covers", "/pictures"
        };
        unsigned end = bg->show_all ? 4u : 1u;
        gallery_path_t folder;
        for (unsigned i = 0; i < end && bg->count < GALLERY_LIMIT; i++) {
            if (strlen(root) + strlen(dirs[i]) < sizeof folder) {
                strcpy(folder, root);
                strcat(folder, dirs[i]);
                scan_dir(bg, folder);
            }
        }
    }
    storage_unlock();
    if (bg->count > 1) qsort(bg->paths, bg->count, sizeof *bg->paths, cmp_name);
    if (*bg->active_path) {
        for (unsigned i = 0; i < bg->count; i++) {
            if (!strcmp(bg->paths[i], bg->active_path)) {
                bg->page = i / READER_BG_SLOTS;
                break;
            }
        }
    }
    reuse_thumbs(bg);
}

void reader_bg_sheet_open(reader_bg_t *bg, const char *root) {
    bg->open = true;
    bg->show_all = false;
    bg->notice[0] = 0;
    scan_paths(bg, root);
}

void reader_bg_sheet_close(reader_bg_t *bg) {
    bg->open = false;
    bg->notice[0] = 0;
    trim_thumbs(bg, READER_BG_SLOTS);
    mogo_free(bg->paths);
    bg->paths = NULL;
    bg->count = 0;
    bg->page = 0;
}

bool reader_bg_sheet_toggle_scope(reader_bg_t *bg, const char *root) {
    if (bg->offline) return false;
    bg->show_all = !bg->show_all;
    bg->notice[0] = 0;
    scan_paths(bg, root);
    return true;
}

bool reader_bg_sheet_page(reader_bg_t *bg, int delta) {
    if (bg->offline || bg->count <= READER_BG_SLOTS) return false;
    unsigned pages = (bg->count + READER_BG_SLOTS - 1) / READER_BG_SLOTS;
    int next = (int)bg->page + delta;
    if (next < 0 || next >= (int)pages) return false;
    bg->page = (unsigned)next;
    bg->notice[0] = 0;
    reuse_thumbs(bg);
    return true;
}

static void pack_thumb(const uint8_t *gray, uint8_t *out) {
    static const uint8_t bayer[4][4] = {
        {0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}
    };
    for (unsigned y = 0; y < READER_BG_THUMB_H; y++) {
        const uint8_t *row = bayer[y & 3];
        for (unsigned x = 0; x < READER_BG_THUMB_W; x += 2, gray += 2) {
            unsigned lo = (gray[0] * 15u + row[x & 3] * 16u) / 255u;
            unsigned hi = (gray[1] * 15u + row[(x + 1) & 3] * 16u) / 255u;
            *out++ = (uint8_t)(lo | (hi << 4));
        }
    }
}

int reader_bg_sheet_warm(reader_bg_t *bg, cover_cancel_fn cancel) {
    if (!bg->open || bg->offline || !bg->paths || !live(bg->session)) return -1;
    for (unsigned slot = 0; slot < READER_BG_SLOTS; slot++) {
        unsigned idx = bg->page * READER_BG_SLOTS + slot;
        if (idx >= bg->count) break;
        if (bg->thumbs[slot] || bg->failed[slot]) continue;
        const char *path = bg->paths[idx];
        if (storage_file_writers(path)) continue;
        uint32_t revision = storage_path_revision(path);
        cover_image_t image = {0};
        bool cancelled = false;
        if (!gallery_read_thumb(&image, path, bg->session, READER_BG_THUMB_W, READER_BG_THUMB_H,
                                true, cancel, NULL, &cancelled)) {
            if (!cancelled && live(bg->session) && !storage_file_writers(path) &&
                revision == storage_path_revision(path)) bg->failed[slot] = true;
            return -1;
        }
        unsigned pos = READER_BG_RECENT - 1;
        reader_bg_thumb_t *thumb = bg->recent[pos];
        if (!thumb) thumb = mogo_alloc(sizeof *thumb);
        if (thumb) {
            strcpy(thumb->path, path);
            thumb->revision = revision;
            pack_thumb(image.gray, thumb->pixels);
            show_thumb(bg, slot, pos, thumb);
        } else bg->failed[slot] = true;
        mogo_free(image.gray);
        return thumb ? (int)slot : -1;
    }
    return -1;
}

/* Disposable per-orientation SD cache under X7P's own hidden cache folder. */
enum {
    READER_BG_CACHE_MAGIC = 0x58424731u, /* "XBG1" */
    READER_BG_CACHE_VERSION = 1u,
    READER_BG_WHITE_CLAMP = 240u,
};

typedef struct {
    uint32_t magic, version, rotation, bytes, crc32;
    uint64_t source_size;
    int64_t source_mtime;
    char path[STORAGE_PATH_MAX];
} reader_bg_cache_hdr_t;

static uint8_t s_blend_lut[256];
static bool s_blend_ready;

static void init_blend_lut(void) {
    if (s_blend_ready) return;
    for (unsigned src = 0; src < 16u; src++)
        for (unsigned dst = 0; dst < 16u; dst++)
            s_blend_lut[(src << 4) | dst] = (uint8_t)((dst * src + 7u) / 15u);
    s_blend_ready = true;
}

static bool bg_cache_dir(const char *path, char *out, size_t cap) {
    const char *pic = path ? strstr(path, "/pictures/") : NULL;
    if (pic && pic > path) {
        size_t rlen = (size_t)(pic - path);
        int n = snprintf(out, cap, "%.*s/.mogo-x7p/reader-bg", (int)rlen, path);
        return n > 0 && (size_t)n < cap;
    }
    int n = snprintf(out, cap, "%s/.mogo-x7p/reader-bg", STORAGE_SD_ROOT);
    return n > 0 && (size_t)n < cap;
}

static bool bg_cache_path(const char *path, unsigned rotation, char *out, size_t cap) {
    char dir[STORAGE_PATH_MAX];
    if (!bg_cache_dir(path, dir, sizeof dir)) return false;
    int n = snprintf(out, cap, "%s/rot%u.bin", dir, rotation & 3u);
    return n > 0 && (size_t)n < cap;
}

static bool bg_cache_read(const char *path, const struct stat *st, unsigned rotation, uint8_t *buf) {
    char file[STORAGE_PATH_MAX];
    if (!bg_cache_path(path, rotation, file, sizeof file)) return false;
    FILE *f = fopen(file, "rb");
    if (!f) return false;
    reader_bg_cache_hdr_t hdr = {0};
    bool ok = fread(&hdr, 1, sizeof hdr, f) == sizeof hdr &&
              hdr.magic == READER_BG_CACHE_MAGIC &&
              hdr.version == READER_BG_CACHE_VERSION &&
              hdr.rotation == (rotation & 3u) &&
              hdr.bytes == MOGO_PIXELS / 2u &&
              hdr.source_size == (uint64_t)st->st_size &&
              hdr.source_mtime == (int64_t)st->st_mtime &&
              !strncmp(hdr.path, path, sizeof hdr.path) &&
              fread(buf, 1, MOGO_PIXELS / 2u, f) == MOGO_PIXELS / 2u &&
              fgetc(f) == EOF && !ferror(f) &&
              hdr.crc32 == storage_crc32(buf, MOGO_PIXELS / 2u);
    if (fclose(f)) ok = false;
    return ok;
}

static void bg_cache_write(const char *path, const struct stat *st, unsigned rotation, const uint8_t *buf) {
    char dir[STORAGE_PATH_MAX], file[STORAGE_PATH_MAX], tmp[STORAGE_PATH_MAX];
    if (!bg_cache_dir(path, dir, sizeof dir) || !storage_mkdirs(dir)) return;
    if (!bg_cache_path(path, rotation, file, sizeof file)) return;
    int tn = snprintf(tmp, sizeof tmp, "%s.tmp", file);
    if (tn <= 0 || (size_t)tn >= sizeof tmp) return;
    reader_bg_cache_hdr_t hdr = {
        .magic = READER_BG_CACHE_MAGIC,
        .version = READER_BG_CACHE_VERSION,
        .rotation = rotation & 3u,
        .bytes = MOGO_PIXELS / 2u,
        .crc32 = storage_crc32(buf, MOGO_PIXELS / 2u),
        .source_size = (uint64_t)st->st_size,
        .source_mtime = (int64_t)st->st_mtime,
    };
    snprintf(hdr.path, sizeof hdr.path, "%s", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return;
    bool ok = fwrite(&hdr, 1, sizeof hdr, f) == sizeof hdr &&
              fwrite(buf, 1, MOGO_PIXELS / 2u, f) == MOGO_PIXELS / 2u &&
              !fflush(f);
    if (fclose(f)) ok = false;
    if (ok) {
        (void)remove(file);
        if (!rename(tmp, file)) return;
    }
    (void)remove(tmp);
}

static bool decode_full(reader_bg_t *bg, const char *path, uint32_t session, unsigned rotation) {
    rotation &= 3u;
    if (!path || !*path || !live(session)) return false;
    struct stat st;
    if (stat(path, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0) return false;
    uint8_t *buf = bg->full ? bg->full : mogo_alloc(MOGO_PIXELS / 2);
    if (!buf) return false;

    if (bg_cache_read(path, &st, rotation, buf)) {
        bg->full = buf;
        bg->full_session = session;
        bg->full_revision = storage_path_revision(path);
        bg->full_rotation = (uint8_t)rotation;
        strcpy(bg->full_path, path);
        return true;
    }

    book_wallpaper_t photo = {0};
    if (!gallery_read(&photo, path, session)) {
        if (!bg->full) mogo_free(buf);
        return false;
    }
    /* White-point clamp (>=240 -> 255) so near-white JPEG paper does not speckle. */
    if (photo.image.gray && photo.image.width && photo.image.height) {
        size_t total = (size_t)photo.image.width * photo.image.height;
        for (size_t i = 0; i < total; i++) {
            if (photo.image.gray[i] >= READER_BG_WHITE_CLAMP) photo.image.gray[i] = 255u;
        }
    }
    mogo_canvas_t c = {0};
    mogo_canvas_init(&c, buf, MOGO_PIXELS / 2);
    c.rotation = rotation;
    int lw = (rotation & 1u) ? MOGO_HEIGHT : MOGO_WIDTH;
    int lh = (rotation & 1u) ? MOGO_WIDTH : MOGO_HEIGHT;
    mogo_fill(&c, (mogo_rect_t){0, 0, lw, lh}, 15);
    bool ok = gallery_render(&photo.image, &c, (mogo_rect_t){0, 0, lw, lh}, true, false);
    uint32_t rev = photo.revision;
    book_wallpaper_clear(&photo);
    if (!ok) {
        if (!bg->full) mogo_free(buf);
        return false;
    }
    if (live(session)) bg_cache_write(path, &st, rotation, buf);
    bg->full = buf;
    bg->full_session = session;
    bg->full_revision = rev;
    bg->full_rotation = (uint8_t)rotation;
    strcpy(bg->full_path, path);
    return true;
}

bool reader_bg_ensure(reader_bg_t *bg, uint32_t session, unsigned rotation) {
    rotation &= 3u;
    if (!*bg->active_path) return false;
    if (bg->full && !strcmp(bg->full_path, bg->active_path) &&
        bg->full_session == session && bg->full_rotation == rotation && live(session) &&
        storage_path_revision(bg->active_path) == bg->full_revision)
        return true;
    return decode_full(bg, bg->active_path, session, rotation);
}

bool reader_bg_select(reader_bg_t *bg, unsigned slot, unsigned rotation, bool english,
                      char *out_path, size_t out_cap) {
    if (!bg->open || bg->offline || !bg->paths || slot >= READER_BG_SLOTS) return false;
    unsigned idx = bg->page * READER_BG_SLOTS + slot;
    if (idx >= bg->count) return false;
    const char *path = bg->paths[idx];
    if (!strcmp(bg->active_path, path) && bg->full && bg->full_rotation == (rotation & 3u)) {
        snprintf(bg->notice, sizeof bg->notice, "%s", english ? "Already active" : "当前已使用此背景");
        return false;
    }
    if (!decode_full(bg, path, bg->session, rotation)) {
        snprintf(bg->notice, sizeof bg->notice, "%s", english ? "Cannot decode image" : "图片无法解码或内存不足，请换一张");
        return false;
    }
    if (strlen(path) >= out_cap) return false;
    strcpy(out_path, path);
    strcpy(bg->active_path, path);
    snprintf(bg->notice, sizeof bg->notice, "%s", english ? "Background applied" : "已设为阅读背景");
    return true;
}

void reader_bg_composite(mogo_canvas_t *c, const reader_bg_t *bg) {
    if (!c || !c->bits || !bg || !bg->full || c->rotation > 3u ||
        bg->full_rotation != c->rotation) return;
    init_blend_lut();
    /* The cache and canvas share physical pixel order at every rotation.
     * Multiply both GRAY4 samples per byte across the whole reading surface. */
    for (size_t i = 0; i < MOGO_PIXELS / 2; ++i) {
        uint8_t paper = bg->full[i], ink = c->bits[i];
        uint8_t lo = s_blend_lut[((paper & 15u) << 4) | (ink & 15u)];
        uint8_t hi = s_blend_lut[(paper & 0xf0u) | (ink >> 4)];
        c->bits[i] = (uint8_t)((hi << 4) | lo);
    }
}
