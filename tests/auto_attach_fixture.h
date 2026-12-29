/* Synthetic NS2 module support: no game file is read. */
#define GAME_TOTK2 1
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
enum { AA_FILE=0x44b819c, AA_STUB=0x44b81a0+1440, AA_DATA=0x44bc000 };
static Module fixture(void){
    Module m={.name="main",.file_size=AA_FILE,.size=AA_DATA+0x4000,.text_end=0x2c9b3a0,.patch_off=0x3c40000};
    m.base=mmap(NULL,m.size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0);assert(m.base!=MAP_FAILED);
    for(unsigned i=0;i<sizeof auto_attach_guards/sizeof *auto_attach_guards;i++)
        memcpy(m.base+auto_attach_guards[i].off,&auto_attach_guards[i].word,4);
    return m;
}
