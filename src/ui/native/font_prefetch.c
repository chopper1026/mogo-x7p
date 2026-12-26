// SPDX-License-Identifier: GPL-3.0-only
#ifdef MOGO_ACPU_FONT
#include "font_source.h"
#include "font_packets.h"
#include "epd_compute_pipe.h"
#include "platform/epd_memory.h"
#include "boards/board_service.h"
#include "mogo_memory.h"
#include "storage_internal.h"
#include "storage_file.h"
#include "mem_section.h"
#include <stdatomic.h>
#include <fcntl.h>
#include <unistd.h>

/* Single producer/consumer on the paint side (UI lends ownership to pg_draw).
 * Worker owns BUSY exclusively. Never pass a page, face, file or canvas pointer
 * across the handoff. Only the worker may close/reuse the compute session. */
enum { EMPTY, BUSY, READY };
static atomic_uint state,epoch;
static struct rt_semaphore work;
static bool started,disabled;
static unsigned sequence;
typedef struct {
    font_command_t command;
    char path[FONT_PATH_BYTES];
    uint32_t session,epoch,start;
    unsigned steps;
    bool opened,sent,seed;
    int error,fd;
    font_result_batch_t result;
} font_job_t;
L2_RET_BSS_SECT_BEGIN(reader_font_job)
static font_job_t job L2_RET_BSS_SECT(reader_font_job);
/* Exchange recent source blocks across the two independent CRF contexts.
 * The card lock serializes these copies. Neither side lends a cache pointer. */
typedef struct {
    crf_font_identity id;
    uint32_t pos,n;
    uint8_t data[CRF_CACHE_BLOCK_BYTES];
} source_block_t;
static source_block_t blocks[16] L2_RET_BSS_SECT(reader_font_job);
L2_RET_BSS_SECT_END

bool font_block_copy(const crf_font_identity *id,uint32_t pos,void *dst,size_t n) {
    for (unsigned i=0;i<16;i++) {
        const source_block_t *b=blocks+i;
        if (b->n==n && b->pos==pos && !memcmp(id,&b->id,sizeof *id)) {
            memcpy(dst,b->data,n);
            return true;
        }
    }
    return false;
}
void font_block_store(const crf_font_identity *id,uint32_t pos,const void *data,size_t n) {
    static unsigned next;
    if (!n || n>CRF_CACHE_BLOCK_BYTES) return;
    source_block_t *b=&blocks[next++%16];
    b->id=*id;
    b->pos=pos;
    b->n=n;
    memcpy(b->data,data,n);
}

static bool valid_card(void) {
    return storage_card_io_available() && !storage_release_requested() &&
        storage_session_valid(STORAGE_SD,job.session) &&
        storage_path_revision(job.path)==job.command.header.font.signature &&
        !storage_file_writers(job.path);
}
static bool cancelled(void) {
    return job.epoch!=atomic_load(&epoch) || board_power_pending() ||
           storage_release_requested() || native_ms()-job.start>=(job.seed?1500u:350u);
}

/* One platform-owned read-only descriptor per batch, independent of the UI.
 * storage_file_release refuses card handoff while the descriptor is live.
 * Never wait for IPC with the card lock held or lend the descriptor to ACPU. */
static int read_block(epd_compute_pipe_message_t *m,uint8_t *data) {
    const crf_font_identity *id=&job.command.header.font;
    if (m->handle!=1 || memcmp(m->values+1,id,sizeof *id) || m->size!=id->file_size ||
        m->offset>m->size || !m->length || m->length>CRF_CACHE_BLOCK_BYTES ||
        m->length>m->size-m->offset) return EPD_COMPUTE_INVALID;
    if (!storage_lock_for(rt_tick_from_millisecond(40))) {
        return EPD_COMPUTE_BUSY;
    }
    if (cancelled() || !valid_card()) {
        storage_unlock();
        return EPD_COMPUTE_CANCELLED;
    }
    /* Only complete byte ranges from the same immutable font qualify.
     * Outlines, straddling blocks and unfinished tables fall through. */
    bool table=fonts_table_copy(id,m->offset,data,m->length);
    if (table || font_block_copy(id,m->offset,data,m->length)) {
        storage_unlock();
        m->values[6]=CRF_OK;
        return EPD_COMPUTE_OK;
    }
    if (job.fd<0) job.fd=storage_file_owned_open(job.path,O_RDONLY,false);
    bool ok=job.fd>=0 && lseek(job.fd,(off_t)m->offset,SEEK_SET)==(off_t)m->offset &&
            read(job.fd,data,m->length)==(ssize_t)m->length;
    if (ok) font_block_store(id,m->offset,data,m->length);
    storage_unlock();
    if (!ok) return EPD_COMPUTE_CANCELLED;
    m->values[6]=CRF_OK;
    return EPD_COMPUTE_OK;
}

