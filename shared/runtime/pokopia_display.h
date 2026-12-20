/* Pokopia 2.0.1: main+0x22d580 calculates the pending display size;
 * +0x22d1e0 commits it; +0x22d638 calls the engine's resize (+0x1797280)
 * and FSR resize notification (+0x110ce00). Snapshot the request before
 * calculation. The four size getters read this frame's consistent pair.
 * Invalidate only its cached mode byte to enter the native rebuild path. */
#pragma once
#include "bananza_display.h"
enum { POKOPIA_DISPLAY_WORDS=11, POKOPIA_RESIZE_WORDS=11 };
static inline void pokopia_display_code(uint32_t code[POKOPIA_DISPLAY_WORDS],uintptr_t stub,uintptr_t page,uintptr_t resume) {
    const uint32_t words[POKOPIA_DISPLAY_WORDS]={
        0x90000010,0x91002210,0xc8dffe11,0xf940060f,0xeb0f023f,
        0x54000080, /* b.eq original */
        0xf9000a00, /* str x0,[x16,#16]: display controller */
        0x9100220f,0xc89ffdf1, /* stlr into this frame's size */
        0xaa0003f3, /* original mov x19,x0 */
        0x14000000
    };
    memcpy(code,words,sizeof words);
    int64_t delta=((int64_t)(page&~4095ULL)-(int64_t)(stub&~4095ULL))/4096;
    uint32_t imm=(uint32_t)delta&0x1fffff;
    code[0]=0x90000010|((imm&3)<<29)|((imm>>2)<<5);
    code[POKOPIA_DISPLAY_WORDS-1]=bananza_display_branch(stub+sizeof words-4,resume);
}

/* main+0x1f9bcc8 snapshots the scene's selected standard UI camera, after
 * waiting for the preceding UI work and before dispatching its next draw.
 * A custom camera (index -1) skips this path. Each slot owns a camera (+0x10),
 * its adapter (+0x180) and logical canvas (+0x300). The native size setter
 * updates all three before the snapshot; font layout uses this same canvas. */
enum { POKOPIA_UI_WORDS=19 };
static inline void pokopia_ui_code(uint32_t code[POKOPIA_UI_WORDS],uintptr_t stub,uintptr_t page,uintptr_t resume,uintptr_t resize) {
    const uint32_t words[POKOPIA_UI_WORDS]={
        0x90000010,0xf9400a10,0xd360fe11,0x92407e10,
        0xb943040b,0x9bb07d6c,0xd341fe2d,0x8b0d018c,
        0x9ad1098c,0xb943000a,0x6b0c015f,0x540000c0,
        0xa9be7be0,0x29022fec,0x910043e1,0x94000000,
        0xa8c27be0,0x91008001,0x14000000
    };
    memcpy(code,words,sizeof words);
    int64_t delta=((int64_t)(page&~4095ULL)-(int64_t)(stub&~4095ULL))/4096;
    uint32_t imm=(uint32_t)delta&0x1fffff;
    code[0]=0x90000010|((imm&3)<<29)|((imm>>2)<<5);
    code[15]=bananza_display_branch(stub+60,resize)|0x80000000u;
    code[18]=bananza_display_branch(stub+72,resume);
}
/* The draw callback sees committed dimensions. Native mode IDs can remain
 * equal across custom dimensions; invalidate its cached ID on extent changes.
 * graph: compare the crop (page+0x28, see pokopia_graph_step) instead of the controller's committed extent, so the
 * native resize never applies a size larger than the graph the render thread renders with. */
