/* Installer failures are atomic with respect to this feature's two calls and veneer. */
#include "auto_attach_fixture.h"
static uint32_t word_at(Module m,uint64_t at){uint32_t w;memcpy(&w,m.base+at,4);return w;}
static uint64_t target(Module m,uint64_t at){
    uint32_t w=word_at(m,at);assert((w&0x7c000000)==0x14000000);
    int64_t d=w&0x3ffffff;if(d&(1<<25))d-=1<<26;return at+d*4;
}
static void untouched(Module m){
    assert(word_at(m,AUTO_ATTACH_POLL_CALL)==auto_attach_guards[0].word &&
           word_at(m,AUTO_ATTACH_REQUEST_CALL)==auto_attach_guards[1].word);
    assert(!wraps && !runtime_auto_attach_available());
}
static void refuses(Module m,uint64_t stub){
    expect_failure=1;
    if(!setjmp(failed)){runtime_auto_attach_install(&m,stub);assert(!"installer accepted invalid image");}
    expect_failure=0;untouched(m);
}
int main(void){
    unsetenv("TOTK_EXPORT_IOS");unsetenv("TOTK_AUTO_ATTACH");unsetenv("TOTK_AUTO_ATTACH_LOG");
    Module m=fixture();
    const unsigned guards=sizeof auto_attach_guards/sizeof *auto_attach_guards;
    assert(auto_attach_guards[0].off==AUTO_ATTACH_POLL_CALL && auto_attach_guards[1].off==AUTO_ATTACH_REQUEST_CALL);
    for(unsigned i=0;i<guards;i++){
        uint64_t at=auto_attach_guards[i].off;
        uint32_t before=word_at(m,at),wrong=before^1;memcpy(m.base+at,&wrong,4);
        /* A corrupted call must remain corrupted on refusal; all other calls remain original. */
        expect_failure=1;
        if(!setjmp(failed)){runtime_auto_attach_install(&m,AA_STUB);assert(!"accepted mismatched guard");}
        expect_failure=0;assert(!wraps && !installed);
        assert(word_at(m,at)==wrong);
        assert(word_at(m,AUTO_ATTACH_POLL_CALL)==(at==AUTO_ATTACH_POLL_CALL?wrong:auto_attach_guards[0].word));
        assert(word_at(m,AUTO_ATTACH_REQUEST_CALL)==(at==AUTO_ATTACH_REQUEST_CALL?wrong:auto_attach_guards[1].word));
        for(size_t j=0;j<sizeof veneer;j++)assert(!m.base[AA_STUB+j]);
        memcpy(m.base+at,&before,4);
        Module short_text=m;short_text.text_end=at+3;refuses(short_text,AA_STUB);
    }
    refuses(m,AA_STUB+1);refuses(m,AA_LIMIT);refuses(m,AA_LIMIT-sizeof veneer+16);
    refuses(m,m.patch_off-16);refuses(m,AA_FILE-16);
    Module bad=m;bad.size--;refuses(bad,AA_STUB);
    m.base[AA_STUB+sizeof veneer-1]=1;refuses(m,AA_STUB);m.base[AA_STUB+sizeof veneer-1]=0;
    setenv("TOTK_AUTO_ATTACH","invalid",1);refuses(m,AA_STUB);unsetenv("TOTK_AUTO_ATTACH");
    runtime_auto_attach_install(&m,AA_STUB);
    assert(installed && !enabled && !runtime_auto_attach_locked() && wraps==2 && !saves);
    assert(target(m,AUTO_ATTACH_POLL_CALL)==AA_STUB && target(m,AUTO_ATTACH_REQUEST_CALL)==AA_STUB+224);
    const unsigned offsets[]={120,136,148,164,192,268};
    const uint64_t targets[]={AUTO_ATTACH_STOCK_QUERY,AUTO_ATTACH_REQUEST_ENTRY,AUTO_ATTACH_REMOVE_ENTRY,
                              AUTO_ATTACH_POLL_ENTRY,AUTO_ATTACH_POLL_ENTRY,AUTO_ATTACH_REQUEST_ENTRY};
    for(unsigned i=0;i<6;i++)assert(target(m,AA_STUB+offsets[i])==targets[i]);
    for(unsigned i=2;i<guards;i++)assert(word_at(m,auto_attach_guards[i].off)==auto_attach_guards[i].word);
    for(unsigned i=0;i<AA_PRE_ZERO;i++)assert(!m.base[(AA_STUB-AA_PRE_ZERO)+i]);
    for(unsigned i=0;i<AA_POST_ZERO;i++)assert(!m.base[AA_DATA-AA_POST_ZERO+i]);
    runtime_auto_attach_choose(1);assert(enabled && saves==1);
    runtime_auto_attach_choose(0);assert(!enabled && saves==2);
    munmap(m.base,m.size);
    const char *saved[]={NULL,"off\n","junk\n"," \ton\n","on\n","off\n",NULL,"off\n","on\n"};
    const char *env[]={NULL,NULL,NULL,NULL,"0","1","","on","off"};
    const int want[]={0,0,0,1,0,1,0,1,0};
    for(unsigned i=0;i<sizeof saved/sizeof *saved;i++){
        m=fixture();saved_word=saved[i];if(env[i])setenv("TOTK_AUTO_ATTACH",env[i],1);else unsetenv("TOTK_AUTO_ATTACH");
        installed=0;runtime_auto_attach_install(&m,AA_STUB);assert(enabled==want[i]);
        assert(runtime_auto_attach_locked()==!!(env[i] && *env[i]));
        if(env[i] && *env[i]){int before=saves;runtime_auto_attach_choose(!want[i]);assert(enabled==want[i] && saves==before);}
        munmap(m.base,m.size);
    }
    printf("PASS: %s %u guard mutations, truncated text, layout, occupied veneer, branch targets, default and saved/environment precedence\n",
           AUTO_ATTACH_VERSION_LABEL,guards);
}
