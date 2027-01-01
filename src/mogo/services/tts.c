// 双路合成，按原文顺序交给单一播放器。/ Two synthesis workers, one ordered playback queue.
#include "tts.h"
#include "tts_recovery.h"
#include "tts_key.h"
#include "tts_speed.h"
#include "tts_text.h"
#include "tts_runtime.h"
#include "mogo_memory.h"
#include <stdatomic.h>
#include <limits.h>
#include <string.h>

// 只在主任务改动排版。双槽的当前页在扬声器消费页尾前不会被重写。
// Layout stays on the UI task. A text slot is reusable only after the speaker reaches the page boundary.
// 每块 24 ms。首播 6 秒、断流后约 8 秒。单路与双路补充阈值独立于队列容量。
// Each block spans 24 ms. Start at 6 s, recover at ~8 s, and bound lookahead independently of capacity.
enum { PAGE_LIMIT=16384, BLOCKS=2048, VERIFY_BLOCKS=512, START_BLOCKS=250, RESUME_BLOCKS=333,
       REFILL_BLOCKS=750, PARALLEL_BLOCKS=375, VERIFY_START_BLOCKS=32, TURN_LEAD=18, AHEAD_TURN_LEAD=34,
       SLOW_START_BLOCKS=500, SLOW_REFILL_BLOCKS=1000, SLOW_PARALLEL_BLOCKS=750,
       LANES=2, MAX_SAMPLES=64*16000, VERIFY_MAX_SAMPLES=12*16000,
       CHUNK_BLOCKS=25, CHUNK_SAMPLES=CHUNK_BLOCKS*TTS_OUTPUT,
       MAX_CHUNKS=(MAX_SAMPLES+CHUNK_SAMPLES-1)/CHUNK_SAMPLES };
_Static_assert(RESUME_BLOCKS < PARALLEL_BLOCKS && PARALLEL_BLOCKS < REFILL_BLOCKS &&
               REFILL_BLOCKS < BLOCKS, "invalid playback watermarks");
typedef struct { size_t length; bool chapter_head; char bytes[PAGE_LIMIT]; } page_t;
static page_t *pages;
static atomic_uint supplied, offered, confirmed;
static atomic_bool turn_due, book_end;
static unsigned visible;
static atomic_uint played_page, played_offset;

typedef struct {
    const int16_t *samples;
    int16_t *release; // 每块缓冲的最后一个队列项交还所有权。/ Only the last entry owns the allocation.
    uint16_t count; // 零表示页尾。/ Zero marks a page boundary.
    uint16_t page;  // 来源页序号，用于句级断点。/ Source page sequence for phrase resume.
    uint16_t offset;// 来源句在页内字节偏移。/ Source phrase byte offset within the page.
} pcm_block_t;

// 主任务只在首次启动时初始化。信号跨会话有效，停止与退出并发时不访问已释放的任务或堆。
// Initialize once on the UI task. Signals outlive sessions so stop never targets a freed task or job.
enum { SOURCE, PLAYER, WORKER, SIGNAL_COUNT=WORKER+LANES };
static void wake(unsigned id) { tts_signal(id); }
static void wait_for_event(unsigned id) { tts_wait(id); }

typedef struct session session_t;
typedef struct {
    session_t *owner;
    tts_clip_t input;
    int16_t *chunks[MAX_CHUNKS];
    unsigned event;
    size_t pcm_cap;
    char text[TTS_PHRASE_BYTES];
    size_t length, split, copied, start_offset;
    unsigned source_page;
    bool boundary;
    atomic_uint samples;
    atomic_bool run, quit, exited;
    tts_fetch_result_t result;
} lane_t;

struct session {
    uint32_t card;
    char key[TTS_KEY_BYTES];
    unsigned voice;
    unsigned lanes;
    unsigned queue_blocks;
    int64_t fetch_begin;
    atomic_bool slow;
    size_t start_offset;
    bool verify_only;
    lane_t lane[LANES];
    pcm_block_t *queue;
    atomic_uint produced, consumed, markers;
    unsigned reclaimed;
    atomic_bool prepared, finished, returned;
    atomic_int error;
};

static void *audio_alloc(size_t bytes) {
    return mogo_alloc(bytes);
}

static atomic_uint live_chunks;
static int16_t *new_chunk(void) {
    unsigned before=atomic_fetch_add(&live_chunks,1);
    int16_t *p=before<96 ? audio_alloc(CHUNK_SAMPLES*sizeof(int16_t)) : NULL;
    if (!p) atomic_fetch_sub(&live_chunks,1);
    return p;
}

static void release_chunk(int16_t *p) {
    if (p) { mogo_free(p); atomic_fetch_sub(&live_chunks,1); }
}

static atomic_bool busy;
static atomic_bool cancel;
static atomic_bool pause_req;
static atomic_bool abort_fetch;
static atomic_int state;
static unsigned voice;
static atomic_uint volume = 40;
static atomic_uint speed = 100;

