// SPDX-License-Identifier: GPL-3.0-only
#include "app/dashboard.h"
#include "app/book_cover_auto.h"
#include "app/shelf.h"
#include "cover/thumbnail.h"
#include "storage_file.h"
#include "mogo_memory.h"
#include <strings.h>
#include <sys/stat.h>

void dash_books_release(dash_books_t *b) {
    for (int i=0;i<=DASH_MINI;i++) mogo_free(b->titles[i].art.pixels);
    memset(b,0,sizeof *b);
}
void dash_books_drop_mini(dash_books_t *b,int promote_mini) {
    if (!b || !b->primed) return;
    if (promote_mini>=0 && (unsigned)promote_mini<b->count) {
        int src=promote_mini+1;
        mogo_free(b->titles[0].art.pixels);
        b->titles[0]=b->titles[src];
        memset(&b->titles[src],0,sizeof b->titles[src]);
        strcpy(b->reading_path,b->titles[0].book.path);
        b->position=(mogo_position_t){0};
        b->excerpt=false;
    }
    for (int i=1;i<=DASH_MINI;i++) {
        mogo_free(b->titles[i].art.pixels);
        memset(&b->titles[i],0,sizeof b->titles[i]);
    }
    b->count=b->selected=0;
    b->root=b->index_file=NULL;
    b->directory_revision=b->index_revision=0;
    b->scanned=b->ready=false;
    b->next=(b->titles[0].book.author_checked && b->titles[0].art.pixels &&
             b->titles[0].art.ready && b->titles[0].art.source_revision==b->titles[0].revision)?1:0;
}
bool dash_books_current(const dash_books_t *b) {
    if (!b->primed || !storage_card_io_available() || !storage_session_valid(STORAGE_SD,b->session) ||
        storage_revision()!=b->revision) return false;
    if (b->root && (storage_directory_revision(b->root)!=b->directory_revision ||
        storage_path_revision(b->index_file)!=b->index_revision || storage_file_writers(b->index_file))) return false;
    for (unsigned i=0;i<=b->count;i++) {
        const char *path=i?b->titles[i].book.path:b->reading_path;
        if (*path && (storage_file_writers(path) || storage_path_revision(path)!=b->titles[i].revision))
            return false;
    }
    return true;
}

static bool inspect(dash_title_t *title,const reading_recent_t *recent) {
    const char *path=recent->path,*name=strrchr(path,'/');
    if (!name || !*++name) return false;
    const char *ext=strrchr(name,'.');
    struct stat st;
    if (!ext || ext==name || (size_t)(ext-name)>=sizeof title->book.name ||
        storage_file_writers(path) || stat(path,&st) || !S_ISREG(st.st_mode) ||
        st.st_size<=0 || (uint64_t)st.st_size>INT32_MAX) return false;
    book_shelf_entry_t *book=&title->book;
    strcpy(book->path,path);
    memcpy(book->name,name,ext-name);
    book->size=st.st_size;
    book->modified=st.st_mtime;
    if (!strcasecmp(ext,".txt") && recent->pos.offset<=book->size) {
        book->pct=(uint64_t)recent->pos.offset*100/book->size;
        book->has_progress=true;
    }
    return true;
}
static void auto_cover(dash_title_t *t) {
    if (!*t->book.path || t->art.pixels) return;
    uint8_t *buffer=mogo_alloc(COVER_W*COVER_H);
    if (!buffer) return;
    t->art.pixels=mogo_alloc(COVER_W*COVER_H/2);
    if (t->art.pixels) {
        if (!book_auto_cover_render(t->book.path,t->book.name,"",COVER_W,COVER_H,buffer))
            memset(buffer,255,COVER_W*COVER_H);
        shelf_pack_cover(&t->art,buffer);
    }
    mogo_free(buffer);
}

static void refresh_reading_progress(dash_books_t *b,const reading_recent_t *recent,
                                     dash_excerpt_t *last,const char *card,bool load_cache) {
    dash_title_t *title=b->titles;
    const char *ext=strrchr(title->book.path,'.');
    title->book.has_progress=false;
    title->book.pct=0;
    if (ext && !strcasecmp(ext,".txt") && recent->pos.offset<=title->book.size) {
        title->book.pct=(uint64_t)recent->pos.offset*100/title->book.size;
        title->book.has_progress=true;
    }
    reading_owner_t check={0};
    int64_t modified=0;
    if (reading_identify(recent->path,&check,&modified) && modified==title->book.modified) {
        if (!dash_excerpt_matches(last,&check,b->session))
            dash_excerpt_load(last,&check,b->session,card);
        const dash_quote_t *v=&last->value;
        b->excerpt=*v->excerpt!=0;
        if (v->end && v->pos.chapter==recent->pos.chapter && v->pos.offset==recent->pos.offset) {
            title->book.has_progress=true;
            title->book.pct=v->pct;
        }
        if (load_cache && !title->art.verified)
            (void)shelf_load_cached_art(card,&check,title->revision,&title->book,&title->art);
    }
}

