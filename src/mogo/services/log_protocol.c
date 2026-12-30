// SPDX-License-Identifier: GPL-3.0-only
#include "log_protocol.h"
#include <string.h>

bool log_receipt_code(const char *value) {
    if (!value || strlen(value)!=9 || value[4]!='-') return false;
    for (int i=0;i<9;i++)
        if (i!=4 && !strchr("23456789ABCDEFGHJKLMNPQRSTUVWXYZ",value[i])) return false;
    return true;
}
bool log_ticket_valid(const char *ticket) {
    return ticket && strlen(ticket)==24 && strspn(ticket,"0123456789abcdef")==24;
}
static bool digits(const char **s,int min,int max) {
    const char *p=*s;
    while (*p>='0' && *p<='9') ++p;
    if (p-*s<min || p-*s>max) return false;
    *s=p;
    return true;
}
static bool prefix(const char **s,const char *tag) {
    size_t len=strlen(tag);
    if (strncmp(*s,tag,len)) return false;
    *s+=len;
    return true;
}
static bool header(const char *s) {
    if (!prefix(&s,"# syslog fmt=1 tz=UTC+8 session=") || !digits(&s,1,10) ||
        !prefix(&s," product=mogo-x7p fw=")) return false;
    size_t n=strspn(s,"0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ-+.");
    return n && n<=64 && !s[n];
}
static bool event(const char *s) {
    static const char *const schema[]={
        "boot=# crashes=# reset=#", "page=# from=#", "display_failed full=# page=#",
        "font_failed page=#", "preparing_sleep page=#", "resume user=#", "shutdown page=#",
        "awake battery=# charging=# page=#", "card_ready page=#",
        "wireless page=# phase=# rc=#",
        "sleep elapsed_s=# deep_returns=# timer_wakes=#", "sleep before_mv=# wake_mv=#"
    };
    if (!prefix(&s,"----")) {
        if (!digits(&s,4,4)) return false;
        const char *seps="-- ::";
        for (int i=0;i<5;i++) if (*s++!=seps[i] || !digits(&s,2,2)) return false;
    }
    if (!prefix(&s," +") || !digits(&s,1,12) || !prefix(&s,"ms ")) return false;
    for (size_t i=0;i<sizeof schema/sizeof *schema;i++) {
        const char *p=s,*format=schema[i];
        while (*format) {
            if (*format=='#') {
                if (i && *p=='-') ++p;
                if (!digits(&p,1,10)) break;
            } else if (*format!=*p) break;
            else ++p;
            ++format;
        }
        if (!*format && !*p) return true;
    }
    return false;
}

// A removable card may contain arbitrary bytes. Only send complete X7P records.
bool log_part_valid(log_parser_t *state,const char *data,size_t size) {
    if (!state || !data || !size || size>LOG_PART_BYTES) return false;
    log_parser_t next=*state;
    while (size) {
        const char *end=memchr(data,'\n',size);
        if (!end || end-data>223 || memchr(data,0,end-data)) return false;
        char line[224];
        size_t length=(size_t)(end-data);
        memcpy(line,data,length);
        line[length]=0;
        if (length) {
            if (header(line)) next.header=true;
            else if (next.header && event(line)) next.event=true;
            else return false;
        }
        data+=length+1;
        size-=length+1;
    }
    *state=next;
    return true;
}