static inline void pokopia_resize_code(uint32_t code[POKOPIA_RESIZE_WORDS],uintptr_t stub,uintptr_t page,uintptr_t resume,int graph) {
    const uint32_t words[POKOPIA_RESIZE_WORDS]={
        0x90000010,0x91008210,0xf9402411,0xf940020f,0xeb0f023f,
        0x54000080,0x52801fee,0x3902000e,0xc89ffe11,
        0x39420008, /* original ldrb w8,[x0,#0x80] */
        0x14000000
    };
    memcpy(code,words,sizeof words);
    int64_t delta=((int64_t)(page&~4095ULL)-(int64_t)(stub&~4095ULL))/4096;
    uint32_t imm=(uint32_t)delta&0x1fffff;
    code[0]=0x90000010|((imm&3)<<29)|((imm>>2)<<5);
    if(graph)code[2]=0xf9400611;   /* ldr x17,[x16,#8]: page+0x28 */
    code[POKOPIA_RESIZE_WORDS-1]=bananza_display_branch(stub+sizeof words-4,resume);
}
static inline uint32_t pokopia_adrp(unsigned reg,uintptr_t pc,uintptr_t to) {
    int64_t delta=((int64_t)(to&~4095ULL)-(int64_t)(pc&~4095ULL))/4096;
    uint32_t imm=(uint32_t)delta&0x1fffff;
    return 0x90000000u|((imm&3)<<29)|((imm>>2)<<5)|reg;
}
/* The render graph at the committed size. Pokopia sizes its render context (rc+0x658 / +0x65c) once, at boot
 * (main+0xbacda4: the controller's +0x50 / +0x54, the size of its largest mode, which the controller's
 * initialisation main+0x22ca40 sets at +0x18 / +0x1c and the commit main+0x22d1e0 copies), and every screen texture
 * of its render graph from it (main+0xd3d620). A live size change committed the new display size (+0x48) and
 * resized the swapchain, but the graph stayed at the boot size: a larger picture paired the graph's depth with a
 * larger color target and the title UI's render-target push (main+0x1793bc0) failed until its stack ran empty
 * (12-12, pkp-grow-5; pkp-live-2: color 3360 wide, depth 2560), a smaller one drew the scene into 0.75 of the
 * targets. The game's own rebuild request (rc+0xf1c bit 1, main+0x1fee420) makes no texture (pkp-live-2).
 *
 * Who renders with which graph (12-13, pkp-switch-data-1, pkp-live-2 and the code): at the start of each frame the
 * render thread takes the current graph (sys+0x120) and the handed-off generation (sys+0x1d9 -> sys+0x1da) under
 * the graph lock (main+0x1fdfd60) and renders with that graph; inside the render the draw callback
 * (main+0x112e60c -> +0x22d638) applies the window crop, before the UI's push. A job worker hands the frames off:
 * the submit node main+0x2658b4c tail-calls the switch main+0x1fdd700 with no new graph, x0 = sys, x1 = its job
 * context, once per frame. The switch to a new graph waits for the render thread to take the previous frame, so it
 * is made on that worker, the way the game switches graphs at run time (main+0x20301c0: switch(sys, ctx, graph),
 * then its own reference released); made on the render thread it waits for itself (12-13, pkp-rebuild-graph-1).
 *
 * pokopia_graph_tail_code: the submit node branches to the host (pokopia_graph_submit in game_patches_ns2.c)
 * instead of the switch, with its x0-x2 and return address. The host either builds the boot's graph (main+0x882c60:
 * description 0x60985f9e, parameter 0xbae5890b) at the committed extent and switches to it, or switches with no new
 * graph as the node did. pokopia_graph_step orders the crop against the graphs: page+0x28 is the crop the native
 * resize applies (pokopia_resize_code, POKOPIA_ENGINE_EXTENT, pokopia_fsr_code) and is never larger than the graph
 * any render takes. A size change goes through an interim graph (pokopia_interim_extent: a quarter of the committed
 * size per axis, never larger than either graph): it shrinks the crop to the interim's size and waits until the native
 * resize has applied it (page+0x20), builds the interim and switches to it, waits until the old graph's render targets
 * are back in their pool, then builds the committed size, switches, and grows the crop once the render thread has
 * taken a frame handed off with it. page+0x30 counts the rebuilds.
 *
 * Why the interim (12-13, pkp-3360-1, pkp-release-1, pkp-freer-2): the render targets come from one pool of 3500 MiB
 * (main+0x112ef30), and a graph built while the old one is alive needs room for both. A graph's targets took 201 MB
 * at 1920x1080, 345 MB at 2560x1440 and 499 MB at 3360x1440 (about 100 MB a million pixels) over about 2594 MB the
 * rest of the game holds: at the title, 2560x1440 at boot, the 3360x1440 rebuild found it full and the first frame
 * crashed on the missing targets. The interim costs a sixteenth of the committed size's graph.
 *
 * When the old graph's targets are back. The switch hands off generation g with the interim as the current graph (the
 * hand-off gives the frame [sys+0x120], main+0x1fddb00-0x1fddb18: frame vt[0x60]); right after it the old graph's only
 * reference is the frame the render thread took before (pkp-release-1: strong 1 after each of the four switches).
 * That frame lets it go once the render thread has taken g (through the render context's deferred lists, or when the
 * frame is produced again: the graph was gone at the producer's frame after the take of g+1 all four times). Its
 * destroy queues its render targets on those lists (rc+0x7e8 / +0x820); the render thread, right after each take of a
 * new frame, closes the open list with a sync and releases the list closed one take before once that sync is done
 * (main+0x1fdcde4 calls rc->vt[0x10] = main+0x2565bac after the take; main+0x2560e60, no limit: [L+0x30] is only
 * ever set to 0), giving the storage back (main+0x17a5140, pkp-freer-2). So the targets are back after the release
 * that follows the take of g+3 at the latest, and before the render thread takes g+4 (pkp-release-1: back after the
 * take of g+3 three times, g+2 once). That count holds only if every hand-off is taken (the switch lets an untaken
 * frame go, main+0x1fddad0): the host waits for each take before it hands the next off while it drains, and a
 * hand-off made past that wait counts again from itself (pokopia_graph_dropped). */
