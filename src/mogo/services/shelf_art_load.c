// SPDX-License-Identifier: GPL-3.0-only
#include "app/shelf.h"
#include "app/book_cover_auto.h"
#include "book/book_art.h"
#include "cover/thumbnail.h"
#include "storage_file.h"
#include "mogo_memory.h"
#include <strings.h>
#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>

static bool unchanged(const shelf_store_t *store,const book_shelf_entry_t *item) {
    struct stat st;
    return storage_card_io_available() && storage_session_valid(STORAGE_SD,store->session) &&
           storage_revision()==store->revision && !storage_file_writers(item->path) &&
           !stat(item->path,&st) && S_ISREG(st.st_mode) &&
           st.st_size==item->size && st.st_mtime==item->modified;
}
/* Only embedded art is persisted. Text covers depend on the currently
 * installed font and can always be reproduced without touching the card. */
enum { CACHE_MAGIC=0x31414358, RESERVE=2*1024*1024 };
typedef struct {
    uint32_t magic,crc;
    reading_owner_t owner;
    char author[128];
    uint8_t packed[COVER_W*COVER_H/2];
} cached_art_t;
static uint32_t cache_crc(const cached_art_t *entry) {
    return storage_crc32((const uint8_t *)entry+offsetof(cached_art_t,owner),sizeof *entry - offsetof(cached_art_t,owner));
}
static bool cache_read(const char *path,const reading_owner_t *owner,cached_art_t *entry,
                       bool *writable,bool recover) {
    if (storage_file_writers(path) || (recover && !storage_file_recover(path))) return false;
    struct stat st;
    if (stat(path,&st)) {
        *writable=errno==ENOENT || errno==-ENOENT;
        return false;
    }
    if (!S_ISREG(st.st_mode) || st.st_size!=(long)sizeof *entry) return false;
    FILE *f=fopen(path,"rb");
    if (!f) return false;
    bool ok=fread(entry,1,sizeof *entry,f)==sizeof *entry;
    if (fclose(f) || !ok || entry->magic!=CACHE_MAGIC ||
        memcmp(owner->path,entry->owner.path,sizeof owner->path)) return false;
    *writable=true;
    return entry->crc==cache_crc(entry) && memchr(entry->author,0,sizeof entry->author) &&
           !memcmp(&entry->owner,owner,sizeof *owner);
}
static bool cached_art(const char *card,const reading_owner_t *owner,uint32_t revision,
                       char *author,shelf_cover_t *slot,bool recover) {
    if (!card || !owner || !slot || !*owner->path) return false;
    const char *ext=strrchr(owner->path,'.');
    if (!ext || !strcasecmp(ext,".txt")) return false;
    char path[STORAGE_PATH_MAX];
    int n=snprintf(path,sizeof path,"%s/.mogo-x7p/covers/%08lx.bin",
                   card,(unsigned long)storage_crc32(owner->path,strlen(owner->path)));
    if (n<=0 || n>=STORAGE_PATH_MAX) return false;
    cached_art_t *entry=mogo_alloc(sizeof *entry);
    if (!entry) return false;
    bool writable=false;
    bool hit=cache_read(path,owner,entry,&writable,recover);
    if (hit) {
        if (!slot->pixels) slot->pixels=mogo_alloc(COVER_W*COVER_H/2);
        if (slot->pixels) {
            memcpy(slot->pixels,entry->packed,sizeof entry->packed);
            if (author) strcpy(author,entry->author);
            slot->ready=slot->cached=slot->embedded=slot->verified=true;
            slot->source_revision=revision;
        } else hit=false;
    }
    mogo_free(entry);
    return hit;
}
bool shelf_load_cached_art(const char *card,const reading_owner_t *owner,uint32_t revision,
                           book_shelf_entry_t *item,shelf_cover_t *slot) {
    bool hit=cached_art(card,owner,revision,item?item->author:NULL,slot,true);
    if (hit && item) item->author_checked=true;
    return hit;
}
void shelf_load_art(shelf_store_t *store,book_shelf_entry_t *item,shelf_cover_t *slot) {
    book_art_t art={0};
    const char *ext=strrchr(item->path,'.');
    if (slot) {
        slot->ready=true;
        slot->verified=false;
    }
    item->author_checked=true;
    if (!ext || !strcasecmp(ext,".txt")) return;
    char path[STORAGE_PATH_MAX];
    const char *slash=strrchr(store->file,'/');
    int n=slash?snprintf(path,sizeof path,"%.*s/covers/%08lx.bin",(int)(slash-store->file),
            store->file,(unsigned long)storage_crc32(item->path,strlen(item->path))):-1;
    cached_art_t *entry=slot && n>0 && n<STORAGE_PATH_MAX?mogo_alloc(sizeof *entry):NULL;
    reading_owner_t owner={0};
    int64_t mtime=0;
    bool writable=false;
    storage_lock();
    uint32_t revision=storage_path_revision(item->path);
    if (!unchanged(store,item)) goto unlock;
    if (entry && reading_identify(item->path,&owner,&mtime) && mtime==item->modified &&
        cache_read(path,&owner,entry,&writable,true) && unchanged(store,item)) {
        memcpy(slot->pixels,entry->packed,sizeof entry->packed);
        strcpy(item->author,entry->author);
        slot->cached=slot->embedded=store->art_pending=true;
        slot->verified=true;
        slot->source_revision=revision;
        goto unlock;
    }
    size_t free_bytes=mogo_available();
    size_t limit=slot && free_bytes>RESERVE?free_bytes-RESERVE:0;
    if (!strcasecmp(ext,".epub")) epub_art(item->path,&art,limit);
    else palm_art(item->path,&art,limit);
    storage_unlock();

    uint8_t *gray=slot && (art.data || *art.author)?mogo_alloc(COVER_W*COVER_H):NULL;
    bool embedded=gray && cover_thumbnail(art.data,art.size,gray,COVER_W,COVER_H);
    mogo_free(art.data);
    bool update=embedded || (gray && *art.author &&
                book_auto_cover_render(item->path,item->name,art.author,COVER_W,COVER_H,gray));
    storage_lock();
    if (unchanged(store,item) && storage_path_revision(item->path)==revision) {
        if (update) {
            shelf_pack_cover(slot,gray);
            slot->embedded=embedded;
            slot->verified=true;
        }
        if (slot) slot->source_revision=revision;
        if (art.author[0]) strcpy(item->author,art.author);
        if (update || art.author[0]) store->art_pending=true;
        if (embedded && entry && writable && !storage_file_writers(path)) {
            /* Recheck the source sample and cache path after releasing the
             * lock. A failed optional write never hides the decoded image. */
            reading_owner_t after={0};
            bool can_write=false;
            if (reading_identify(item->path,&after,&mtime) && mtime==item->modified &&
                !memcmp(&owner,&after,sizeof owner) &&
                !cache_read(path,&owner,entry,&can_write,true) && can_write && unchanged(store,item)) {
                entry->magic=CACHE_MAGIC;
                entry->owner=owner;
                memcpy(entry->author,art.author,sizeof entry->author);
                memcpy(entry->packed,slot->pixels,sizeof entry->packed);
                entry->crc=cache_crc(entry);
                bool vol_same=store->volume_revision &&
                              store->volume_revision==storage_volume_revision(STORAGE_SD);
                if (storage_file_replace_session(path,entry,sizeof *entry,store->session) && vol_same)
                    store->volume_revision=storage_volume_revision(STORAGE_SD);
            }
        }
    }
    mogo_free(gray);
unlock:
    storage_unlock();
    mogo_free(entry);
}