void dash_books_prime(dash_books_t *b,const dashboard_t *d,const reading_recent_t *recent,
                      dash_excerpt_t *last,const char *card) {
    bool reading=app_home_grid_find_widget(&d->grid,APP_HOME_WIDGET_READING)>=0;
    if (b->primed) {
        if (dash_books_current(b)) {
            if (!reading || (!strcmp(b->reading_path,recent->path) &&
                b->position.chapter==recent->pos.chapter && b->position.offset==recent->pos.offset)) return;
            if (!strcmp(b->reading_path,recent->path)) {
                b->position=recent->pos;
                storage_lock();
                if (dash_books_current(b))
                    refresh_reading_progress(b,recent,last,card,!b->titles[0].art.verified);
                storage_unlock();
                if (!dash_books_current(b)) dash_books_release(b);
                return;
            }
        }
        dash_books_release(b);
    }
    if (!storage_card_io_available()) return;
    storage_lock();
    b->session=storage_card_session();
    b->revision=storage_revision();
    b->position=recent->pos;
    b->primed=true;
    dash_title_t *title=b->titles;
    if (reading && *recent->path) {
        strcpy(b->reading_path,recent->path);
        title->revision=storage_path_revision(recent->path);
        if (inspect(title,recent)) refresh_reading_progress(b,recent,last,card,true);
    }
    storage_unlock();
    auto_cover(title);
    if (title->book.author_checked && title->art.pixels && title->art.ready &&
        title->art.source_revision==title->revision) b->next=1;
    if (!dash_books_current(b)) dash_books_release(b);
}

static void populate(dash_books_t *b,const dashboard_t *d,const reading_recent_t *recent,
                     const char *root,const char *file,uint32_t seed,
                     const shelf_t *layout,shelf_cache_t **cache) {
    b->scanned=true;
    if (app_home_grid_find_widget(&d->grid,APP_HOME_WIDGET_MINI_LIBRARY)>=0) {
        // Pick the mini-library before sorting for the shelf. Never retain
        // the scan itself across input or a card handoff.
        b->root=root;
        b->index_file=file;
        b->directory_revision=storage_directory_revision(root);
        b->index_revision=storage_path_revision(file);
        shelf_store_t s={0};
        shelf_store_scan(&s,root,file,recent);
        if (!s.damaged && !s.incomplete) {
            if (d->prefs.recent) {
                for (int k=0;k<READING_RECENT && *recent[k].path;k++) {
                    for (int j=0;j<s.count;j++) if (s.items[j].recent==READING_RECENT-(unsigned)k) {
                        if (!s.items[j].hidden) b->titles[++b->count].book=s.items[j];
                        break;
                    }
                }
            } else {
                unsigned seen=0;
                for (int j=0;j<s.count;j++) if (!s.items[j].hidden && s.items[j].size) {
                    seed=1664525u*seed+1013904223u;
                    unsigned index=seen<DASH_MINI?seen:((uint64_t)seed*(seen+1))>>32;
                    ++seen;
                    if (index<DASH_MINI) b->titles[index+1].book=s.items[j];
                }
                b->count=seen>DASH_MINI?DASH_MINI:seen;
                for (unsigned i=b->count;i>1;--i) {
                    seed=1664525u*seed+1013904223u;
                    unsigned j=1+(((uint64_t)seed*i)>>32);
                    book_shelf_entry_t temp=b->titles[i].book;
                    b->titles[i].book=b->titles[j].book;
                    b->titles[j].book=temp;
                }
            }
        }
        shelf_cache_seed(cache,layout,&s);
        shelf_store_release(&s);
    }
    for (unsigned i=1;i<=b->count;i++) {
        dash_title_t *title=b->titles+i;
        if (*title->book.path) title->revision=storage_path_revision(title->book.path);
    }
}
static void prepare(dash_title_t *t,shelf_store_t *store) {
    if (!*t->book.path) return;
    if (t->book.author_checked && t->art.pixels && t->art.ready && t->art.source_revision==t->revision) return;
    auto_cover(t);
    shelf_load_art(store,&t->book,t->art.pixels?&t->art:NULL);
}
bool dash_books_step(dash_books_t *b,const dashboard_t *d,const reading_recent_t *recent,
                     dash_excerpt_t *last,const char *card,const char *root,const char *file,uint32_t seed,
                     const shelf_t *layout,shelf_cache_t **cache) {
    if (!storage_card_io_available() || b->ready) return false;
    if (!b->primed) dash_books_prime(b,d,recent,last,card);
    if (!b->primed) return false;
    if (!b->scanned) {
        storage_lock();
        if (storage_card_io_available()) populate(b,d,recent,root,file,seed,layout,cache);
        storage_unlock();
    } else if (dash_books_current(b)) {
        shelf_store_t snapshot={.file=file,.root=root,.session=b->session,.revision=b->revision};
        prepare(b->titles+b->next,&snapshot);
        ++b->next;
    }
    if (!dash_books_current(b)) { dash_books_release(b); return false; }
    b->ready=b->next>b->count;
    return b->ready;
}