typedef struct {
    uint64_t graph;     /* the extent of the graph the switch hands off: the boot's, then each rebuild's */
    uint64_t target;    /* the crop once the render thread renders with the rebuilt graph */
    uint64_t refused;   /* a committed extent outside the capacity, or whose graph was not built; tried once it changes */
    uint64_t final;     /* a size change: the committed extent built after the interim graph (0: none) */
    uint64_t back;      /* the extent before that change, built instead when the final graph is not */
    uint64_t build;     /* POKOPIA_GRAPH_BUILD: the extent to build */
    uint8_t pending;    /* switched to a rebuilt graph; the crop waits for the render thread to take it */
    uint8_t gen;        /* the hand-off generation (sys+0x1d9) the render thread must take; 0: the next hand-off's */
    uint8_t seen;       /* sys+0x1d9 right after that switch */
    uint8_t stage;      /* POKOPIA_SIZE_*: where a size change is */
    uint8_t drain;      /* on the interim: the generation whose take shows the old graph's targets back (0: not known yet) */
} pokopia_graph_state;
enum { POKOPIA_GRAPH_PASS, POKOPIA_GRAPH_BUILD };
enum { POKOPIA_GRAPH_SETTLED=1, POKOPIA_GRAPH_CROPPED=2, POKOPIA_GRAPH_REFUSED=4, POKOPIA_GRAPH_FOREIGN=8, POKOPIA_GRAPH_CHANGE=16 };
/* IDLE: no size change; SHRINK: the crop goes to the interim's size, then the interim is built; DRAIN: on the interim,
   waiting for the old graph's render targets; FINAL: switched to the committed size, waiting for its first take */