bool tts_busy(void) { return atomic_load(&busy); }
tts_state_t tts_state(void) { return tts_busy() && atomic_load(&cancel) ? TTS_STOPPING : atomic_load(&state); }
unsigned tts_voice(void) { return voice; }
void tts_set_defaults(unsigned voice_index, unsigned volume_pct) {
    if (!tts_busy() && voice_index < tts_voice_count()) voice = voice_index;
    tts_set_volume(volume_pct);
}
void tts_select_voice(unsigned index) {
    if (!tts_busy() && index<tts_voice_count()) {
        voice=index;
        atomic_store(&state,TTS_IDLE);
    }
}
unsigned tts_volume(void) { return atomic_load(&volume); }
void tts_set_volume(unsigned volume_pct) {
    if (volume_pct > 100) volume_pct = 100;
    volume_pct = ((volume_pct + 5u) / 10u) * 10u;
    if (volume_pct > 100) volume_pct = 100;
    atomic_store(&volume, volume_pct);
}
void tts_adjust_volume(bool increase) {
    unsigned v=tts_volume();
    if (increase && v<100) atomic_store(&volume,v+10);
    if (!increase && v>0) atomic_store(&volume,v-10);
}
size_t tts_speed_count(void) { return tts_speed_preset_count(); }
unsigned tts_speed_value(size_t index) { return tts_speed_preset_value(index); }
const char *tts_speed_label(size_t index) { return tts_speed_preset_label(index); }
const char *tts_speed_current_label(void) { return tts_speed_label_for(tts_speed()); }
unsigned tts_speed(void) { return atomic_load(&speed); }
void tts_set_speed(unsigned speed_pct) {
    unsigned snapped = tts_speed_snap(speed_pct);
    if (atomic_exchange(&speed, snapped) != snapped && tts_busy()) wake(SOURCE);
}
bool tts_text_speakable(const char *text, size_t length) {
    return tts_has_speakable_text(text, length);
}

// 高倍速下放大缓存与翻页提前量，保证等价墙钟余量；1.0× 及以下保持原有阈值。
// Scale watermarks and turn lead for faster playback to keep wall-clock margin; <=1.0x stays exact.
static unsigned scale_full(unsigned base, unsigned spd, unsigned cap) {
    if (spd <= 100u) return base;
    unsigned v = (base * spd + 50u) / 100u;
    return v > cap ? cap : v;
}
static unsigned scale_mild(unsigned base, unsigned spd, unsigned cap) {
    if (spd <= 100u) return base;
    unsigned v = base + (base * (spd - 100u) + 100u) / 200u;
    return v > cap ? cap : v;
}
static unsigned start_blocks_for(const session_t *job, unsigned spd) {
    return job->verify_only ? VERIFY_START_BLOCKS : scale_mild(START_BLOCKS, spd, SLOW_START_BLOCKS);
}
static unsigned slow_start_blocks_for(unsigned spd) {
    return scale_mild(SLOW_START_BLOCKS, spd, 750u);
}
static unsigned resume_blocks_for(const session_t *job, unsigned spd) {
    return job->verify_only ? VERIFY_START_BLOCKS : scale_mild(RESUME_BLOCKS, spd, 500u);
}
static unsigned refill_blocks_for(bool slow, unsigned spd) {
    return slow ? scale_full(SLOW_REFILL_BLOCKS, spd, 1700u) : scale_full(REFILL_BLOCKS, spd, 1500u);
}
static unsigned parallel_blocks_for(bool slow, unsigned spd) {
    return slow ? scale_full(SLOW_PARALLEL_BLOCKS, spd, 1200u) : scale_full(PARALLEL_BLOCKS, spd, 750u);
}
static unsigned turn_lead_for(bool ahead, unsigned spd) {
    return scale_full(ahead ? AHEAD_TURN_LEAD : TURN_LEAD, spd, 80u);
}
static void request_stop(bool pause) {
    if (!tts_busy()) return;
    atomic_store(&pause_req,pause);
    atomic_store(&cancel,true);
    wake(PLAYER);
    wake(SOURCE);
}
void tts_pause(void) { request_stop(true); }
void tts_stop(void) { request_stop(false); }
void tts_clear_state(void) {
    if (!tts_busy()) atomic_store(&state, TTS_IDLE);
}
size_t tts_resume_offset(void) {
    return atomic_load(&played_page) == visible ? atomic_load(&played_offset) : 0;
}
static bool cancelled(void) { return atomic_load(&cancel); }

static bool fetch_cancelled(void) { return cancelled() || atomic_load(&abort_fetch); }

static bool readable(const char *text,size_t length) {
    return text && length && length<=PAGE_LIMIT;
}

