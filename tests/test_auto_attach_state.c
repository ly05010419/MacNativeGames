/* Portable state-machine tests, with synthetic identities only. */
#include "../games/totk/runtime/auto_attach_state.h"
#include <assert.h>
#include <stdio.h>
int main(void){
    AutoAttachState s={0};
    AutoAttachFrame f={.player=1,.arrow=2,.player_id=10,.arrow_id=20,.active=1,.drawn=1,.have_item=1};
    for(unsigned missing=0;missing<5;missing++){
        AutoAttachFrame inactive=f;
        if(missing==0)inactive.player=0;if(missing==1)inactive.arrow=0;
        if(missing==2)inactive.active=0;if(missing==3)inactive.paused=1;if(missing==4)inactive.drawn=0;
        assert(auto_attach_decide(&s,inactive,0)==AUTO_ATTACH_NONE && s.player==0);
    }
    assert(auto_attach_decide(&s,f,0)==AUTO_ATTACH_REPEAT);
    for(unsigned i=0;i<100;i++)assert(auto_attach_decide(&s,f,0)==AUTO_ATTACH_NONE);
    f.arrow_id++;f.pending=1;assert(auto_attach_decide(&s,f,0)==AUTO_ATTACH_NONE);
    f.pending=0;assert(auto_attach_decide(&s,f,0)==AUTO_ATTACH_NONE);
    f.arrow_id++;f.attached=1;assert(auto_attach_decide(&s,f,0)==AUTO_ATTACH_NONE);
    f.attached=0;assert(auto_attach_decide(&s,f,0)==AUTO_ATTACH_NONE);
    f.arrow_id++;f.have_item=0;assert(auto_attach_decide(&s,f,0)==AUTO_ATTACH_NONE);
    f.have_item=1;assert(auto_attach_decide(&s,f,0)==AUTO_ATTACH_NONE);
    f.arrow_id++;assert(auto_attach_decide(&s,f,f.arrow_id-1)==AUTO_ATTACH_REPEAT); /* stale removal ignored */
    f.attached=1;assert(auto_attach_decide(&s,f,f.arrow_id)==AUTO_ATTACH_REMOVE && s.suppressed);
    f.arrow++;f.arrow_id++;f.attached=0;assert(auto_attach_decide(&s,f,0)==AUTO_ATTACH_NONE);
    auto_attach_manual(&s);assert(!s.suppressed);f.arrow_id++;
    assert(auto_attach_decide(&s,f,0)==AUTO_ATTACH_REPEAT);
    s.suppressed=1;f.player_id++;f.arrow_id++;
    assert(auto_attach_decide(&s,f,0)==AUTO_ATTACH_REPEAT && !s.suppressed);
    f.arrow_id++;f.attached=1;f.paused=1;
    assert(auto_attach_decide(&s,f,f.arrow_id)==AUTO_ATTACH_NONE && !s.suppressed);
    puts("PASS: auto_attach_state inactive, identity, one-shot, manual priority, missing material, stale removal and suppression");
}