enum { POKOPIA_SIZE_IDLE, POKOPIA_SIZE_SHRINK, POKOPIA_SIZE_DRAIN, POKOPIA_SIZE_FINAL };
#ifndef POKOPIA_DRAIN_TAKES   /* the interim's first generation + 4: see the note above (a test's model builds it with fewer) */
#define POKOPIA_DRAIN_TAKES 4
#endif
static inline uint64_t pokopia_extent_min(uint64_t a,uint64_t b) {
    const uint32_t aw=(uint32_t)a,bw=(uint32_t)b,ah=(uint32_t)(a>>32),bh=(uint32_t)(b>>32);
    return (uint64_t)(ah<bh?ah:bh)<<32|(aw<bw?aw:bw);
}
/* The switch numbers its hand-offs 1..255 (main+0x1fdd934); 0: the render thread has taken none yet. */
static inline int pokopia_gen_reached(uint8_t taken,uint8_t gen) {
    return taken&&gen&&(unsigned)(taken+255-gen)%255<128;
}
static inline uint8_t pokopia_gen_add(uint8_t gen,unsigned n) {return (uint8_t)((gen-1u+n)%255u+1u);}
/* The interim graph of a change from now to committed, per axis: a quarter of the committed size, a multiple of 8 and
   at least 64, never larger than either, so the crop only shrinks on the way in and only grows on the way out. */
static inline uint32_t pokopia_interim_axis(uint32_t now,uint32_t committed) {
    uint32_t v=committed/4&~7u;
    if(v<64)v=64;
    if(v>committed)v=committed;
    if(v>now)v=now;
    return v;
}
static inline uint64_t pokopia_interim_extent(uint64_t now,uint64_t committed) {
    return (uint64_t)pokopia_interim_axis((uint32_t)(now>>32),(uint32_t)(committed>>32))<<32|pokopia_interim_axis((uint32_t)now,(uint32_t)committed);
}
/* One frame of the submit node, before its switch. committed: the controller's +0x48; cap: page+0; applied: the
 * crop the native resize applied last (page+0x20); taken: sys+0x1da; ours: the current graph has the boot's
 * description. *crop is page+0x28. BUILD: build the graph at s->build and switch to it now. */
static inline void pokopia_graph_idle(pokopia_graph_state *s) {s->stage=POKOPIA_SIZE_IDLE;s->final=s->back=0;s->drain=0;}
static inline int pokopia_graph_step(pokopia_graph_state *s,uint64_t committed,uint64_t cap,uint64_t applied,uint8_t taken,int ours,uint64_t *crop,unsigned *events) {
    *events=0;
    if(s->pending){
        if(!pokopia_gen_reached(taken,s->gen))return POKOPIA_GRAPH_PASS;
        s->pending=0;*crop=s->target;*events|=POKOPIA_GRAPH_SETTLED;
    }
    const uint32_t w=(uint32_t)committed,h=(uint32_t)(committed>>32);
    const int fits=w&&h&&w<=(uint32_t)cap&&h<=(uint32_t)(cap>>32);
    if(s->stage==POKOPIA_SIZE_FINAL)pokopia_graph_idle(s);   /* the render thread took the committed size's graph */
    if(s->stage==POKOPIA_SIZE_DRAIN){   /* on the interim: the latest size is built once the old graph's targets are back */
        if(!ours){*events|=POKOPIA_GRAPH_FOREIGN;return POKOPIA_GRAPH_PASS;}
        if(fits&&committed!=s->refused)s->final=committed;
        if(s->final==s->graph)pokopia_graph_idle(s);
        else{
            const uint64_t safe=pokopia_extent_min(s->graph,s->final);
            if(*crop!=safe){*crop=safe;*events|=POKOPIA_GRAPH_CROPPED;return POKOPIA_GRAPH_PASS;}
            if(!s->drain||!pokopia_gen_reached(taken,s->drain)||applied!=safe)return POKOPIA_GRAPH_PASS;
            s->build=s->final;return POKOPIA_GRAPH_BUILD;
        }
    }
    if(committed==s->graph||committed==s->refused||!fits){
        if(s->stage==POKOPIA_SIZE_SHRINK)pokopia_graph_idle(s);   /* the change is called off before its interim */
        if(committed==s->graph)s->refused=0;
        else if(!fits&&committed!=s->refused){s->refused=committed;*events|=POKOPIA_GRAPH_REFUSED;}
        if(*crop!=s->graph){*crop=s->graph;*events|=POKOPIA_GRAPH_CROPPED;}
        return POKOPIA_GRAPH_PASS;
    }
    if(!ours){*events|=POKOPIA_GRAPH_FOREIGN;return POKOPIA_GRAPH_PASS;}
    const uint64_t interim=pokopia_interim_extent(s->graph,committed);
    if(s->stage==POKOPIA_SIZE_IDLE){s->stage=POKOPIA_SIZE_SHRINK;s->back=s->graph;*events|=POKOPIA_GRAPH_CHANGE;}
    s->final=committed;
    if(*crop!=interim){*crop=interim;*events|=POKOPIA_GRAPH_CROPPED;return POKOPIA_GRAPH_PASS;}
    if(applied!=interim)return POKOPIA_GRAPH_PASS;
    s->build=interim;return POKOPIA_GRAPH_BUILD;
}
/* After the switch to the graph built at s->build; before / after: sys+0x1d9 around that switch. alone: no other
 * switch ran from before to after (another worker's submit, the game's own): one could hand a frame off with the old
 * graph inside that window, so its generation is not taken as the new graph's; the next hand-off counts instead. */