static void supply(unsigned index,const char *text,size_t length,bool chapter_head) {
    page_t *p=&pages[index%2];
    p->length=length;
    p->chapter_head=chapter_head;
    if (length) memcpy(p->bytes,text,length);
    atomic_store(&supplied,index+1);
}

static bool prefetch(const char *text,size_t length,bool chapter_head) {
    if (!tts_busy() || cancelled() || atomic_load(&book_end)) return false;
    bool supplied_next=atomic_load(&supplied)==visible+1 && readable(text,length);
    if (supplied_next) supply(visible+1,text,length,chapter_head);
    // 主任务已决定本页是否有相邻页，避免短页在预读前抢跑。
    // Publish the offer even if the layout has no eligible adjacent page.
    atomic_store(&offered,visible+1);
    wake(SOURCE);
    return supplied_next;
}

void tts_prefetch_page(const char *text,size_t length) {
    prefetch(text,length,false);
}

bool tts_prefetch_chapter(const char *text,size_t length) {
    // The current page can synthesize while the UI obtains a separate chapter.
    return prefetch(text,length,true);
}

bool tts_turn_due(void) {
    return tts_busy() && !cancelled() && atomic_load(&turn_due);
}

static bool page_matches(unsigned index,const char *text,size_t length) {
    const page_t *page=&pages[index%2];
    return page->length==length && (!length || (text && !memcmp(page->bytes,text,length)));
}

bool tts_pages_match(const char *text,size_t length,const char *next,size_t next_length) {
    return tts_busy() && !cancelled() && page_matches(visible,text,length) &&
           (atomic_load(&supplied)==visible+1 || page_matches(visible+1,next,next_length));
}

bool tts_confirm_preview(const char *text,size_t length) {
    if (!tts_turn_due() || atomic_load(&supplied)<=visible+1 ||
        !readable(text,length) || !page_matches(visible+1,text,length)) return false;
    atomic_store(&confirmed,visible+1);
    wake(PLAYER);
    return true;
}

void tts_finish_book(void) {
    if (!tts_turn_due()) return;
    if (atomic_load(&supplied)>visible+1) { tts_stop(); return; }
    atomic_store(&book_end,true);
    atomic_store(&turn_due,false);
    wake(PLAYER);
    wake(SOURCE);
}

void tts_page_advanced(const char *text,size_t length) {
    if (!tts_turn_due()) return;
    ++visible;
    if ((length && !readable(text,length)) || atomic_load(&supplied)<visible) {
        tts_stop();
        return;
    }
    if (atomic_load(&supplied)==visible) supply(visible,text,length,false);
    else if (!page_matches(visible,text,length)) {
        // 换章或排版变更时绝不能播放不匹配的预读页。/ Never play stale text after a layout change.
        tts_stop();
        return;
    }
    atomic_store(&turn_due,false);
    wake(PLAYER);
    wake(SOURCE);
}

// 仅协调任务释放已播缓冲，实时播放任务不分配也不释放。/ Reclaim outside the real-time player.
static void reclaim(session_t *job,unsigned end) {
    while (job->reclaimed!=end) {
        pcm_block_t *block=&job->queue[job->reclaimed++%job->queue_blocks];
        release_chunk(block->release);
    }
}

static bool append_pcm(session_t *job,lane_t *lane,const int16_t *pcm,size_t count,int16_t *release) {
    if (count>TTS_OUTPUT) return false;
    unsigned n=atomic_load(&job->produced);
    while (n-atomic_load(&job->consumed)>=job->queue_blocks) {
        if (fetch_cancelled()) return false;
        wait_for_event(SOURCE);
    }
    if (fetch_cancelled()) return false;
    unsigned consumed=atomic_load(&job->consumed);
    reclaim(job,consumed);
    pcm_block_t *block=&job->queue[n%job->queue_blocks];
    block->samples=pcm;
    block->release=release;
    block->count=count;
    block->page=(uint16_t)lane->source_page;
    block->offset=(uint16_t)lane->start_offset;
    if (!count) atomic_fetch_add(&job->markers,1);
    atomic_store(&job->produced,n+1);
    unsigned depth=n+1-consumed;
    unsigned spd=tts_speed();
    unsigned start_thr=start_blocks_for(job,spd);
    unsigned resume_thr=resume_blocks_for(job,spd);
    unsigned slow_thr=slow_start_blocks_for(spd);
    if (!count || release || depth==1 || depth==start_thr || depth==resume_thr || depth==slow_thr) wake(PLAYER);
    return true;
}

typedef struct {
    int16_t tail[240];
    tts_gain_t gain;
    bool recover;
    size_t used;
    tts_state_t err;
} player_out_t;

