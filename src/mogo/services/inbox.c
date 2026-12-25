// SPDX-License-Identifier: GPL-3.0-only
#include "inbox.h"
#include "reader_engine/re_utf8_scalar.h"
#include <cJSON.h>
#include <string.h>
#include <strings.h>

static bool reserved(const char *name) {
    size_t n=strcspn(name,".");
    while (n && name[n-1]==' ') n--;
    if (n==3) return !strncasecmp(name,"con",3) || !strncasecmp(name,"aux",3) ||
                     !strncasecmp(name,"prn",3) || !strncasecmp(name,"nul",3);
    return n==4 && name[3]>='1' && name[3]<='9' &&
           (!strncasecmp(name,"com",3) || !strncasecmp(name,"lpt",3));
}

const char *inbox_folder(const char *name,uint32_t bytes) {
    if (!name || !bytes || !*name || *name=='.' || *name==' ' ||
        strlen(name)>INBOX_NAME || strpbrk(name,"<>:\"/\\|?*") || reserved(name)) return NULL;
    size_t left=strlen(name);
    for (const char *p=name;left;) {
        uint32_t cp;
        size_t n=re_utf8_read_scalar(p,left,&cp);
        if (!n || cp<32 || (cp>=127 && cp<=159) || (cp>=0x202a && cp<=0x202e) ||
            (cp>=0x2066 && cp<=0x2069)) return NULL;
        left-=n;
        p+=n;
    }
    const char *dot=strrchr(name,'.');
    if (!dot) return NULL;
    if ((!strcasecmp(dot,".epub") || !strcasecmp(dot,".txt")) && bytes<=100u*1024*1024) return "books";
    if (!strcasecmp(dot,".png") && bytes<=20u*1024*1024) return "pictures";
    if (!strcasecmp(dot,".ttf") && bytes<=32u*1024*1024) return "fonts";
    return NULL;
}

static bool hex_token(const cJSON *s,unsigned n) {
    return cJSON_IsString(s) && strlen(s->valuestring)==n &&
           strspn(s->valuestring,"0123456789abcdef")==n;
}

bool inbox_decode(inbox_list_t *list,const cJSON *root) {
    list->count=0;
    const cJSON *items=cJSON_GetObjectItemCaseSensitive(root,"items");
    if (!cJSON_IsObject(root) || !cJSON_IsArray(items)) return false;
    unsigned n=0;
    const cJSON *row;
    cJSON_ArrayForEach(row,items) {
        if (n>=INBOX_LIMIT || !cJSON_IsObject(row) || cJSON_GetArraySize(row)!=4) return false;
        const cJSON *id=cJSON_GetObjectItemCaseSensitive(row,"id");
        const cJSON *name=cJSON_GetObjectItemCaseSensitive(row,"name");
        const cJSON *hash=cJSON_GetObjectItemCaseSensitive(row,"sha256");
        const cJSON *size=cJSON_GetObjectItemCaseSensitive(row,"size");
        if (!hex_token(id,32) || !hex_token(hash,64) || !cJSON_IsString(name) ||
            !cJSON_IsNumber(size) || size->valueint<=0 || size->valuedouble!=size->valueint ||
            !inbox_folder(name->valuestring,size->valueint)) return false;
        for (unsigned i=0;i<n;i++) if (!strcmp(list->items[i].id,id->valuestring)) return false;
        inbox_item_t *item=&list->items[n++];
        strcpy(item->id,id->valuestring);
        strcpy(item->name,name->valuestring);
        strcpy(item->sha256,hash->valuestring);
        item->size=size->valueint;
    }
    list->count=n;
    return true;
}