static inline void pokopia_graph_switched(pokopia_graph_state *s,uint64_t built,uint8_t before,uint8_t after,int alone) {
    s->graph=s->target=built;s->pending=1;s->seen=after;s->gen=alone&&after!=before?after:0;
    if(s->stage==POKOPIA_SIZE_SHRINK){s->stage=POKOPIA_SIZE_DRAIN;s->drain=s->gen?pokopia_gen_add(s->gen,POKOPIA_DRAIN_TAKES):0;}
    else if(s->stage==POKOPIA_SIZE_DRAIN)s->stage=POKOPIA_SIZE_FINAL;
}
/* After every other switch of the producer: the first hand-off after the rebuilt graph's switch returned, when its
 * own generation did not count; any later hand-off is made after the new graph was set. */
static inline void pokopia_graph_handed(pokopia_graph_state *s,uint8_t after) {
    if(s->pending&&!s->gen&&after!=s->seen){
        s->gen=after;
        if(s->stage==POKOPIA_SIZE_DRAIN&&!s->drain)s->drain=pokopia_gen_add(after,POKOPIA_DRAIN_TAKES);
    }
}
/* A hand-off made on the interim before the render thread took the one before (the host's wait ran out): that frame
 * was let go untaken, the old graph's last frame may go later than counted, so the count starts again from it. */
static inline void pokopia_graph_dropped(pokopia_graph_state *s,uint8_t after) {
    if(s->stage==POKOPIA_SIZE_DRAIN&&s->drain)s->drain=pokopia_gen_add(after,POKOPIA_DRAIN_TAKES);
}
/* The graph at s->build was not built: the interim not built leaves the graph as it was; the committed size's not
 * built builds the size before the change instead, and that one not built leaves the interim. committed is refused
 * until it changes. */
static inline void pokopia_graph_failed(pokopia_graph_state *s,uint64_t committed) {
    s->refused=committed;
    if(s->stage==POKOPIA_SIZE_DRAIN&&s->back&&s->build!=s->back){s->final=s->back;return;}
    pokopia_graph_idle(s);
}
/* The submit node's tail call (main+0x2658b58 `b main+0x1fdd700`) and the game's own switch call (main+0x2030238
 * `bl main+0x1fdd700`) branch here: ldr x16,host / br x16, x0-x7 and x30 as the switch would have them. */
