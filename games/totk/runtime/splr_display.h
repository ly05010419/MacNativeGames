/* Splatoon Raiders v65536 native gsys display calculation. Two 0x208-byte
   mode banks each contain forty {width,height,mode} records. Preserve mode
   tags, scales, flags and the rest of the controller. The original compare
   resumes before its native extent publication and resize notification. */
#pragma once
#include "bananza_display.h"
enum { SPLR_DISPLAY_WORDS=17 };
static inline void splr_display_code(uint32_t code[SPLR_DISPLAY_WORDS],uintptr_t stub,
                                    uintptr_t resume,unsigned w,unsigned h) {
    const uint32_t words[SPLR_DISPLAY_WORDS]={
        0xd2800010|(w<<5),0xf2c00010|(h<<5),
        0x9103d271,0x910bf26d,0x5280050e,
        0xf9000230,0xf90001b0,
        0x91003231,0x910031ad,0x710005ce,0x54ffff61,
        0x5280000a|(w<<5),0x5280000b|(h<<5),
        0x5280000d|(w<<5),0x5280000e|(h<<5),
        0x6b0d015f,bananza_display_branch(stub+64,resume)
    };
    memcpy(code,words,sizeof words);
}

/* main+0x34e223c consumes the final dynamic texture budgets from the
   gsys creation argument, after resource overrides. Scale x8, preserve x9. Keep the original budget per
   1080p pixel and its 64 KiB allocation alignment. Never shrink retail pools. */
enum { SPLR_POOL_WORDS=11 };
static inline void splr_pool_code(uint32_t code[SPLR_POOL_WORDS],uintptr_t stub,
                                 uintptr_t resume,unsigned w,unsigned h) {
    uint64_t pixels=(uint64_t)w*h,base=1920ULL*1080,a=pixels,b=base;
    while(b){uint64_t t=a%b;a=b;b=t;}
    unsigned numerator=(unsigned)(pixels/a),denominator=(unsigned)(base/a);
    const uint32_t words[SPLR_POOL_WORDS]={
        0xa9432668, /* ldp x8,x9,[x19,#0x30] (original) */
        0xd2800010|(numerator<<5),0xd2800011|(denominator<<5),
        0x9b107d08, /* mul x8,x8,x16 */
        0x8b110108,0xd1000508,0x9ad10908, /* ceil division by x17 */
        0x91403d08,0x913ffd08,0x9270bd08, /* round up to 64 KiB */
        bananza_display_branch(stub+40,resume)
    };
    memcpy(code,words,sizeof words);
    if(pixels<=base)for(unsigned i=1;i<10;i++)code[i]=0xd503201f;
}