static tts_state_t player_write(player_out_t *out) {
    if (out->recover) {
        tts_state_t result=tts_output_recover();
        if (result!=TTS_IDLE) return result;
        out->gain=(tts_gain_t){0};
        out->recover=false;
    }
    tts_render_pcm(&out->gain,out->tail,out->used,tts_volume());
    return tts_output_write(out->tail,out->used);
}
static bool player_emit(const int16_t *samples, size_t count, void *ctx) {
    player_out_t *out = ctx;
    while (count) {
        size_t take = 240 - out->used;
        if (take > count) take = count;
        memcpy(out->tail + out->used, samples, take * sizeof(*samples));
        samples += take;
        count -= take;
        out->used += take;
        if (out->used == 240) {
            if (cancelled()) return false;
            out->err = player_write(out);
            if (out->err != TTS_IDLE) return false;
            out->used = 0;
        }
    }
    return true;
}

// 拼齐 15 ms 的 DMA 块，并按当前倍速实时做变速不变调。句子边界不插静音，也不关闭功放。
// Feed full 15 ms DMA blocks with live pitch-preserving speed scaling, without padding or cycling the amp.
static void player(void *arg) {
    session_t *job=arg;
    unsigned n=0,threshold=start_blocks_for(job,tts_speed()),signalled=UINT_MAX;
    unsigned boundaries=0,page_start=0;
    tts_recovery_t recovery={0};
    unsigned measured=0,buffered=0;
    bool recovering=false;
    int64_t last_fast_resume=-30000000LL;
    player_out_t out={.used=0,.err=TTS_IDLE};
    tts_speed_t stretcher;
    tts_speed_init(&stretcher);
    bool opened=false;
    tts_state_t err=TTS_IDLE;
    // 发送付费请求前落实 DMA 分配。首次写入才开启功放。
    // Reserve the DMA channel before any billable POST. The amplifier stays muted until the first write.
    if (cancelled() || atomic_load(&job->finished)) goto close;
    err=tts_output_open(cancelled);
    if (err!=TTS_IDLE) goto failed;
    opened=true;
    atomic_store(&job->prepared,true);
    wake(SOURCE);
    while (!cancelled() && !atomic_load(&job->error)) {
        bool finished=atomic_load(&job->finished);
        unsigned available=atomic_load(&job->produced)-n;
        unsigned spd=tts_speed();
        // Sample while loading as well, so deliberate silence cannot trigger a second wait.
        bool starved=tts_output_starved();
        if (starved && !job->verify_only) out.recover=true;
        bool low=false;
        if (starved && !finished && !threshold && !job->verify_only &&
            tts_recovery_low(available,spd) && !atomic_load(&job->markers)) {
            for (unsigned i=0;i<job->lanes;++i)
                if (atomic_load(&job->lane[i].run)) low=true;
        }
        bool stall=(!available || low) && !finished && !threshold;
        if (!available && finished) break;
        if (stall) {
            threshold=resume_blocks_for(job,spd);
            recovery=(tts_recovery_t){0};
            measured=buffered=0;
            recovering=!job->verify_only && !atomic_load(&job->slow) &&
                       tts_clock_us()-last_fast_resume>=30000000LL;
            if (!atomic_load(&book_end)) atomic_store(&state,TTS_LOADING);
        }
        // 首批音频若耗时超过 1.5 倍墙钟播报时长，扩大起播余量并提前安排后续请求。
        // If initial buffering took >= 1.5x its wall-clock playback duration, widen start and refill margins.
        unsigned base_start=start_blocks_for(job,spd);
        if (!job->verify_only && threshold==base_start && available>=threshold && !finished &&
            !atomic_load(&job->markers)) {
            int64_t slow_limit=(int64_t)base_start*36000LL*100LL/(int64_t)spd;
            if (tts_clock_us()-job->fetch_begin>=slow_limit) {
                threshold=slow_start_blocks_for(spd);
                atomic_store(&job->slow,true);
                wake(SOURCE);
            }
        }
        // Count actual samples, not page markers or padded 24 ms blocks. No new requests.
        if (recovering && available && available<threshold && !finished && !atomic_load(&job->markers)) {
            while (measured<available) {
                buffered+=job->queue[(n+measured)%job->queue_blocks].count;
                ++measured;
            }
            int64_t now=tts_clock_us();
            if (tts_recovery_ready(&recovery,buffered,spd,now)) {
                threshold=0;
                last_fast_resume=now;
            }
        }
        // 短页已有页尾时无需等待下一页合成完毕。/ A complete short page can play on its own.
        if (!available || (!finished && available<threshold && !atomic_load(&job->markers))) {
            wait_for_event(PLAYER);
            continue;
        }
        threshold=0;
        recovering=false;
        // 已预读相邻正文且本页已播放足够长时，为主任务预留约 0.8 秒墙钟提前量。
        // Keep ~0.8 s wall-clock turn lead for prefetched pages after sufficient playback, scaled by speed.
        // After an exact preview match we can feed a bounded prefix during
        // refresh (2 × speed percent blocks = ~4.8 s at any preset).
        // Keep the existing turn pending until the UI acknowledges.
        // Never consume a second marker or reuse a page slot speculatively.
        if (signalled==UINT_MAX && atomic_load(&turn_due)) {
            if (n-page_start>=2u*spd || !job->queue[n%job->queue_blocks].count) {
                while (atomic_load(&turn_due) && !cancelled() && !atomic_load(&job->error))
                    wait_for_event(PLAYER);
                continue;
            }
        } else if (!job->verify_only && signalled==UINT_MAX && atomic_load(&job->markers) &&
            (n || !job->queue[n%job->queue_blocks].count)) {
            unsigned ahead_lead=turn_lead_for(true,spd);
            unsigned lead=n-page_start>=ahead_lead && atomic_load(&supplied)>boundaries+1
                          ? ahead_lead : turn_lead_for(false,spd);
            for (unsigned i=0;i<available && i<=lead;++i) {
                if (job->queue[(n+i)%job->queue_blocks].count) continue;
                signalled=n+i;
                atomic_store(&turn_due,true);
                break;
            }
        }
        pcm_block_t *block=&job->queue[n%job->queue_blocks];
        if (!block->count) {
            if (!job->verify_only) {
                while (atomic_load(&turn_due) && atomic_load(&confirmed)<=boundaries &&
                       !cancelled() && !atomic_load(&job->error))
                    wait_for_event(PLAYER);
            }
            ++boundaries;
            page_start=n+1;
            atomic_fetch_sub(&job->markers,1);
            signalled=UINT_MAX;
        } else {
            atomic_store(&state,TTS_PLAYING);
            if (!job->verify_only) {
                atomic_store(&played_page, block->page);
                atomic_store(&played_offset, block->offset);
            }
            if (!tts_speed_process(&stretcher,spd,block->samples,block->count,player_emit,&out)) {
                if (cancelled()) goto close;
                err=out.err!=TTS_IDLE ? out.err : TTS_AUDIO_ERROR;
                goto failed;
            }
        }
        bool release=block->release!=NULL;
        atomic_store(&job->consumed,++n);
        // 每交还一片或越过水位才唤醒协调任务。/ Wake on slab returns and refill thresholds.
        unsigned left=atomic_load(&job->produced)-n;
        bool slow=atomic_load(&job->slow);
        unsigned refill=refill_blocks_for(slow,spd);
        unsigned parallel=parallel_blocks_for(slow,spd);
        if (left+1==job->queue_blocks || left+1==refill || left+1==parallel ||
            !left || release) wake(SOURCE);
    }
    if (!cancelled() && !atomic_load(&job->error)) {
        if (!tts_speed_flush(&stretcher,player_emit,&out)) {
            if (cancelled()) goto close;
            err=out.err!=TTS_IDLE ? out.err : TTS_AUDIO_ERROR;
            goto failed;
        }
        if (out.used && (err=player_write(&out))!=TTS_IDLE) goto failed;
    }
    goto close;
failed:
    atomic_store(&job->error,err);
    atomic_store(&abort_fetch,true);
close:
    if (opened && !tts_output_close(!cancelled() && !atomic_load(&job->error)) && !cancelled())
        atomic_store(&job->error,TTS_WRITE_ERROR);
    atomic_store(&job->returned,true);
    wake(SOURCE);
}