enum { POKOPIA_GRAPH_TAIL_WORDS=4 };
static inline void pokopia_graph_tail_code(uint32_t code[POKOPIA_GRAPH_TAIL_WORDS],uint64_t host) {
    code[0]=0x58000050;   /* ldr x16,#8 */
    code[1]=0xd61f0200;   /* br x16 */
    memcpy(code+2,&host,sizeof host);
}
/* A graph's set-up. The frame (main+0x1fdcde4) sets the graph it took up (main+0x1fee420: rc->vt[0xf0], then every
 * pass's vt[0x40]; a pass that draws sub-graphs, vtable main+0x346d8a0, sets its sub-graphs up there, main+0x2570d84)
 * only when a set-up was requested: rc->vt[0xd0] (main+0x2565300) turns rc+0xf1c bit 1 into bit 0, which the render
 * loop acknowledges (main+0x883124: main+0x1fdcf20). The switch requests one (rc->vt[0xc0], main+0x1fddb58) when
 * sys+0x1f8 bit 0 is set (main+0x91cc80 sets it on the game's own request). A graph the producer switched to was
 * rendered without one: the sub-graph pass's first draw found no render pass begun (12-13, pkp-graph-hand-1).
 * pokopia_graph_setup_code replaces the frame's request check (main+0x1fdce78: ldr x8,[x22] / mov x0,x22 /
 * ldr x8,[x8,#0xd0] / blr x8) with a call of the host with x0 = rc and x1 = the renderer the frame took
 * ([x29+0x18], written by the take main+0x1fdfd60 through main+0x1fdce1c); the host returns what rc->vt[0xd0]
 * returns, and makes the first frame that renders a rebuilt graph a requested set-up. */
enum { POKOPIA_GRAPH_SETUP_WORDS=4 };
static inline void pokopia_graph_setup_code(uint32_t code[POKOPIA_GRAPH_SETUP_WORDS],uintptr_t at,uintptr_t stub) {
    code[0]=0xaa1603e0;   /* mov x0,x22: the render context */
    code[1]=0xf9400fa1;   /* ldr x1,[x29,#0x18]: the renderer the frame took */
    code[2]=bananza_display_branch(at+8,stub)|0x80000000u;   /* bl stub */
    code[3]=0xd503201f;   /* nop */
}
/* What the frame reports. requested: rc->vt[0xd0]'s result (1: the game asked for a set-up, rc+0xf1c bit 0 now set);
 * renderer: the graph the frame took; unset: the rebuilt graph's renderer while no frame has rendered it, else 0.
 * DUE: the frame sets its graph up, as the game asked; FIRST: this frame is the rebuilt graph's first. The set-up stays
 * the game's own: forcing one on the rebuilt graph's first frame (12-13, F2) hung the render loop. Its acknowledgement
 * (main+0x883124 -> 0x1fdcf20) waits for a switch to set sys+0x1e8 bit 24 (main+0x1fddd48) while the producer's next
 * frame waits for the render (pkp-rebuild-shrink-1, pkp-interim-1: sys+0x1e8 0x6028001f), and it did not avoid the
 * crash on a larger size (pkp-graph-setup-1); four rebuilds without it ran (pkp-release-1). */
enum { POKOPIA_SETUP_DUE=1, POKOPIA_SETUP_FIRST=2 };
static inline unsigned pokopia_graph_setup_decide(uint32_t requested,uintptr_t renderer,uintptr_t unset) {
    const unsigned r=requested&1?POKOPIA_SETUP_DUE:0;
    return unset&&renderer==unset?r|POKOPIA_SETUP_FIRST:r;
}
enum { POKOPIA_FSR_WORDS=3 };
/* main+0x22d688 `ldp w1,w2,[x19,#0x48]` (the engine resize's size) becomes `ldp w1,w2,[x16,#0x28]`: x16 is the page
 * there, loaded by the capacity patch at main+0x22d684. */
