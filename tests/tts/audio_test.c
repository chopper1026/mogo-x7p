// 分句边界、解码、变速不变调与精排文本净化回归。
// Phrase boundaries, decode, pitch-preserving speed and rich-layout text sanitization regressions.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <assert.h>
#include "tts_audio.h"
#include "tts_speed.h"
#include "tts_text.h"

static size_t total;
static bool audible;
static uint32_t checksum;
static bool sink(const int16_t *p, size_t n, void *ctx) {
    assert(n && n<=576);
    total += n;
    for (size_t i=0;i<n;++i) checksum=(checksum^(uint16_t)p[i])*16777619u;
    for (size_t i=0;i<n;++i) audible |= p[i]>128 || p[i]<-128;
    return ctx==NULL;
}

typedef struct {
    int16_t *buf;
    size_t cap;
    size_t len;
} pcm_capture_t;

static bool capture_sink(const int16_t *p, size_t n, void *ctx) {
    pcm_capture_t *c = ctx;
    assert(c->len + n <= c->cap);
    memcpy(c->buf + c->len, p, n * sizeof(int16_t));
    c->len += n;
    return true;
}

static double estimate_zcr_hz(const int16_t *pcm, size_t len) {
    size_t crossings = 0;
    for (size_t i = 1; i < len; ++i) {
        if ((pcm[i - 1] < 0 && pcm[i] >= 0) || (pcm[i - 1] >= 0 && pcm[i] < 0)) ++crossings;
    }
    return (double)crossings * 16000.0 / (2.0 * (double)len);
}

static void check_sanitize(const char *in, const char *want) {
    char out[1024];
    size_t n = tts_sanitize_phrase(in, strlen(in), out, sizeof(out));
    if (n != strlen(want) || memcmp(out, want, n)) {
        fprintf(stderr, "SANITIZE MISMATCH:\n  IN  : %s\n  GOT : %.*s\n  WANT: %s\n", in, (int)n, out, want);
        abort();
    }
}

static void test_text_sanitizer(void) {
    // 精排《超神机械师》真实系统框、图片占位符、屏蔽块与箭头样例。
    // Real rich-layout EPUB dialogue boxes, U+FFFC placeholders, redaction blocks and arrows.
    check_sanitize("[【三大文明死敌】]", "三大文明死敌");
    check_sanitize(
        "[你已注射【瓦尔基里溶液】，耐力潜力+1，获得专长——高度专注，获得专长——低级精神韧性]",
        "你已注射瓦尔基里溶液，耐力潜力+1，获得专长——高度专注，获得专长——低级精神韧性");
    check_sanitize(
        "[【基础组装】学习进度15%（+1.5%）……29%（+2.9%）……48%（+4.8%）……]",
        "基础组装学习进度15%，+1.5%……29%，+2.9%……48%，+4.8%……");
    check_sanitize(
        "Lv1（10）——[力量+1、敏捷+1、耐力+1、体力上限+20]",
        "Lv1，10——力量+1、敏捷+1、耐力+1、体力上限+20");
    check_sanitize(
        "——武装：基础组装lv1，[19个未学习项目]",
        "武装：基础组装lv1，19个未学习项目");
    check_sanitize(
        "[明天就是实行███计划的日子了，希望一切顺利。]",
        "明天就是实行，计划的日子了，希望一切顺利。");
    check_sanitize(
        "[███方案真的可以成功吗，其实我们并没有信心……]",
        "方案真的可以成功吗，其实我们并没有信心……");
    check_sanitize(
        "[【终极知识掌握者】得到强化，原效果机械造物属性+15%→25%、机械亲和度+150%→600%，新增效果：所有机械系技能等级+1（可突破上限）]",
        "终极知识掌握者得到强化，原效果机械造物属性+15%到25%、机械亲和度+150%到600%，新增效果：所有机械系技能等级+1，可突破上限");
    check_sanitize(
        "[22小时前——清理所有监控录像，权限认证通过，确认/返回→确认→删除中……清理完毕]",
        "22小时前——清理所有监控录像，权限认证通过，确认/返回，确认，删除中……清理完毕");
    check_sanitize("<style>唱歌</style>普通正文。", "普通正文。");
    check_sanitize("\xef\xbf\xbc\n——\n第890章\n任务触发\n", "第890章\n任务触发");
    check_sanitize("姓名：韩萧\n种族：碳基人类（黄）\n生命值：23/30（扭伤）",
                   "姓名：韩萧\n种族：碳基人类，黄\n生命值：23/30，扭伤");
    check_sanitize("Hello (world) test", "Hello, world, test");
    check_sanitize("他终于明白，明天会更好。然后他笑了。", "他终于明白，明天会更好。然后他笑了。");
    check_sanitize("“黑星阁下。”剑者·芙微微颔首。", "“黑星阁下。”剑者·芙微微颔首。");

    // 纯图片占位符、纯分隔线与框线应判定为无有效朗读文字。
    // Pure image placeholders, dividers and box drawings carry no speakable text.
    const char *non_speakable[] = {
        "\xef\xbf\xbc",
        "\xef\xbf\xbc\n——\n---===***\n┌──┐\n███\n★☆◆◇",
        "   \t\r\n  ",
        "<style>开心</style>[]()",
    };
    for (size_t i = 0; i < sizeof(non_speakable) / sizeof(*non_speakable); ++i) {
        char buf[64];
        assert(!tts_has_speakable_text(non_speakable[i], strlen(non_speakable[i])));
        assert(tts_sanitize_phrase(non_speakable[i], strlen(non_speakable[i]), buf, sizeof(buf)) == 0);
    }
    assert(tts_has_speakable_text("[【三大文明死敌】]", strlen("[【三大文明死敌】]")));

    // 窄目标缓冲边界不得截断 UTF-8 字符。/ Tight destination cap must not split a UTF-8 sequence.
    char tiny[7];
    size_t tn = tts_sanitize_phrase("你好世界", strlen("你好世界"), tiny, sizeof(tiny));
    assert(tn == 6 && !memcmp(tiny, "你好", 6));
    puts("Rich-layout text sanitizer tests PASS");
}

