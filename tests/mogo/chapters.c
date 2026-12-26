// SPDX-License-Identifier: GPL-3.0-only
#include "app/reader.h"
#include <assert.h>
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <utime.h>
#include "txt_headings.h"

static int glyph(mogo_canvas_t *c,int x,int y,uint32_t cp,unsigned size,int ink,int paper) {
    (void)c; (void)x; (void)y; (void)cp; (void)size; (void)ink; (void)paper;
    return 24;
}

static void encoded(const char *path,book_txt_encoding_t encoding) {
    mogo_page_source_t s={0};
    mogo_position_t pos={0};
    assert(mogo_read_source(&s,path,&pos)==MOGO_OK);
    assert(s.index && s.encoding==encoding && s.chapters==3);
    assert(!strcmp(mogo_chapter_title(&s,0),"第一卷 星光"));
    assert(!strcmp(mogo_chapter_title(&s,1),"第一章 月光"));
    assert(!strcmp(mogo_chapter_title(&s,2),"第二章 星光"));
    assert(s.index->items[0].level==0 && s.index->items[1].level==1 && s.index->items[2].level==1);
    assert(!mogo_chapter_title(&s,3));
    mogo_index_t *original=s.index;
    uint32_t offset=pos.offset,turns=0;
    for (;;) {
        assert(s.index==original && s.len<=16387 && s.end>pos.offset && pos.offset==offset);
        assert(s.start<=pos.offset && pos.chapter<s.chapters);
        assert(mogo_chapter_progress(&s,pos)<=100);
        if (s.start==pos.offset) {
            for (unsigned i=0;i<=100;i++) {
                uint32_t at;
                assert(mogo_seek_percent(&s,path,i,&at) && at>=s.start && at<s.end);
                FILE *f=fopen(path,"rb");
                assert(f && !fseek(f,s.start,SEEK_SET));
                size_t len=s.end-s.start;
                unsigned char *data=malloc(len);
                assert(data && fread(data,1,len,f)==len && !fclose(f));
                size_t check=0;
                while (s.start+check<at) {
                    book_txt_unit_t u;
                    size_t step=book_txt_decode(encoding,data+check,len-check,&u);
                    assert(step && step<=len-check);
                    check+=step;
                }
                assert(s.start+check==at);
                if (i==100) {
                    book_txt_unit_t u;
                    assert(book_txt_decode(encoding,data+check,len-check,&u) && u.cp>32);
                }
                free(data);
            }
        }
        mogo_page_result_t result=mogo_draw_text_page(NULL,&s,pos,(mogo_type_t){.size=1,.margin=1,.spacing=1},glyph,NULL);
        if (!result.more) {
            assert(pos.chapter==2 && s.end==s.source_size);
            break;
        }
        assert(++turns<500 && result.next.offset>offset && result.next.offset<=s.end);
        if (result.next.chapter!=pos.chapter) assert(result.next.offset==s.end);
        offset=result.next.offset;
        pos=result.next;
        assert(mogo_read_source(&s,path,&pos)==MOGO_OK);
    }
    pos=(mogo_position_t){0,s.index->items[2].source};
    assert(mogo_read_source(&s,path,&pos)==MOGO_OK && pos.chapter==2);
    pos=mogo_chapter_start(&s,1);
    assert(mogo_read_source(&s,path,&pos)==MOGO_OK && pos.chapter==1 && pos.offset==s.start);
    uint32_t start=pos.offset;
    char *bytes=s.bytes;
    pos=(mogo_position_t){17,0};
    assert(mogo_read_source(&s,path,&pos)!=MOGO_OK && s.index==original && s.bytes==bytes && s.start==start);
    mogo_source_close(&s);
}