enum { POKOPIA_ENGINE_EXTENT=0x29450a01 };
/* main+0x22d6a4 `ldp w4,w5,[x19,#0x48]` (the FSR notification's size) branches here; x16 is free after the call
 * before it. */
static inline void pokopia_fsr_code(uint32_t code[POKOPIA_FSR_WORDS],uintptr_t stub,uintptr_t page,uintptr_t resume) {
    code[0]=pokopia_adrp(16,stub,page);
    code[1]=0x29451604;   /* ldp w4,w5,[x16,#0x28] */
    code[2]=bananza_display_branch(stub+8,resume);
}
/* The display snapshot (pokopia_display_code) for a live render graph: a new request also becomes the controller's
 * largest-mode size (+0x18 / +0x1c, and the second record's +0x34 / +0x38), which main+0x22ca40 sets from the same
 * getters at boot and the commit carries to +0x50, the render context's source, and which bounds the dynamic
 * resolution (main+0x22cd20: +0x20 = min(+0x18, scale x width)); as at a boot at the new size. */
enum { POKOPIA_DISPLAY_GRAPH_WORDS=13 };
static inline void pokopia_display_graph_code(uint32_t code[POKOPIA_DISPLAY_GRAPH_WORDS],uintptr_t stub,uintptr_t page,uintptr_t resume) {
    const uint32_t words[POKOPIA_DISPLAY_GRAPH_WORDS]={
        0x90000010,0x91002210,0xc8dffe11,0xf940060f,0xeb0f023f,
        0x540000c0, /* b.eq original */
        0xf9000a00, /* str x0,[x16,#16]: display controller */
        0x9100220f,0xc89ffdf1, /* stlr into this frame's size */
        0xf9000c11, /* str x17,[x0,#0x18]: the largest mode's size */
        0xf8034011, /* stur x17,[x0,#0x34]: the second record's */
        0xaa0003f3, /* original mov x19,x0 */
        0x14000000
    };
    memcpy(code,words,sizeof words);
    code[0]=pokopia_adrp(16,stub,page);
    code[POKOPIA_DISPLAY_GRAPH_WORDS-1]=bananza_display_branch(stub+sizeof words-4,resume);
}
/* The scene passes' dynamic-resolution extent. 2.0.1 compiles its canvas,
 * 1920x1080, into the render code as float constants and multiplies them by
 * the dynamic-resolution scale: the viewport the scene target binds record
 * (main+0x113ebc0, and +0x113ee90 of the same shape), the one +0x10edc40
 * records inline, and the scaled extent of +0x10ee374. The canvas itself is
 * sized by the four getters patch_pokopia_display redirects to this frame's
 * committed size (page+0x10), so at 2520x1080 the targets were 2520 wide and
 * these passes drew 1920 of them: the band on the right (12-12, pkp-bpif-1:
 * 3,745 viewports 1920 wide in 4 s, from these call sites). Each fmov of a
 * constant becomes a branch to a veneer that converts the committed width or
 * height instead. At every site the scratch register holds only the constant
 * and is written again before any read; no branch lands in between. */