static void test_speed_processor(void) {
    assert(tts_speed_preset_count() == 6);
    assert(tts_speed_snap(100) == 100 && tts_speed_snap(70) == 80 && tts_speed_snap(130) == 125 &&
           tts_speed_snap(195) == 200);
    assert(!strcmp(tts_speed_label_for(125), "1.25×") && !strcmp(tts_speed_label_for(100), "1.0×"));

    // 构造 3 秒 150 Hz 基音测试信号（16 kHz），验证各档时长比例与基音保持。
    // Generate 3 s of 150 Hz periodic signal at 16 kHz; verify duration ratio and pitch preservation.
    enum { N = 48000 };
    int16_t *src = malloc(N * sizeof(int16_t));
    int16_t *dst = malloc((N * 2) * sizeof(int16_t));
    assert(src && dst);
    for (size_t i = 0; i < N; ++i) {
        double t = (double)i / 16000.0;
        double v = 16000.0 * sin(2.0 * 3.14159265358979323846 * 150.0 * t);
        src[i] = (int16_t)v;
    }

    const unsigned speeds[] = {80, 100, 125, 150, 175, 200};
    for (size_t k = 0; k < sizeof(speeds) / sizeof(*speeds); ++k) {
        tts_speed_t sp;
        tts_speed_init(&sp);
        pcm_capture_t cap = {.buf = dst, .cap = N * 2, .len = 0};
        for (size_t off = 0; off < N; off += TTS_OUTPUT) {
            size_t chunk = N - off < TTS_OUTPUT ? N - off : TTS_OUTPUT;
            assert(tts_speed_process(&sp, speeds[k], src + off, chunk, capture_sink, &cap));
        }
        assert(tts_speed_flush(&sp, capture_sink, &cap));
        if (speeds[k] == 100) {
            assert(cap.len == N && !memcmp(dst, src, N * sizeof(int16_t)));
        } else {
            double expected = (double)N * 100.0 / (double)speeds[k];
            double err = fabs((double)cap.len - expected) / expected;
            assert(err < 0.03);
            double hz = estimate_zcr_hz(dst + 1600, cap.len - 3200);
            assert(hz > 135.0 && hz < 165.0);
        }
    }

    // 播放中连续切倍速（含极值样本与静音），验证无溢出与平滑切换。
    // Live speed switches across extreme amplitudes and silence without overflow.
    tts_speed_t live;
    tts_speed_init(&live);
    pcm_capture_t cap = {.buf = dst, .cap = N * 2, .len = 0};
    const unsigned seq[] = {100, 150, 200, 80, 125, 100};
    for (size_t s = 0; s < sizeof(seq) / sizeof(*seq); ++s) {
        assert(tts_speed_process(&live, seq[s], src + s * 4000, 4000, capture_sink, &cap));
    }
    int16_t extremes[1024];
    for (size_t i = 0; i < 512; ++i) extremes[i] = (i & 1) ? INT16_MAX : INT16_MIN;
    memset(extremes + 512, 0, 512 * sizeof(int16_t));
    assert(tts_speed_process(&live, 175, extremes, 1024, capture_sink, &cap));
    assert(tts_speed_flush(&live, capture_sink, &cap));
    assert(cap.len > 0);

    free(src);
    free(dst);
    puts("Fixed-point 16 kHz pitch-preserving speed tests PASS");
}