/* Keep one page of packed pixels between tabs. Enumeration IDs, catalog
 * metadata and reading progress are valid only within their original scan. */
typedef struct {
    shelf_cover_t cover;
    char path[STORAGE_PATH_MAX],author[128],name[256];
    uint32_t size;
    int64_t modified;
} saved_cover_t;
struct shelf_cache {
    uint32_t session,revision;
    saved_cover_t entries[9];
    unsigned next,queued;
    bool placeholder;
    bool has_store;
    shelf_store_t store;
    reading_recent_t recent[READING_RECENT];
};

void shelf_cache_clear(shelf_cache_t **cache) {
    if (!*cache) return;
    for (int i=0;i<9;i++) mogo_free((*cache)->entries[i].cover.pixels);
    if ((*cache)->has_store) shelf_store_release(&(*cache)->store);
    mogo_free(*cache);
    *cache=NULL;
}

void shelf_cache_park_store(shelf_cache_t *cache,shelf_store_t *store,
                            const reading_recent_t recent[READING_RECENT]) {
    if (!cache || !store || !store->root || !store->items || store->count<=0 ||
        store->incomplete || store->damaged ||
        !store->volume_revision || store->count>1024 || mogo_available()<3u*1024*1024) return;
    if (cache->has_store) shelf_store_release(&cache->store);
    cache->store=*store;
    memset(cache->store.covers,0,sizeof cache->store.covers);
    cache->store.art_pending=false;
    memcpy(cache->recent,recent,sizeof cache->recent);
    cache->has_store=true;
    store->items=NULL;
    store->folders=NULL;
    store->snapshot=NULL;
    store->count=store->folder_count=0;
    store->capacity=0;
}

