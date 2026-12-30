/* SPDX-License-Identifier: Apache-2.0 */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum { X7P_DIRECT=1, X7P_MIRROR=2 };
typedef struct {
    char task[37], version[32];
    uint32_t target, created, routes, attempts;
} x7p_report_t;

typedef enum {
    X7P_SOURCE_ONLY, X7P_INSTALLED, X7P_VERIFY_FAILED, X7P_INSTALL_FAILED, X7P_VERSION_MISMATCH
} x7p_outcome_t;

static inline bool x7p_report_start(x7p_report_t *r, bool consent, const char *random,
                                    const char *version, uint32_t target, int64_t now)
{
    memset(r, 0, sizeof(*r));
    if (!consent || !random || strlen(random)!=32 || !version || !*version ||
        strlen(version)>=sizeof(r->version) || !target || now<1704067200 || now>UINT32_MAX)
        return false;
    snprintf(r->task,sizeof(r->task),"%.8s-%.4s-%.4s-%.4s-%.12s",
             random,random+8,random+12,random+16,random+20);
    strcpy(r->version,version);
    r->created=(uint32_t)now;
    r->target=target;
    return true;
}

static inline bool x7p_report_valid(const x7p_report_t *r,int64_t now)
{
    if (r->attempts>2 || !r->target || !r->routes || r->routes>3 || r->created<1704067200 ||
        now<r->created || now-r->created>=86400 || r->task[36] || r->task[14]!='4' ||
        !strchr("89ab",r->task[19]) || !r->version[0] || r->version[31]) return false;
    for (unsigned i=0;i<36;i++) {
        if (!r->task[i]) return false;
        if (i==8 || i==13 || i==18 || i==23) {
            if (r->task[i]!='-') return false;
        } else if (!strchr("0123456789abcdef",r->task[i])) return false;
    }
    return strspn(r->version,"0123456789.beta-")==strlen(r->version);
}

static inline int x7p_report_body(const x7p_report_t *r,int64_t now,x7p_outcome_t result,
                                   char *body,size_t capacity)
{
    static const char *const names[]={"","INSTALLED","VERIFY_FAILED","INSTALL_FAILED","VERSION_MISMATCH"};
    if (!x7p_report_valid(r,now) || (unsigned)result>=sizeof names/sizeof names[0] ||
        (!result && !(r->routes & X7P_MIRROR))) return 0;
    const char *source=r->routes==X7P_DIRECT?"OFFICIAL":r->routes==X7P_MIRROR?"CNB":"OFFICIAL_CNB";
    int n=snprintf(body,capacity,
        "{\"eventId\":\"%s\",\"deviceSlug\":\"mogo-x7p\",\"version\":\"%s\",\"source\":\"%s\","
        "\"consent\":true%s%s%s}",r->task,r->version,source,
        result?",\"outcome\":\"":"",names[result],result?"\"":"");
    return n>0 && (size_t)n<capacity?n:0;
}
