/* Synthetic TOTK 1.4.3 (NS1 or NS2) module support: no game file is read. */
#if !defined(GAME_TOTK2) && !defined(TOTK_GAME_V143)
#define GAME_TOTK2 1
#endif
#include "../games/totk/runtime/auto_attach.c"
#include <assert.h>
#include <setjmp.h>
#include <sys/mman.h>
static jmp_buf failed;
static int expect_failure, wraps, saves;
static const char *saved_word;
int runtime_front_game_input(void){return 1;}
int runtime_setting_word(const char *file,char *word,size_t size){
    assert(!strcmp(file,"auto-attach.txt"));
    if(!saved_word)return 0;
    snprintf(word,size,"%s",saved_word);return 1;
}
void runtime_setting_save(const char *file,const char *word,const char *what){
    (void)word;(void)what;assert(!strcmp(file,"auto-attach.txt"));saves++;
}
void *runtime_hle_wrap_named(void *fn,const char *name){(void)name;wraps++;return fn;}
_Noreturn void runtime_fail(const char *why){
    if(expect_failure)longjmp(failed,1);
    fprintf(stderr,"unexpected failure: %s\n",why);abort();
}
#ifdef TOTK_GAME_V143
enum {
    AA_FILE=0x44f26b4,
    AA_TAIL=(AA_FILE+15)&~15u,
    AA_STUB=AA_TAIL+PAD_V143_AUTO_ATTACH,
    AA_DATA=(AA_FILE+0x3fff)&~0x3fffu,
    AA_LIMIT=AA_DATA-PAD_V143_VR_TOP-PAD_V143_SIZE,
    AA_TEXT_END=0x2bb9c00,
    AA_PATCH_OFF=0x3c90000,
    AA_PRE_ZERO=PAD_V143_AUTO_ATTACH,
    AA_POST_ZERO=PAD_V143_VR_TOP+PAD_V143_SIZE,
};
#else
enum {
    AA_FILE=0x44b819c,
    AA_STUB=0x44b81a0+1440,
    AA_DATA=0x44bc000,
    AA_LIMIT=AA_DATA,
    AA_TEXT_END=0x2c9b3a0,
    AA_PATCH_OFF=0x3c40000,
    AA_PRE_ZERO=1440,
    AA_POST_ZERO=64,
};
#endif
static Module fixture(void){
    Module m={.name="main",.file_size=AA_FILE,.size=AA_DATA+0x4000,.text_end=AA_TEXT_END,.patch_off=AA_PATCH_OFF};
    m.base=mmap(NULL,m.size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0);assert(m.base!=MAP_FAILED);
    for(unsigned i=0;i<sizeof auto_attach_guards/sizeof *auto_attach_guards;i++)
        memcpy(m.base+auto_attach_guards[i].off,&auto_attach_guards[i].word,4);
    return m;
}