bool shelf_cache_restore_store(shelf_t *s,shelf_cache_t **cache,
                               const reading_recent_t recent[READING_RECENT]) {
    shelf_cache_t *saved=*cache;
    if (!saved || !saved->has_store) return false;
    bool ok=s->panel==SH_BOOKS && !s->bulk && !s->selecting &&
            !saved->store.incomplete && !saved->store.damaged &&
            storage_card_io_available() &&
            storage_session_valid(STORAGE_SD,saved->store.session) &&
            saved->store.revision==storage_revision() &&
            saved->store.volume_revision &&
            saved->store.volume_revision==storage_volume_revision(STORAGE_SD) &&
            !storage_file_writers(saved->store.file) &&
            !memcmp(saved->recent,recent,sizeof saved->recent);
    for (int i=0;ok && i<9;i++) {
        const saved_cover_t *e=saved->entries+i;
        if (e->cover.pixels && (storage_file_writers(e->path) ||
            storage_path_revision(e->path)!=e->cover.source_revision)) ok=false;
    }
    if (!ok) {
        shelf_store_release(&saved->store);
        saved->has_store=false;
        return false;
    }
    shelf_store_release(&s->store);
    s->store=saved->store;
    memset(&saved->store,0,sizeof saved->store);
    saved->has_store=false;
    return true;
}

static bool cacheable(const shelf_t *s) {
    return s->panel==SH_BOOKS && !s->bulk && !s->selecting && s->prefs.style!=SH_NOTEPAD &&
           s->store.items && s->visible>0 && s->visible<=s->store.count &&
           !s->store.incomplete && !s->store.damaged && storage_card_io_available() &&
           storage_session_valid(STORAGE_SD,s->store.session) && s->store.revision==storage_revision();
}

void shelf_cache_seed(shelf_cache_t **cache,const shelf_t *layout,shelf_store_t *scan) {
    if (*cache || layout->prefs.style==SH_NOTEPAD || layout->panel!=SH_BOOKS ||
        layout->bulk || layout->selecting || scan->incomplete || scan->damaged ||
        scan->count<=0 || scan->count>256 || mogo_available()<4u*1024*1024) return;
    shelf_t *view=mogo_alloc(sizeof *view);
    if (!view) return;
    *view=*layout;
    view->store=*scan;
    shelf_filter(view);
    if (cacheable(view)) {
        shelf_cache_t *c=mogo_calloc(1,sizeof *c);
        if (c) {
            c->session=scan->session;
            c->revision=scan->revision;
            int rows=shelf_rows(view),first=view->page*rows;
            for (int i=first;i<view->visible && i<first+rows;i++) {
                const book_shelf_entry_t *item=scan->items+i;
                if (storage_file_writers(item->path) || *item->author) continue;
                saved_cover_t *e=c->entries+c->queued++;
                strcpy(e->path,item->path);
                strcpy(e->name,item->name);
                e->size=item->size;
                e->modified=item->modified;
                e->cover.source_revision=storage_path_revision(item->path);
            }
            *cache=c;
        }
    }
    mogo_free(view);
}

/* One entry per idle pass. Never decode an EPUB or persist speculative art.
 * Missing thumbnails use the same placeholder as shelf_prepare. */
bool shelf_cache_prime(shelf_cache_t *cache,const char *card) {
    if (!cache || cache->next>=cache->queued || mogo_available()<4u*1024*1024 ||
        !storage_card_io_available() || !storage_session_valid(STORAGE_SD,cache->session) ||
        storage_revision()!=cache->revision) return false;
    saved_cover_t *e=cache->entries+cache->next++;
    bool fallback=cache->placeholder;
    cache->placeholder=false;
    uint32_t rev=e->cover.source_revision;
    if (storage_file_writers(e->path) || storage_path_revision(e->path)!=rev) return true;
    const char *ext=strrchr(e->path,'.');
    bool text=!ext || !strcasecmp(ext,".txt");
    if (!text && !fallback) {
        reading_owner_t owner={0};
        int64_t modified;
        if (reading_identify(e->path,&owner,&modified) && modified==e->modified && owner.bytes==e->size &&
            cached_art(card,&owner,rev,e->author,&e->cover,false)) return true;
        /* Yield between probing the card and rasterizing a missing cover. */
        cache->placeholder=true;
        cache->next--;
        return true;
    }
    uint8_t *work=mogo_alloc(COVER_W*COVER_H);
    if (work && book_auto_cover_render(e->path,e->name,"",COVER_W,COVER_H,work)) {
        e->cover.pixels=mogo_alloc(COVER_W*COVER_H/2);
        if (e->cover.pixels) {
            shelf_pack_cover(&e->cover,work);
            e->cover.ready=text;
        }
    }
    mogo_free(work);
    return true;
}