static void verify_cache(void) {
    mogo_page_source_t s={0};
    mogo_position_t p={0};
    const char *path="punctuation.txt";
    assert(setenv("X7P_TEST_INDEX_DIR","index",1)==0);
    assert(mogo_read_source(&s,path,&p)==MOGO_OK && s.chapters==3);
    assert(s.index->parts==2 && s.index->items[0].text_offset==strlen("说明\r\n"));
    assert(!strcmp(s.index->items[2].title,"第8章 放人！"));
    assert(s.index->items[1].part==1 && !s.index->items[1].text_offset);
    mogo_source_close(&s);
    DIR *d=opendir("index"); assert(d);
    struct dirent *e;
    char file[512]={0};
    while ((e=readdir(d))) if (strstr(e->d_name,".idx")) snprintf(file,sizeof file,"index/%s",e->d_name);
    assert(!closedir(d) && file[0]);
    FILE *f=fopen(file,"r+b"); assert(f);
    uint32_t v2=2;
    assert(!fseek(f,4,SEEK_SET) && fwrite(&v2,sizeof v2,1,f)==1 && !fclose(f));
    assert(mogo_read_source(&s,path,&p)==MOGO_OK && s.index->version==3 && s.chapters==3);
    mogo_source_close(&s);
    f=fopen(file,"r+b"); assert(f);
    assert(fseek(f,-2,SEEK_END)==0 && fputc('X',f)!=EOF && !fclose(f));
    assert(mogo_read_source(&s,path,&p)==MOGO_OK && s.chapters==3);
    mogo_source_close(&s);
    f=fopen(file,"rb"); assert(f);
    assert(!fseek(f,-2,SEEK_END) && fgetc(f)==0 && !fclose(f));
    f=fopen(file,"wb"); assert(f && fputs("short",f)>=0 && !fclose(f));
    assert(mogo_read_source(&s,path,&p)==MOGO_OK && s.chapters==3);
    mogo_source_close(&s);
    f=fopen(path,"wb"); assert(f && fputs("第十章 替换\n正文。",f)>=0 && !fclose(f));
    assert(mogo_read_source(&s,path,&p)==MOGO_OK && s.chapters==1);
    assert(!strcmp(s.index->items[0].title,"第十章 替换"));
    mogo_source_close(&s);
    path="same-time.txt";
    f=fopen(path,"wb"); assert(f);
    assert(fputs("Chapter 1\n",f)>=0);
    for (int i=0;i<7000;i++) assert(fputs("long preface\n",f)>=0);
    assert(fputs("Chapter 2\n",f)>=0 && !fclose(f));
    struct stat st;
    assert(!stat(path,&st));
    p=(mogo_position_t){0};
    assert(mogo_read_source(&s,path,&p)==MOGO_OK && s.chapters==2);
    assert(!strcmp(mogo_chapter_title(&s,1),"Chapter 2"));
    mogo_source_close(&s);
    f=fopen(path,"r+b");
    assert(f && !fseek(f,-2,SEEK_END) && fputc('3',f)!=EOF && !fclose(f));
    struct utimbuf times={st.st_atime,st.st_mtime};
    assert(!utime(path,&times));
    assert(mogo_read_source(&s,path,&p)==MOGO_OK && !strcmp(mogo_chapter_title(&s,1),"Chapter 3"));
    mogo_source_close(&s);
    assert(unsetenv("X7P_TEST_INDEX_DIR")==0);
}

static void authored(void) {
    mogo_page_source_t s={0};
    mogo_position_t p={0};
    const char *path="authored.epub";
    assert(mogo_read_source(&s,path,&p)==MOGO_OK && s.chapters==2 && mogo_toc_count(&s)==5);
    assert(!strcmp(mogo_toc_label(&s,0),"第一卷") && !strcmp(mogo_toc_label(&s,1),"序 & 言"));
    assert(mogo_toc_level(&s,0)==0 && mogo_toc_level(&s,1)==1 && mogo_toc_selected(&s,p)==1);
    struct book_epub *book=s.epub;
    assert(mogo_read_entry(&s,path,&p,0)!=MOGO_OK && !p.chapter && !p.offset);
    assert(mogo_read_entry(&s,path,&p,2)==MOGO_OK && s.epub==book && !p.chapter);
    assert(p.offset==strlen("序言\n") && !strncmp(s.bytes+p.offset,"星光",strlen("星光")));
    assert(mogo_toc_selected(&s,p)==2);
    char *before=s.bytes;
    assert(mogo_read_entry(&s,path,&p,4)!=MOGO_OK && s.bytes==before && !p.chapter && s.epub==book);
    assert(mogo_read_entry(&s,path,&p,3)==MOGO_OK && s.epub==book && p.chapter==1);
    assert(!strcmp(s.bytes+p.offset,"月光") && mogo_toc_selected(&s,p)==3);
    mogo_source_close(&s);
    assert(mogo_read_source(&s,path,&p)==MOGO_OK && mogo_toc_selected(&s,p)==3);
    unsigned last=0;
    for (unsigned pct=0;pct<=100;pct++) {
        unsigned expected=mogo_preview_percent(&s,pct);
        assert(mogo_read_percent(&s,path,&p,pct)==MOGO_OK && p.chapter==expected);
        unsigned progress=mogo_book_progress(&s,p);
        assert(progress>=last && progress<=100 && p.offset<s.len && (s.bytes[p.offset]&0xc0)!=0x80);
        last=progress;
    }
    assert(p.chapter==1 && !strcmp(s.bytes+p.offset,"光"));
    before=s.bytes;
    assert(mogo_read_percent(&s,"missing.epub",&p,50)!=MOGO_OK && s.bytes==before && p.chapter==1);
    assert(mogo_read_percent(&s,path,&p,101)!=MOGO_OK && s.bytes==before);
    p=(mogo_position_t){0};
    assert(mogo_read_source(&s,"legacy.epub",&p)==MOGO_OK && mogo_toc_count(&s)==2);
    assert(!strcmp(mogo_toc_label(&s,1),"月光") && mogo_toc_level(&s,1)==1);
    assert(mogo_read_entry(&s,"legacy.epub",&p,1)==MOGO_OK && !strcmp(s.bytes+p.offset,"月光"));
    assert(mogo_read_source(&s,"damaged.epub",&p)==MOGO_OK && mogo_toc_count(&s)==2);
    assert(!mogo_toc_label(&s,1) && mogo_toc_selected(&s,p)==1);
    assert(mogo_read_source(&s,"unmarked.epub",&p)==MOGO_OK && mogo_toc_count(&s)==1);
    assert(!strcmp(mogo_toc_label(&s,0),"单一目录") && mogo_toc_selected(&s,p)==UINT32_MAX);
    mogo_source_close(&s);
}

