// SPDX-License-Identifier: GPL-3.0-only
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static int failure;
static const char *present;

static int card_stat(const char *path,struct stat *st) {
    if (present && !strcmp(path,present)) {
        *st=(struct stat){.st_mode=S_IFREG};
        return 0;
    }
    errno=failure;
    return -1;
}
static FILE *card_open(const char *path,const char *mode) {
    assert(path && !strcmp(mode,"rb"));
    errno=failure;
    return NULL;
}
#define stat(p,s) card_stat(p,s)
#define fopen card_open
#include "../../src/mogo/book/book_dictionary.c"
#undef fopen
#undef stat

int main(void) {
    char path[128];
    book_dictionary_result_t result;
    for (int sign=-1;sign<=1;sign+=2) {
        failure=sign*ENOENT;
        present="dict/installed/chinese.mgdict";
        assert(book_dictionary_path("dict",BOOK_DICTIONARY_CHINESE,path,sizeof path));
        assert(!strcmp(path,present));
        failure=sign*ENOTDIR;
        present="dict/.previous/chinese.mgdict";
        assert(book_dictionary_path("dict",BOOK_DICTIONARY_CHINESE,path,sizeof path));
        assert(!strcmp(path,present));
        failure=sign*ENOENT;
        present=NULL;
        assert(book_dictionary_path("dict",BOOK_DICTIONARY_CHINESE,path,sizeof path));
        assert(!strcmp(path,"dict/chinese.mgdict"));
        assert(book_dictionary_lookup(path,"字",&result,NULL,NULL)==BOOK_DICTIONARY_MISSING);
        failure=sign*EIO;
        present="dict/installed/chinese.mgdict";
        assert(book_dictionary_path("dict",BOOK_DICTIONARY_CHINESE,path,sizeof path));
        assert(!strcmp(path,"dict/chinese.mgdict"));
        assert(book_dictionary_lookup(path,"字",&result,NULL,NULL)==BOOK_DICTIONARY_IO);
    }
    return 0;
}