enum { POKOPIA_EXTENT_WORDS=4, POKOPIA_EXTENT_SITES=8 };
typedef struct { uint32_t site, fmov, mov_site, mov; uint8_t scratch, sreg, field; } pokopia_extent_site;
static const pokopia_extent_site pokopia_extent_sites[POKOPIA_EXTENT_SITES]={
    {0x10ee1c8,0x1e270101,0x10ee1c0,0x52a89e08,8,1,0x10},  /* +0x10edc40: fmov s1,w8  (1920.0) */
    {0x10ee1d4,0x1e270141,0x10ee1a8,0x52a890ea,10,1,0x14}, /*             fmov s1,w10 (1080.0) */
    {0x10ee3a4,0x1e270101,0x10ee3a0,0x52a89e08,8,1,0x10},  /* +0x10ee374: fmov s1,w8 */
    {0x10ee3b0,0x1e270121,0x10ee390,0x52a890e9,9,1,0x14},  /*             fmov s1,w9 */
    {0x113ec90,0x1e270100,0x113ec84,0x52a89e08,8,0,0x10},  /* +0x113ebc0: fmov s0,w8 */
    {0x113eca8,0x1e270121,0x113ec8c,0x52a890e9,9,1,0x14},  /*             fmov s1,w9 */
    {0x113ef48,0x1e270100,0x113ef3c,0x52a89e08,8,0,0x10},  /* +0x113ee90: fmov s0,w8 */
    {0x113ef60,0x1e270121,0x113ef44,0x52a890e9,9,1,0x14},  /*             fmov s1,w9 */
};
static inline void pokopia_extent_code(uint32_t code[POKOPIA_EXTENT_WORDS],uintptr_t stub,uintptr_t page,uintptr_t resume,const pokopia_extent_site *s) {
    int64_t delta=((int64_t)(page&~4095ULL)-(int64_t)(stub&~4095ULL))/4096;
    uint32_t imm=(uint32_t)delta&0x1fffff,t=s->scratch;
    code[0]=0x90000000u|((imm&3)<<29)|((imm>>2)<<5)|t;          /* adrp x<t>,page */
    code[1]=0xb9400000u|(uint32_t)(s->field/4)<<10|t<<5|t;      /* ldr w<t>,[x<t>,#field]: committed width or height */
    code[2]=0x1e230000u|t<<5|s->sreg;                            /* ucvtf s<sreg>,w<t> */
    code[3]=bananza_display_branch(stub+12,resume);
}
/* Native window creation argument copied at main+0x17953f4. Flag +2
 * enables the engine's bounded resize path; +0x94/+0x98 are its maximum
 * swapchain extent. Without it the engine tears down the entire graphics
 * context (main+0x1794fc0), requiring a full graphics resource lifecycle. */
static inline int pokopia_window_capacity(void *buffer,size_t n,unsigned w,unsigned h) {
    if(n!=0xa0||!w||!h||w>3840||h>2160)return 0;
    uint8_t *p=buffer;if(p[2]>1)return 0;
    p[2]=1;memcpy(p+0x94,&w,4);memcpy(p+0x98,&h,4);return 1;
}

/* main+0x8cd860 transfers the active gameplay camera into its render view.
 * +0x1f20 on the view is its own projection aspect (not copied by the game);
 * +0x14c on the gameplay camera drives its projection and world/screen math.
 * Change both before native view/frustum construction, and recompute the
 * gameplay camera's native view/projection cache when its aspect changes. */
enum { POKOPIA_CAMERA_WORDS=19 };
static inline void pokopia_camera_code(uint32_t code[POKOPIA_CAMERA_WORDS],uintptr_t stub,uintptr_t page,uintptr_t resume,uintptr_t update) {
    const uint32_t words[POKOPIA_CAMERA_WORDS]={
        0xaa0003f3,0x90000010,0xf9400a10,0xd360fe11,
        0x1e230200,0x1e230221,0x1e211800,0xbd1f2260,
        0xbd414e81,0x1e212000,0x54000100,0xbd014e80,
        0xa9bf7be0,0xaa1403e0,0x52800021,0x52800022,
        0x94000000,0xa8c17be0,0x14000000
    };
    memcpy(code,words,sizeof words);
    int64_t delta=((int64_t)(page&~4095ULL)-(int64_t)((stub+4)&~4095ULL))/4096;
    uint32_t imm=(uint32_t)delta&0x1fffff;
    code[1]=0x90000010|((imm&3)<<29)|((imm>>2)<<5);
    code[16]=bananza_display_branch(stub+64,update)|0x80000000u;
    code[18]=bananza_display_branch(stub+72,resume);
}
