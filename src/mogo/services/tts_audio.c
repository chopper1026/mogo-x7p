#include "tts_audio.h"
#include <stdlib.h>
#include <string.h>
// 保留 7 kHz Blackman 低通的左半边，第二相末尾的零不参与计算。
// Store the left halves of the 7 kHz Blackman filters. Phase one ends with a zero.
// 两相系数绝对值之和分别是 64591 和 61932，乘以 32768 加舍入偏置仍在 int32_t 范围内。
// Absolute sums of 64591 and 61932 times 32768 plus rounding fit in int32_t.
static const int16_t even[30] = {
    0,0,1,-3,-3,11,0,-25,18,36,-59,-23,116,-39,-163,167,147,-349,0,522,
    -329,-565,843,308,-1476,482,2101,-2361,-2561,10030
};
static const int16_t odd[30] = {
    0,1,0,-5,3,11,-17,-12,43,-8,-72,62,80,-155,-28,261,-125,-318,388,228,
    -718,115,994,-806,-1007,1954,368,-4022,2634,16531
};

enum { HISTORY = TTS_HISTORY, FRAME = TTS_FRAME };
typedef struct {
    int16_t *input;
    bool headroom;
    int16_t out[FRAME*2/3];
} state_t;

static inline int16_t q15(int32_t acc,bool headroom) {
    // Both FIR phases can overshoot full scale but have L1 norm below 2.
    // Preserve those peaks until the user's gain has been applied.
    if (headroom) return (int16_t)((acc+16384)>>16);
    acc >>= 15;
    return acc > INT16_MAX ? INT16_MAX : acc < INT16_MIN ? INT16_MIN : (int16_t)acc;
}

static size_t resample(state_t *s, int count) {
    size_t j = 0;
    for (int i = 0; i < count; i += 3) {
        const int16_t *x = s->input + i;
        int32_t a = 16384 + 19115*x[30];
        for (int k = 0; k < 30; ++k) a += even[k]*(x[k]+x[60-k]);
        s->out[j++] = q15(a,s->headroom);
        if (i+1 == count) break;
        int32_t b = 16384;
        for (int k = 0; k < 30; ++k) b += odd[k]*(x[2+k]+x[61-k]);
        s->out[j++] = q15(b,s->headroom);
    }
    memmove(s->input, s->input+count, HISTORY*sizeof(int16_t));
    return j;
}

size_t tts_sample_count(size_t bytes) {
    return bytes%2 ? 0 : bytes/3 + (bytes%3 != 0);
}

bool tts_decode(const uint8_t *data, size_t size, tts_sink_t sink, void *context) {
    tts_decoder_t decoder={0};
    return tts_decode_part(&decoder,data,size,sink,context);
}

bool tts_decode_part(tts_decoder_t *decoder,const uint8_t *data,size_t size,tts_sink_t sink,void *context) {
    if (!decoder || !data || !sink || !tts_sample_count(size)) return false;
    state_t state = {.input=decoder->input,.headroom=decoder->headroom};
    int16_t *decoded = state.input + HISTORY;
    while (size) {
        size_t bytes = size > FRAME*2 ? FRAME*2 : size;
        for (size_t i=0; i<bytes/2; ++i)
            decoded[i] = (int16_t)(data[2*i] | data[2*i+1]<<8);
        size_t count = resample(&state,(int)(bytes/2));
        if (!sink(state.out,count,context)) return false;
        data += bytes;
        size -= bytes;
    }
    return true;
}

