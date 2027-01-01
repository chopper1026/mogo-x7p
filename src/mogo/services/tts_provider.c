// 小米预置音色与直连请求。/ MiMo preset voices and direct speech requests.
#include "tts_provider.h"
#include "tts.h"
#include "epd_http_stream.h"
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>
#include <string.h>
enum { MAX_TEXT = TTS_PHRASE_BYTES };
static const char *const names[] = {"茉莉","冰糖","苏打","白桦","Chloe","Mia","Milo","Dean","默认"};
size_t tts_voice_count(void) { return sizeof(names)/sizeof(*names); }
const char *tts_voice_label(size_t index) {
    return index < tts_voice_count() ? names[index] : NULL;
}

typedef struct {
    tts_clip_t *out;
    char *line;
    size_t used;
    tts_decoder_t decoder;
    size_t emitted;
    bool (*cancelled)(void);
    epd_http_stream_response_t *response;
    bool sse, invalid, done, stop;
} stream_t;

static bool header(void *context,const char *name,const char *value) {
    stream_t *s=context;
    if (!strcasecmp(name,"Content-Type")) {
        s->invalid |= s->sse;
        s->sse=!strncasecmp(value,"text/event-stream",17) &&
               (!value[17] || value[17]==';' || value[17]==' ');
        s->invalid |= !s->sse;
    }
    return !s->invalid;
}
static bool stopped(void *context) { return ((stream_t *)context)->cancelled(); }

// 每条 SSE 消息独立填充，不能拼接 Base64 字符串。/ Decode each padded SSE audio field separately.
static int digit(unsigned char c) {
    if (c>='A' && c<='Z') return c-'A';
    if (c>='a' && c<='z') return c-'a'+26;
    if (c>='0' && c<='9') return c-'0'+52;
    return c=='+' ? 62 : c=='/' ? 63 : -1;
}
static bool append_audio(tts_clip_t *out,const char *p) {
    size_t len=strlen(p);
    if (len%4) return false;
    for (;len;len-=4,p+=4) {
        int a=digit(p[0]), b=digit(p[1]), c=digit(p[2]), d=digit(p[3]);
        bool pad2=len==4 && p[2]=='=', pad1=len==4 && p[3]=='=';
        if (a<0 || b<0 || (pad2 && !pad1) || (!pad2 && c<0) || (!pad1 && d<0)) return false;
        if (out->capacity-out->size < (size_t)(3-pad2-pad1)) return false;
        out->data[out->size++]=(uint8_t)((a<<2)|(b>>4));
        if (!pad2) out->data[out->size++]=(uint8_t)((b<<4)|(c>>2));
        if (!pad1) out->data[out->size++]=(uint8_t)((c<<6)|d);
    }
    return true;
}

// 帧边界与 SSE/Base64 边界无关。在下一条消息前保留一帧以内的尾部。
// Preserve incomplete PCM frames across independent SSE/Base64 messages.
static bool emit_audio(stream_t *s,bool last) {
    tts_clip_t *out=s->out;
    if (!out->sink) return true;
    size_t n=last ? out->size : out->size-out->size%(2*TTS_FRAME);
    if (!n) return true;
    if (!tts_decode_part(&s->decoder,out->data,n,out->sink,out->context)) return false;
    s->emitted+=n;
    out->size-=n;
    if (out->size) memmove(out->data,out->data+n,out->size);
    return true;
}

static bool consume_line(stream_t *s) {
    if (s->used && s->line[s->used-1]=='\r') --s->used;
    s->line[s->used]=0;
    s->used=0;
    if (!*s->line || *s->line==':') return true;
    if (strncmp(s->line,"data:",5)) return !strncmp(s->line,"event:",6);
    const char *p=s->line+5;
    while (*p==' ') ++p;
    if (!strcmp(p,"[DONE]")) { s->done=true; return true; }
    /* Keep recursive parsing within the RT-Thread HTTP worker stack. */
    unsigned depth=0;
    bool quoted=false;
    for (const char *q=p;*q;++q) {
        if (quoted && *q=='\\') { if (!*++q) return false; }
        else if (*q=='"') quoted=!quoted;
        else if (!quoted && (*q=='{' || *q=='[')) { if (++depth>16) return false; }
        else if (!quoted && (*q=='}' || *q==']')) { if (!depth) return false; --depth; }
    }
    if (quoted || depth || strstr(p,"\\u0000")) return false;
    cJSON *root=cJSON_ParseWithOpts(p,NULL,true);
    if (!root) return false;
    const cJSON *choices=cJSON_GetObjectItemCaseSensitive(root,"choices");
    const cJSON *choice=cJSON_GetArrayItem(choices,0);
    const cJSON *delta=cJSON_GetObjectItemCaseSensitive(choice,"delta");
    const cJSON *audio=cJSON_GetObjectItemCaseSensitive(delta,"audio");
    const cJSON *data=cJSON_GetObjectItemCaseSensitive(audio,"data");
    const cJSON *finish=cJSON_GetObjectItemCaseSensitive(choice,"finish_reason");
    bool ok=cJSON_IsArray(choices) && !cJSON_GetObjectItemCaseSensitive(root,"error");
    if (data && !cJSON_IsNull(data))
        ok=ok && !s->stop && cJSON_IsString(data) && append_audio(s->out,data->valuestring);
    if (finish && !cJSON_IsNull(finish)) {
        ok=ok && cJSON_IsString(finish) && !strcmp(finish->valuestring,"stop");
        s->stop=ok;
    }
    cJSON_Delete(root);
    return ok && emit_audio(s,false);
}