static int service(void *ctx,epd_compute_pipe_message_t *m,uint8_t *data) {
    (void)ctx;
    int rc=EPD_COMPUTE_INVALID;
    if (cancelled()) rc=EPD_COMPUTE_CANCELLED;
    else if (m->values[0]==EPD_FONT_VERSION) {
        if (m->operation==EPD_PIPE_READ) rc=read_block(m,data);
        else if (m->operation==EPD_PIPE_OUTPUT && !job.opened && m->length==sizeof(epd_font_output_t)) {
            epd_font_output_t h;
            memcpy(&h,data,sizeof h);
            if (h.version==EPD_FONT_VERSION && h.bytes==sizeof h && !h.request_id &&
                h.status==CRF_OK && h.flags==(EPD_FONT_OUTPUT_OPEN|EPD_FONT_OUTPUT_FINAL) &&
                !h.completed && !h.total && !h.first && !h.bitmap_bytes &&
                !memcmp(&h.font,&job.command.header.font,sizeof h.font)) {
                job.opened=true;
                rc=EPD_COMPUTE_OK;
            }
        } else if (m->operation==EPD_PIPE_OUTPUT && job.sent &&
                   font_packet_append(&job.result,&job.command,data,m->length))
            rc=EPD_COMPUTE_OK;
    }
    return job.error=rc;
}

static epd_compute_pipe_host_t pipe_handle;
static crf_font_identity pinned;
static bool reusable;

static int shutdown_font(void) {
    reusable=false;
    return epd_compute_pipe_shutdown(&pipe_handle);
}
static int render_batch(void) {
    epd_font_command_t *cmd=&job.command.header;
    if (pipe_handle && (!reusable || memcmp(&pinned,&cmd->font,sizeof pinned))) {
        int rc=shutdown_font();
        if (rc!=EPD_COMPUTE_OK) return rc;
    }
    if (cancelled()) return EPD_COMPUTE_CANCELLED;
    job.opened=pipe_handle!=NULL;
    if (!pipe_handle) {
        epd_font_open_t open={.version=EPD_FONT_VERSION,.bytes=sizeof open,
            .font=cmd->font,.handle=1,.cache_bytes=128*1024};
        epd_compute_pipe_message_t m={.operation=EPD_PIPE_OPEN,.values={EPD_FONT_VERSION}};
        int rc=epd_compute_pipe_open(EPD_FONT_COMPONENT,EPD_FONT_VERSION,EPD_COMPUTE_BACKGROUND,
                                     &m,&open,sizeof open,&pipe_handle);
        if (rc!=EPD_COMPUTE_OK) return rc;
        pinned=cmd->font;
    }
    while (!cancelled() && job.steps<256) {
        const epd_compute_pipe_message_t *next=epd_compute_pipe_result(pipe_handle);
        if (next->operation==EPD_PIPE_COMMAND) {
            if (!job.opened || next->values[0]!=EPD_FONT_VERSION) return EPD_COMPUTE_INVALID;
            if (job.sent) {
                /* COMMAND after FINAL acknowledges the last output. */
                if (job.result.received!=cmd->count) return EPD_COMPUTE_INVALID;
                reusable=true;
                return EPD_COMPUTE_OK;
            }
            epd_compute_pipe_message_t m={.operation=EPD_PIPE_COMMAND,.values={EPD_FONT_VERSION}};
            int rc=epd_compute_pipe_command(pipe_handle,&m,&job.command,cmd->bytes);
            if (rc!=EPD_COMPUTE_OK) return rc;
            job.sent=true;
        }
        ++job.steps;
        int rc=epd_compute_pipe_step(pipe_handle,service,NULL);
        if (job.error) return job.error;
        if (rc!=EPD_COMPUTE_MORE) return rc==EPD_COMPUTE_OK?EPD_COMPUTE_INVALID:rc;
    }
    return EPD_COMPUTE_CANCELLED;
}

static void font_worker(void *arg) {
    (void)arg;
    for (;;) {
        int timeout=pipe_handle?rt_tick_from_millisecond(900):RT_WAITING_FOREVER;
        if (rt_sem_take(&work,timeout)!=RT_EOK || atomic_load(&state)!=BUSY) {
            if (pipe_handle) shutdown_font();
            continue;
        }
        job.fd=-1;
        int rc=render_batch();
        if (job.fd>=0) {
            if (!storage_file_owned_close(job.fd) && !rc) rc=EPD_COMPUTE_CANCELLED;
            job.fd=-1;
        }
        if (!rc && (cancelled() || !valid_card())) rc=EPD_COMPUTE_CANCELLED;
        if (rc && pipe_handle) shutdown_font();
        atomic_store(&state,rc?EMPTY:READY);
    }
}
static bool start_worker(void) {
    if (started) return true;
    if (rt_sem_init(&work,"ft_job",0,RT_IPC_FLAG_FIFO)!=RT_EOK) return false;
    rt_thread_t task=epd_thread_create_psram("ft_acpu",font_worker,NULL,12*1024,22,5);
    if (!task || rt_thread_startup(task)!=RT_EOK) {
        if (task) rt_thread_delete(task);
        rt_sem_detach(&work);
        return false;
    }
    return started=true;
}