// E4P uses a quadratic volume law. Ramp over 8 ms, including across short
// writes. Keep unity slope up to the knee, then round only the loud peaks.
enum { RAMP=128, KNEE=20480, ROOM=8192 };
static int32_t current_gain(const tts_gain_t *g) {
    return g->target+(g->start-g->target)*(int32_t)g->remaining/RAMP;
}
void tts_render_pcm(tts_gain_t *g,int16_t *pcm,size_t count,unsigned volume) {
    if (volume>100) volume=100;
    int32_t target=(volume*volume*32768u+5000u)/10000u;
    if (target!=g->target) {
        g->start=current_gain(g);
        g->target=target;
        g->remaining=RAMP;
    }
    for (size_t i=0;i<count;i++) {
        if (g->remaining) --g->remaining;
        // Q15 gain with one extra bit restored from the streaming FIR.
        int32_t x=((int32_t)pcm[i]*current_gain(g)+8192)>>14;
        int32_t a=x<0?-x:x;
        if (a>KNEE) {
            int32_t excess=a-KNEE;
            a=KNEE+ROOM*excess/(ROOM+excess);
            x=x<0?-a:a;
        }
        pcm[i]=(int16_t)x;
    }
}

static bool sentence_end(const unsigned char *p,size_t n) {
    return (n==1 && strchr("\n.!?",*p)) ||
        (n==3 && (!memcmp(p,"。",3) || !memcmp(p,"？",3) || !memcmp(p,"！",3)));
}

size_t tts_phrase(const char *text, size_t size) {
    if (!text || !size) return 0;
    size_t pos = 0, soft = 0, sentence = 0, count = 0;
    while (pos < size && count < TTS_PHRASE_CHARS) {
        const unsigned char *p = (const unsigned char *)text + pos;
        size_t n = p[0] < 0x80 ? 1 : p[0] < 0xc2 ? 0 : p[0] < 0xe0 ? 2 :
                   p[0] < 0xf0 ? 3 : p[0] <= 0xf4 ? 4 : 0;
        if (!n || n > size-pos || !p[0]) return 0;
        for (size_t k=1; k<n; ++k) if ((p[k]&0xc0) != 0x80) return 0;
        if ((p[0]==0xe0 && p[1]<0xa0) || (p[0]==0xed && p[1]>=0xa0) ||
            (p[0]==0xf0 && p[1]<0x90) || (p[0]==0xf4 && p[1]>=0x90)) return 0;
        pos += n;
        ++count;
        if (sentence_end(p,n)) {
            sentence=pos;
            if (count>=78) break;
        }
        if (count >= 40 && ((n==1 && (p[0]==' ' || p[0]==',')) || (n==3 && !memcmp(p,"，",3)))) soft=pos;
    }
    // 将相邻短句合成一次请求。/ Batch short sentences instead of restarting HTTPS at each period.
    if (pos==size) {
        // 为页末未完句留出拼接余量。/ Leave space to join an unfinished final sentence.
        if (sentence && sentence<pos && count>36) return sentence;
        return pos;
    }
    return sentence ? sentence : soft ? soft : pos;
}


bool tts_sentence_complete(const char *text,size_t bytes) {
    if (!text || !bytes) return false;
    size_t last=bytes-1;
    while (last && ((unsigned char)text[last]&0xc0)==0x80) --last;
    return sentence_end((const unsigned char*)text+last,bytes-last) || text[bytes-1]=='\r';
}

size_t tts_continuation(const char *tail,size_t bytes,const char *next,size_t available) {
    if (!tail || !bytes || !next || !available) return 0;
    size_t chars=0;
    for (size_t i=0;i<bytes;++i) if (((unsigned char)tail[i]&0xc0)!=0x80) ++chars;
    if (tts_sentence_complete(tail,bytes)) return 0;
    size_t pos=0,soft=0;
    while (pos<available && chars<TTS_PHRASE_CHARS) {
        const unsigned char *p=(const unsigned char*)next+pos;
        size_t n=1;
        while (pos+n<available && (p[n]&0xc0)==0x80) ++n;
        if (n>4 || !tts_phrase((const char*)p,n)) return 0;
        pos+=n;
        ++chars;
        if (sentence_end(p,n)) return pos;
        if (*p==' ' || *p==',' || (n==3 && !memcmp(p,"，",3))) soft=pos;
    }
    // 不吞掉没有句尾的整页，后续仍可和再下一页拼接。/ Keep an unfinished page for the following turn.
    return pos<available ? (soft ? soft : pos) : 0;
}