// 每路只有一个写者。先发布已完成的采样数，任务返回后才能复用文本和缓冲。
// Each worker publishes immutable sample prefixes. Reuse a slot only after the task releases it.
static bool stage_pcm(const int16_t *pcm,size_t count,void *ctx) {
    lane_t *lane=ctx;
    unsigned n=atomic_load(&lane->samples);
    if (fetch_cancelled() || count>lane->pcm_cap-n) return false;
    while (count) {
        unsigned index=n/CHUNK_SAMPLES,offset=n%CHUNK_SAMPLES;
        if (!lane->chunks[index]) {
            lane->chunks[index]=new_chunk();
            if (!lane->chunks[index]) {
                atomic_store(&lane->owner->error,TTS_NO_MEMORY);
                atomic_store(&abort_fetch,true);
                wake(PLAYER);
                wake(SOURCE);
                return false;
            }
        }
        size_t take=CHUNK_SAMPLES-offset;
        if (take>count) take=count;
        memcpy(lane->chunks[index]+offset,pcm,take*sizeof(*pcm));
        n+=take;
        pcm+=take;
        count-=take;
        if (n%CHUNK_SAMPLES==0) {
            atomic_store(&lane->samples,n);
            wake(SOURCE);
        }
    }
    atomic_store(&lane->samples,n);
    return true;
}