static void retire(void) {
    if (atomic_load(&state)!=READY) return;
    atomic_store(&state,EMPTY);
}
void font_prefetch_cancel(void) {
    atomic_fetch_add(&epoch,1);
    retire();
    if (started) rt_sem_release(&work);
}

static bool begin_plan(font_plan_t *plan,bool seed) {
    const font_source_t *src=fonts_source(FONT_READER);
    *plan=(font_plan_t){0};
    if (!src || disabled || atomic_load(&state)==BUSY ||
        mogo_available()<font_plan_reserve(seed,started) ||
        board_power_pending() || storage_release_requested()) return false;
    plan->generation=src->id.generation;
    return true;
}
bool font_prefetch_begin(font_plan_t *plan) { return begin_plan(plan,false); }

void font_prefetch_add(font_plan_t *plan,uint32_t cp,unsigned px) {
    if (cp>=0x80 && !fonts_reader_cached(cp,px,plan->generation))
        font_plan_insert(plan,cp,px);
}
static void submit(const font_plan_t *plan,bool seed) {
    if (plan->count<4 || plan->count>FONT_BATCH || atomic_load(&state)==BUSY || !start_worker()) return;
    retire();
    crf_font_identity id;
    if (!fonts_snapshot_reader(job.path,&job.session,&id) || id.generation!=plan->generation)
        return;
    if (!++sequence) ++sequence;
    job.command.header=(epd_font_command_t){.version=EPD_FONT_VERSION,.request_id=sequence,
        .bytes=sizeof(epd_font_command_t)+plan->count*sizeof(crf_codepoint),.font=id,
        .operation=EPD_FONT_RENDER,.count=plan->count,.style={.size_px=plan->px}};
    for (unsigned i=0;i<plan->count;i++) job.command.codes[i]=(crf_codepoint){plan->codes[i],0};
    job.result.received=job.result.used=job.steps=0;
    job.seed=seed;
    job.sent=false;
    job.error=0;
    job.epoch=atomic_load(&epoch);
    job.start=native_ms();
    atomic_store(&state,BUSY);
    rt_sem_release(&work);
}

void font_prefetch_submit(const font_plan_t *plan,bool valid) {
    if (valid) submit(plan,false);
}

/* Let file counts, the font index and the shelf finish first. Validate
 * actual ACPU pixels against local rasterization only during dashboard idle.
 * A failed comparison disables further remote painting for this boot. */
static unsigned checked;
static uint32_t verified;
bool font_prefetch_idle(unsigned px) {
    static uint32_t seeded;
    static const uint16_t common[]={0xff0c,0x3002,0x201c,0x201d,0x3001,0x7684,0x4e00,0x4e86,
                                    0x662f,0x6211,0x4e0d,0x5728,0x4eba,0x6709,0x4ed6,0x8fd9};
    font_plan_t plan;
    if (!begin_plan(&plan,true)) return false;
    if (seeded!=plan.generation) {
        seeded=plan.generation;
        checked=0;
        for (unsigned i=0;i<sizeof common/sizeof *common;i++) font_prefetch_add(&plan,common[i],px);
        submit(&plan,true);
        return false;
    }
    if (atomic_load(&state)!=READY || !job.seed || job.epoch!=atomic_load(&epoch) ||
        job.command.header.font.generation!=seeded || verified==seeded || !valid_card()) return false;
    const font_source_t *src=fonts_source(FONT_READER);
    const crf_glyph *g=&job.result.glyphs[checked++];
    if (g->bitmap_size && !fonts_verify_glyph(src,job.command.header.style.size_px,*g,
                            job.result.baseline,job.result.pixels+g->bitmap_offset)) disabled=true;
    if (!disabled && checked<job.result.received) return true;
    if (disabled) font_prefetch_cancel();
    else verified=seeded;
    return false;
}

bool font_prefetch_take(const crf_font_identity *id,uint32_t cp,unsigned px,
                        crf_glyph *glyph,int *baseline,uint8_t *mask,size_t capacity) {
    if (disabled || atomic_load(&state)!=READY || (job.seed && verified!=id->generation) || job.epoch!=atomic_load(&epoch) ||
        px!=job.command.header.style.size_px || memcmp(id,&job.command.header.font,sizeof *id)) return false;
    for (unsigned i=0;i<job.result.received;i++) {
        const crf_glyph *g=job.result.glyphs+i;
        if (g->codepoint!=cp || !g->bitmap_size || g->bitmap_size>capacity) continue;
        if (!valid_card()) return false;
        memcpy(mask,job.result.pixels+g->bitmap_offset,g->bitmap_size);
        *glyph=*g;
        glyph->bitmap_offset=0;
        *baseline=job.result.baseline;
        return true;
    }
    return false;
}
#endif