static epd_http_stream_action_t receive(void *ctx,const unsigned char *data,size_t n,bool *valid) {
    stream_t *s=ctx;
    if (s->cancelled()) return EPD_HTTP_STREAM_CANCEL;
    if (!s->sse || s->invalid || s->response->status!=200) return EPD_HTTP_STREAM_ERROR;
    for (size_t i=0;i<n;i++) {
        if (data[i]=='\n') {
            bool event=s->used>=5 && !memcmp(s->line,"data:",5);
            if (!consume_line(s)) return EPD_HTTP_STREAM_ERROR;
            if (event) *valid=true;
            if (s->done) return s->stop ? EPD_HTTP_STREAM_COMPLETE : EPD_HTTP_STREAM_ERROR;
        } else {
            if (!data[i] || s->used>=TTS_LINE_BYTES-1) return EPD_HTTP_STREAM_ERROR;
            s->line[s->used++]=(char)data[i];
        }
    }
    return EPD_HTTP_STREAM_CONTINUE;
}

tts_fetch_result_t tts_fetch(const char *key,unsigned voice,const char *text,size_t length,
                             tts_clip_t *out,bool (*cancelled)(void)) {
    if (!out) return TTS_FETCH_FAILED;
    out->size=0;
    if (!out->stream || !out->data || !out->capacity || !key || !*key || !text || !length || length>MAX_TEXT ||
        memchr(text,0,length) || voice>=tts_voice_count() || cancelled()) return TTS_FETCH_FAILED;
    if (out->data==out->stream->workspace && (!out->sink || out->capacity>sizeof(out->stream->workspace)))
        return TTS_FETCH_FAILED;
    char phrase[MAX_TEXT+1];
    memcpy(phrase,text,length);
    phrase[length]=0;
    cJSON *str=cJSON_CreateString(phrase);
    char *quoted=str ? cJSON_PrintUnformatted(str) : NULL;
    cJSON_Delete(str);
    if (!quoted) return TTS_FETCH_FAILED;
    char body[MAX_TEXT*6+256];
    const char *id=voice==tts_voice_count()-1 ? "mimo_default" : names[voice];
    int len=snprintf(body,sizeof(body),
        "{\"model\":\"mimo-v2.5-tts\",\"messages\":[{\"role\":\"assistant\",\"content\":%s}],"
        "\"audio\":{\"format\":\"pcm16\",\"voice\":\"%s\"},\"stream\":true}",quoted,id);
    cJSON_free(quoted);
    if (len<=0 || (size_t)len>=sizeof(body)) return TTS_FETCH_FAILED;
    epd_http_stream_response_t response={.struct_size=sizeof(response),.version=EPD_HTTP_STREAM_VERSION};
    stream_t stream={.decoder={.headroom=true},.out=out,.line=(char *)out->stream->workspace+TTS_CARRY_BYTES,
                     .cancelled=cancelled,.response=&response};
    const epd_http_header_t headers[]={{"api-key",key},{"Content-Type","application/json"}};
    epd_http_stream_request_t request={
        .struct_size=sizeof(request),.version=EPD_HTTP_STREAM_VERSION,
        .host="api.xiaomimimo.com",.path="/v1/chat/completions",.method="POST",
        .headers=headers,.header_count=2,.body=body,.body_size=(size_t)len,.body_limit=8*1024*1024,
        .connect_timeout_ms=10000,.send_idle_timeout_ms=10000,.first_data_timeout_ms=10000,
        .idle_timeout_ms=10000,.total_timeout_ms=95000,.cancelled=stopped,
        .on_header=header,.on_body=receive,.user=&stream
    };
    bool ok=epd_http_stream_perform(&request,&response);
    if (!ok && response.verify_flags) return TTS_FETCH_WIFI;
    if (!ok && response.stage && !strncmp(response.stage,"memory-",7)) return TTS_FETCH_MEMORY;
    if (response.status==401 || response.status==403) return TTS_FETCH_KEY;
    if (response.status==402 || response.status==429) return TTS_FETCH_LIMIT;
    if (response.status==408 || response.status==504 ||
        (!ok && response.stage && strstr(response.stage,"timeout"))) return TTS_FETCH_TIMEOUT;
    return ok && response.status==200 && !cancelled() && stream.done && stream.stop &&
        emit_audio(&stream,true) && tts_sample_count(stream.emitted+out->size)>0 ?
        TTS_FETCH_OK : TTS_FETCH_FAILED;
}