static void synth(void *arg) {
    lane_t *lane=arg;
    session_t *job=lane->owner;
    for (;;) {
        wait_for_event(lane->event);
        if (atomic_load(&lane->quit)) break;
        if (!atomic_load(&lane->run)) continue;
        lane->result=tts_fetch(job->key,job->voice,lane->text,lane->length,&lane->input,fetch_cancelled);
        atomic_store(&lane->run,false);
        wake(SOURCE);
    }
    atomic_store(&lane->exited,true);
    wake(SOURCE);
}

typedef struct { unsigned page; size_t pos; } cursor_t;
typedef enum { PLAN_WAIT, PLAN_READY, PLAN_INVALID } plan_t;

static plan_t plan_phrase(lane_t *lane,cursor_t *cursor) {
    unsigned ready=atomic_load(&offered);
    for (;;) {
        unsigned page=cursor->page;
        if (!ready || page>=atomic_load(&supplied)) return PLAN_WAIT;
        const page_t *p=&pages[page%2];
        size_t pos=cursor->pos;
        while (pos<p->length && (unsigned char)p->bytes[pos]<=32) ++pos;
        size_t remain=p->length-pos;
        size_t len=tts_phrase(p->bytes+pos,remain);
        if ((!len && remain) || len>sizeof(lane->text)) return PLAN_INVALID;
        bool end=len==remain;
        // 在保持原始字节偏移不变的前提下净化正文；若本页尾部不含可朗读字，不跨页拼接。
        // Sanitize outgoing text while preserving raw offsets; do not join across a non-speakable page tail.
        size_t clean_left=len ? tts_sanitize_phrase(p->bytes+pos,len,lane->text,sizeof(lane->text)) : 0;
        // 已预读页最后一句等待它成为可见页，届时才知道能否续接下一页。
        // Hold back the final phrase of an ahead page until its own successor is known.
        // A short title page can consist entirely of one unpunctuated phrase.
        if (clean_left && end && page>=ready && !(p->chapter_head && !cursor->pos) &&
            !tts_sentence_complete(p->bytes+pos,len)) return PLAN_WAIT;
        size_t extra=0;
        if (clean_left && end && atomic_load(&supplied)>page+1) {
            const page_t *next=&pages[(page+1)%2];
            if (!next->chapter_head) extra=tts_continuation(p->bytes+pos,len,next->bytes,next->length);
            if (extra>sizeof(lane->text)-len) return PLAN_INVALID;
        }
        size_t clean_total=clean_left;
        if (extra) {
            char raw[TTS_PHRASE_BYTES];
            memcpy(raw,p->bytes+pos,len);
            memcpy(raw+len,pages[(page+1)%2].bytes,extra);
            clean_total=tts_sanitize_phrase(raw,len+extra,lane->text,sizeof(lane->text));
        }
        lane->length=clean_total;
        lane->split=(extra && clean_left && clean_left<clean_total) ? clean_left : 0;
        lane->source_page=page;
        lane->start_offset=pos;
        lane->boundary=end;
        lane->copied=0;
        lane->result=TTS_FETCH_OK;
        atomic_store(&lane->samples,0);
        if (end) { ++cursor->page; cursor->pos=extra; }
        else cursor->pos=pos+len;
        // 整段净化后为空且非页尾时直接跳过，避免向云端发无效符号请求。
        // Skip mid-page phrases that sanitize to empty instead of issuing useless requests.
        if (!lane->length && !end) continue;
        return PLAN_READY;
    }
}

// MiMo 不返回逐字时间。跨页句子一次合成，文字比例仅用于画面切换，不切开声音。
// No word timings are available. Estimate a display marker only, without splitting synthesis or PCM.
static size_t turn_sample(const lane_t *lane,size_t samples) {
    size_t left=0,total=0;
    for (size_t i=0;i<lane->length;++i) {
        if (((unsigned char)lane->text[i]&0xc0)==0x80 || (unsigned char)lane->text[i]<=32) continue;
        ++total;
        if (i<lane->split) ++left;
    }
    return total ? samples*left/total : samples;
}