static void navigation_rules(void) {
    const char *path="headings.txt";
    FILE *f=fopen(path,"wb");
    assert(f);
    enum { count=sizeof accepted/sizeof accepted[0] };
    uint32_t offsets[count];
    for (unsigned i=0;i<count;i++) {
        offsets[i]=(uint32_t)ftell(f);
        assert(fprintf(f,"%s\r\n正文。\n",accepted[i].line)>0);
    }
    for (unsigned i=0;i<sizeof rejected/sizeof rejected[0];i++)
        assert(fprintf(f,"%s\n正文。\n",rejected[i])>0);
    assert(!fclose(f));
    mogo_page_source_t s={0};
    mogo_position_t pos={0};
    assert(mogo_read_source(&s,path,&pos)==MOGO_OK && s.chapters==count);
    bool in_volume=false;
    for (unsigned i=0;i<count;i++) {
        assert(!strcmp(mogo_chapter_title(&s,i),accepted[i].title));
        assert(s.index->items[i].level==(in_volume && !accepted[i].volume));
        in_volume|=accepted[i].volume;
        assert(mogo_read_entry(&s,path,&pos,i)==MOGO_OK);
        assert(pos.chapter==i && pos.offset==offsets[i]);
        assert(!strncmp(s.bytes,accepted[i].line,strlen(accepted[i].line)));
    }
    mogo_source_close(&s);
    f=fopen(path,"wb");
    assert(f && fputs("第一回合他败了\n第一章开始下雨了\n",f)>=0 && !fclose(f));
    pos=(mogo_position_t){0};
    assert(mogo_read_source(&s,path,&pos)==MOGO_OK);
    for (unsigned i=0;i<s.chapters;i++) assert(!strncmp(mogo_chapter_title(&s,i),"Part ",5));
    mogo_source_close(&s);
    printf("PASS TXT %d normalized headings and byte seeks, %zu rejected lines and prose fallback\n",
           count,sizeof rejected/sizeof rejected[0]);
}

int main(void) {
    navigation_rules();
    authored();
    encoded("utf8.txt",BOOK_TXT_UTF8);
    encoded("little.txt",BOOK_TXT_UTF16LE);
    encoded("big.txt",BOOK_TXT_UTF16BE);
    encoded("gbk.txt",BOOK_TXT_GBK);
    encoded("gb18030.txt",BOOK_TXT_GB18030);
    encoded("big5.txt",BOOK_TXT_BIG5);
    verify_cache();
    mogo_page_source_t s={0};
    mogo_position_t pos={0};
    assert(mogo_read_source(&s,"boundary.txt",&pos)==MOGO_OK);
    assert(s.index->parts==2 && s.index->part_start[1]==96*1024-2);
    assert(s.index->count==2 && s.index->items[0].part==1);
    assert(s.index->items[0].text_offset==strlen("正�文�\r\n"));
    assert(s.index->items[1].text_offset==strlen("正�文�\r\n序章 开始\r\n正文。\r"));
    assert(mogo_read_source(&s,"long.txt",&pos)==MOGO_OK);
    assert(s.chapters==3000 && s.index->parts<100);
    assert(!strcmp(s.index->items[2999].title,"Chapter 3000"));
    pos=mogo_chapter_start(&s,2499);
    assert(mogo_read_source(&s,"long.txt",&pos)==MOGO_OK && !strncmp(s.bytes,"Chapter 2500",12));
    assert(mogo_read_source(&s,"empty-bom.txt",&pos)==MOGO_ERR_INVALID_SIZE && s.chapters==3000);
    mogo_source_close(&s);
    puts("PASS EPUB NAV/NCX, fragments and fallback, six TXT encodings, 3000 chapters, cache rebuild, heading filters, legacy offsets and split scalars");
}