static void test_stream_gain(void) {
    // Every PCM16 code at every level, including peaks from FIR overshoot.
    int16_t block[240];
    for (unsigned v=0;v<=100;v+=10) {
        tts_gain_t g={0};
        memset(block,0,sizeof block);
        tts_render_pcm(&g,block,240,v);
        int last=INT16_MIN;
        for (int i=INT16_MIN;i<=INT16_MAX;i++) {
            int16_t x=i;
            tts_render_pcm(&g,&x,1,v);
            assert(x>=last && abs(x)<28672);
            if (!v) assert(!x);
            last=x;
        }
    }
    tts_gain_t a={0},b={0};
    int16_t split[240];
    for (int i=0;i<240;i++) split[i]=block[i]=8192;
    tts_render_pcm(&a,block,240,40);
    tts_render_pcm(&b,split,31,40);
    tts_render_pcm(&b,split+31,209,40);
    assert(!memcmp(split,block,sizeof block));
    assert(abs(block[239]-2621)<=1);
    for (int i=1;i<240;i++) assert(block[i]>=block[i-1] && block[i]-block[i-1]<=21);
    for (int i=0;i<240;i++) block[i]=8192;
    tts_render_pcm(&a,block,240,0);
    for (int i=1;i<240;i++) assert(block[i]<=block[i-1] && block[i-1]-block[i]<=21);
    assert(!block[127] && !block[239]);

    // Full-scale square-wave transitions overshoot the 16-bit range in
    // the normal decoder. The playback decoder retains both peak signs.
    uint8_t raw[2*TTS_FRAME];
    for (int i=0;i<TTS_FRAME;i++) {
        int16_t x=i%64<32?INT16_MIN:INT16_MAX;
        raw[2*i]=(uint8_t)x;
        raw[2*i+1]=(uint16_t)x>>8;
    }
    int16_t samples[TTS_OUTPUT];
    pcm_capture_t cap={samples,TTS_OUTPUT,0};
    tts_decoder_t dec={.headroom=true};
    assert(tts_decode_part(&dec,raw,sizeof raw,capture_sink,&cap) && cap.len==TTS_OUTPUT);
    int lo=0,hi=0;
    for (int i=0;i<TTS_OUTPUT;i++) {
        if (samples[i]<lo) lo=samples[i];
        if (samples[i]>hi) hi=samples[i];
    }
    assert(lo<-16384 && hi>16384);
}

int main(void) {
    test_stream_gain();
    assert(!tts_phrase("",0) && !tts_phrase("\x80",1) && !tts_phrase("\xed\xa0\x80",3));
    assert(!tts_phrase("啊",2) && !tts_phrase("\xf4\x90\x80\x80",4));
    const char *text="小路两旁的灯刚刚亮起来，山顶的风很大。下一句";
    assert(tts_phrase(text,strlen(text))==strlen(text));
    const char *batch="This is a short sentence. Here is another one. This last sentence is longer than one chunk.";
    assert(tts_phrase(batch,strlen(batch))==strlen(batch));
    const char *longer="Here is the complete first sentence. The second one contains many more words that would place its end beyond the hard limit.";
    assert(tts_phrase(longer,strlen(longer))==strlen("Here is the complete first sentence."));
    char buf[400];
    for(int i=0;i<100;++i) memcpy(buf+4*i,"🌧",4);
    assert(tts_phrase(buf,sizeof(buf))==400 && tts_phrase(buf+304,96)==96);
    assert(tts_continuation("灯光",6,"亮了。下一句",18)==9);
    assert(!tts_continuation("亮了。",9,"下一句",9));
    assert(!tts_continuation("灯光",6,"\x80",1));
    assert(tts_continuation("There",5," is rain. Next",14)==9);
    uint8_t raw[2400]={0};
    for (size_t n=2; n<=sizeof(raw); n+=2) {
        total=0;
        assert(tts_decode(raw,n,sink,NULL));
        assert(total==tts_sample_count(n));
    }
    total=0;
    assert(tts_decode(raw,sizeof(raw),sink,NULL) && total==800);
    total=0;

    // 用原始 61 抽头参考值校验两相、饱和与跨帧历史。/ Verify both phases, clipping and frame history against the 61-tap reference.
    for (size_t i=0;i<sizeof(raw)/2;++i) {
        uint16_t sample=(uint16_t)(i*48271u+32768u);
        raw[i*2]=(uint8_t)sample;
        raw[i*2+1]=(uint8_t)(sample>>8);
    }
    checksum=2166136261u;
    assert(tts_decode(raw,sizeof(raw),sink,NULL) && checksum==0x9f0da9afu);
    assert(!tts_decode(raw,sizeof(raw),sink,raw));
    assert(!tts_decode(raw,3,sink,NULL));
    assert(!tts_sample_count(0) && !tts_sample_count(1));
    puts("MiMo PCM and phrase tests PASS");
    test_text_sanitizer();
    test_speed_processor();
}