shelf_cache_t *shelf_cache_take(shelf_t *s) {
    if (!cacheable(s) || mogo_available()<3u*1024*1024) return NULL;
    shelf_cache_t *cache=mogo_calloc(1,sizeof *cache);
    if (!cache) return NULL;
    cache->session=s->store.session;
    cache->revision=s->store.revision;
    int rows=shelf_rows(s),first=s->page*rows;
    for (int i=0;i<rows && first+i<s->visible;i++) {
        const book_shelf_entry_t *item=s->store.items+first+i;
        shelf_cover_t *slot=s->store.covers+i;
        if (!slot->pixels || slot->id!=item->art_id || storage_file_writers(item->path)) continue;
        uint32_t revision=storage_path_revision(item->path);
        if (slot->verified && slot->source_revision!=revision) continue;
        if (!slot->verified && (slot->embedded || *item->author)) continue;
        saved_cover_t *entry=cache->entries+i;
        strcpy(entry->path,item->path);
        strcpy(entry->author,item->author);
        entry->size=item->size;
        entry->modified=item->modified;
        entry->cover=*slot;
        entry->cover.source_revision=revision;
        /* Retry metadata extraction after a transient read/decode failure. */
        const char *ext=strrchr(item->path,'.');
        if (!slot->verified && ext && strcasecmp(ext,".txt")) entry->cover.ready=false;
        *slot=(shelf_cover_t){0};
    }
    return cache;
}

void shelf_cache_restore(shelf_t *s,shelf_cache_t **cache) {
    shelf_cache_t *saved=*cache;
    if (!saved) return;
    if (cacheable(s) && saved->session==s->store.session && saved->revision==s->store.revision) {
        int rows=shelf_rows(s),first=s->page*rows;
        for (int i=0;i<rows && first+i<s->visible;i++) {
            book_shelf_entry_t *item=s->store.items+first+i;
            for (int j=0;j<9;j++) {
                saved_cover_t *entry=saved->entries+j;
                if (!entry->cover.pixels || entry->size!=item->size || entry->modified!=item->modified ||
                    strcmp(entry->path,item->path) || storage_file_writers(item->path) ||
                    (*entry->name && !entry->cover.verified &&
                     (strcmp(entry->name,item->name) || *item->author)) ||
                    storage_path_revision(item->path)!=entry->cover.source_revision) continue;
                s->store.covers[i]=entry->cover;
                s->store.covers[i].id=item->art_id;
                entry->cover.pixels=NULL;
                if (entry->cover.verified) {
                    strcpy(item->author,entry->author);
                    item->author_checked=true;
                }
                break;
            }
        }
    }
    shelf_cache_clear(cache);
}

/* One book per idle iteration, a single repaint for the completed page.
 * An unavailable file must not block every book following it. */
bool shelf_warm(shelf_t *s) {
    bool cat_books=s->panel==SH_CAT_BOOKS;
    if (!cat_books && (s->panel!=SH_BOOKS || s->bulk)) return false;
    bool paper=!cat_books && s->prefs.style==SH_NOTEPAD;
    int rows=cat_books?5:shelf_rows(s),first=s->page*rows;
    for (int i=0;i<rows;i++) {
        int idx=cat_books?shelf_cat_visible_item(s,i):(first+i<s->visible?first+i:-1);
        if (idx<0) break;
        book_shelf_entry_t *item=s->store.items+idx;
        shelf_cover_t *slot=paper?NULL:s->store.covers+i;
        if (paper?item->author_checked:(!slot->pixels || slot->id!=item->art_id || slot->ready)) continue;
        shelf_load_art(&s->store,item,slot);
        return false;
    }
    bool changed=s->store.art_pending;
    s->store.art_pending=false;
    return changed;
}