static tts_state_t fetch_pages(session_t *job) {
    cursor_t cursor={.page=0,.pos=job->start_offset};
    unsigned head=0,tail=0;
    while (!fetch_cancelled()) {
        reclaim(job,atomic_load(&job->consumed));
        while (tail-head<job->lanes && !fetch_cancelled()) {
            unsigned queued=atomic_load(&job->produced)-atomic_load(&job->consumed);
            bool slow=atomic_load(&job->slow);
            unsigned spd=tts_speed();
            unsigned limit=head==tail ? refill_blocks_for(slow,spd) : parallel_blocks_for(slow,spd);
            if (queued>=limit) break;
            // 下一路已经出错时，不再为后文发起付费请求。/ Stop speculative work after a known error.
            lane_t *prior=&job->lane[head%job->lanes];
            if (head!=tail) {
                if (!atomic_load(&prior->run) && prior->result!=TTS_FETCH_OK) break;
                // 跨页句必须全部到达才能确定页界。把暂存的音频算入预读，避免两段长句一起合成。
                // A split phrase waits for its full duration. Count its staged audio before requesting more.
                if (prior->split && !slow) {
                    unsigned pending=atomic_load(&prior->samples)/TTS_OUTPUT;
                    unsigned start_lim=start_blocks_for(job,spd);
                    if (queued>=start_lim || queued+pending>=limit) break;
                }
            }
            lane_t *lane=&job->lane[tail%job->lanes];
            plan_t plan=plan_phrase(lane,&cursor);
            if (plan==PLAN_INVALID) return TTS_BAD_TEXT;
            if (plan==PLAN_WAIT) break;
            ++tail;
            if (lane->length) {
                atomic_store(&lane->run,true);
                wake(lane->event);
            }
        }
        if (head==tail) {
            if (atomic_load(&book_end)) return TTS_DONE;
            if (!fetch_cancelled()) wait_for_event(SOURCE);
            continue;
        }
        lane_t *lane=&job->lane[head%job->lanes];
        bool done=!atomic_load(&lane->run);
        size_t end=atomic_load(&lane->samples);
        if (done && lane->result!=TTS_FETCH_OK) {
            if (lane->result==TTS_FETCH_WIFI) return TTS_WIFI_ERROR;
            if (lane->result==TTS_FETCH_MEMORY) return TTS_NO_MEMORY;
            if (lane->result==TTS_FETCH_TIMEOUT) return TTS_TIMEOUT;
            if (lane->result==TTS_FETCH_KEY) return TTS_KEY_ERROR;
            if (lane->result==TTS_FETCH_LIMIT) return TTS_LIMIT_ERROR;
            return TTS_SOURCE_ERROR;
        }
        // 只将写满或已经收尾的片交给播放器。跨页句按完整时长放入标记。
        // Publish full or final slabs only. A cross-page phrase needs its duration to place the marker.
        if (!done) end-=end%CHUNK_SAMPLES;
        if (!done && (lane->split || end==lane->copied)) {
            if (!fetch_cancelled()) wait_for_event(SOURCE);
            continue;
        }
        size_t mark=lane->split ? turn_sample(lane,end) : end;
        while (lane->copied<end) {
            if (lane->split && lane->copied>=mark) {
                if (!append_pcm(job,lane,NULL,0,NULL)) return TTS_DONE;
                lane->boundary=false;
                lane->split=0;
            }
            size_t n=end-lane->copied;
            if (n>TTS_OUTPUT) n=TTS_OUTPUT;
            size_t index=lane->copied/CHUNK_SAMPLES,offset=lane->copied%CHUNK_SAMPLES;
            int16_t *chunk=lane->chunks[index];
            bool last=offset+n==CHUNK_SAMPLES || lane->copied+n==end;
            if (!append_pcm(job,lane,chunk+offset,n,last ? chunk : NULL)) return TTS_DONE;
            if (last) lane->chunks[index]=NULL;
            lane->copied+=n;
        }
        if (done) {
            if (lane->boundary && !job->verify_only && !append_pcm(job,lane,NULL,0,NULL)) return TTS_DONE;
            ++head;
        }
    }
    return TTS_DONE;
}

static void run_session(void *arg) {
    session_t *job=arg;
    bool acquired=false,player_started=false;
    unsigned workers=0;
    tts_state_t result=TTS_NO_MEMORY;
    if (!tts_load_key_for(job->card,job->key)) { result=TTS_KEY_ERROR; goto cleanup; }
    job->queue=audio_alloc(job->queue_blocks*sizeof(*job->queue));
    if (!job->queue) goto cleanup;
    const size_t pcm_cap = job->verify_only ? VERIFY_MAX_SAMPLES : MAX_SAMPLES;
    for (unsigned i=0;i<job->lanes;++i) {
        lane_t *lane=&job->lane[i];
        lane->owner=job;
        lane->event=WORKER+i;
        lane->pcm_cap=pcm_cap;
        lane->input.stream=audio_alloc(sizeof(*lane->input.stream));
        lane->chunks[0]=new_chunk();
        if (!lane->input.stream || !lane->chunks[0]) {
            if (!i) goto cleanup;
            mogo_free(lane->input.stream);
            release_chunk(lane->chunks[0]);
            job->lanes=i;
            break;
        }
        lane->input.data=lane->input.stream->workspace;
        lane->input.capacity=sizeof(lane->input.stream->workspace);
        lane->input.sink=stage_pcm;
        lane->input.context=lane;
    }
    result=TTS_WIFI_ERROR;
    if (cancelled() || !tts_network_acquire()) goto cleanup;
    acquired=true;
    // 让静音外放初始化与入网重叠。两者均成功后才能请求合成。
    // Prepare muted audio while Wi-Fi connects. Gate synthesis on both preconditions.
    result=TTS_NO_MEMORY;
    // Same priority as native MP3/WAV, below the mixer (11) on X7pro.
    if (cancelled() || !tts_thread("tts_pcm",player,job,14336,12))
        goto cleanup;
    player_started=true;
    result=TTS_WIFI_ERROR;
    if (!tts_network_ready(fetch_cancelled)) goto cleanup;
    if (job->card!=tts_card_session()) { result=TTS_KEY_ERROR; goto cleanup; }
    if (fetch_cancelled()) goto cleanup;
    // 只在听书期间关闭无线省电，减少接收间歇。/ Restore radio power saving on all exits.
    result=TTS_NO_MEMORY;
    for (;workers<job->lanes;++workers) {
        if (!tts_thread("tts_http",synth,&job->lane[workers],32768,21)) {
            if (!workers) goto cleanup;
            mogo_free(job->lane[workers].input.stream);
            release_chunk(job->lane[workers].chunks[0]);
            job->lanes=workers;
            break;
        }
    }
    while (!atomic_load(&job->prepared) && !atomic_load(&job->returned) && !fetch_cancelled())
        wait_for_event(SOURCE);
    if (!fetch_cancelled() && atomic_load(&job->prepared)) {
        atomic_store(&state,TTS_LOADING);
        job->fetch_begin=tts_clock_us();
        result=fetch_pages(job);
    }
cleanup:
    atomic_store(&abort_fetch,true);
    atomic_store(&job->finished,true);
    wake(PLAYER);
    for (unsigned i=0;i<workers;++i) {
        atomic_store(&job->lane[i].quit,true);
        wake(job->lane[i].event);
    }
    while (player_started && !atomic_load(&job->returned)) wait_for_event(SOURCE);
    for (unsigned i=0;i<workers;++i)
        while (!atomic_load(&job->lane[i].exited)) wait_for_event(SOURCE);
    if (atomic_load(&job->error)) result=atomic_load(&job->error);
    if (acquired) tts_network_release();
    reclaim(job,atomic_load(&job->produced));
    mogo_free(job->queue);
    tts_clear_key(job->key);
    for (unsigned i=0;i<job->lanes;++i) {
        for (unsigned j=0;j<MAX_CHUNKS;++j) release_chunk(job->lane[i].chunks[j]);
        mogo_free(job->lane[i].input.stream);
    }
    const tts_state_t final_state = cancelled() ? (atomic_load(&pause_req) ? TTS_PAUSED : TTS_IDLE) : result;
    mogo_free(job);
    atomic_store(&state, final_state);
    atomic_store(&busy,false);
}

static void start_internal(const char *text, size_t length, size_t offset, bool verify_only) {
    if (tts_busy()) return;
    if (!readable(text,length)) { atomic_store(&state,TTS_BAD_TEXT); return; }
    size_t start_pos = offset < length ? offset : 0;
    while (start_pos < length && (unsigned char)text[start_pos] <= 32) ++start_pos;
    if (start_pos >= length) start_pos = 0;
    session_t *job=mogo_calloc(1,sizeof(*job));
    if (!job) { atomic_store(&state,TTS_NO_MEMORY); return; }
    if (!pages) pages=mogo_calloc(2,sizeof(*pages));
    if (!pages || !tts_signals_init(SIGNAL_COUNT)) {
        mogo_free(job);
        atomic_store(&state,TTS_NO_MEMORY);
        return;
    }
    memset(pages,0,2*sizeof(*pages));
    atomic_store(&abort_fetch,false);
    atomic_store(&pause_req,false);
    job->card=tts_card_session();
    job->voice=voice;
    job->lanes=verify_only || mogo_available()<3u*1024*1024 ? 1u : LANES;
    job->queue_blocks=verify_only ? VERIFY_BLOCKS : BLOCKS;
    job->start_offset=start_pos;
    job->verify_only=verify_only;
    visible=0;
    atomic_store(&played_page, 0);
    atomic_store(&played_offset, (unsigned)start_pos);
    atomic_store(&confirmed,0);
    atomic_store(&offered, verify_only ? 1u : 0u);
    atomic_store(&turn_due,false);
    atomic_store(&book_end, verify_only);
    supply(0,text,length,false);
    atomic_store(&cancel,false);
    atomic_store(&state,TTS_WAIT_WIFI);
    atomic_store(&busy,true);
    if (!tts_thread("tts_src",run_session,job,12288,19)) {
        mogo_free(job);
        atomic_store(&state,TTS_NO_MEMORY);
        atomic_store(&busy,false);
    }
}

void tts_start(const char *text,size_t length) {
    start_internal(text, length, 0, false);
}

void tts_start_at(const char *text,size_t length,size_t offset) {
    start_internal(text, length, offset, false);
}

void tts_start_verify(void) {
    static const char sample[] = "配置成功，可以开始听书了。";
    start_internal(sample, sizeof(sample) - 1, 0, true);
}
