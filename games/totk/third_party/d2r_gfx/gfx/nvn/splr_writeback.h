/* Small uncompressed CPU feedback targets: copy on the producing GPU submission, then
   swizzle after its fence. Freshness and pool lifetime are still decided by
   wb_write_list_body / wb_target_begin, including later CPU overwrites. */
static uint64_t splr_wb_pending[128], splr_wb_staged, splr_wb_landed;
static unsigned splr_wb_npending;
static _Atomic int splr_wb_on=-1;
static int splr_wb_stage_on(void) {
    int on=atomic_load(&splr_wb_on);
    if(on<0){const char *e=getenv("TOTK_SPLR_WB_STAGE");on=!e||strcmp(e,"0");atomic_store(&splr_wb_on,on);}
    return on;
}
static void splr_wb_stage_set(int on) {
    atomic_store(&splr_wb_on,on!=0);
    MLOG("[flag] wb_stage = %d",on!=0);
}
void splr_wb_sub_note(uint64_t serial) {
    if(!splr_wb_stage_on())return;
    for(unsigned i=0;i<splr_wb_npending;i++)if(splr_wb_pending[i]==serial)return;
    if(splr_wb_npending<128)splr_wb_pending[splr_wb_npending++]=serial;
}
static size_t splr_wb_level(const tex_t *t,unsigned l,size_t *pitch) {
    int bw,bh,bpb=nvn_fmt_bpb(t->d.format,&bw,&bh);
    uint32_t w=MAX(t->d.width>>l,1u),h=MAX(t->d.height>>l,1u);
    *pitch=(size_t)((w+bw-1)/bw)*bpb;
    return *pitch*((h+bh-1)/bh);
}
void splr_wb_stage_encode(void) {
    uint64_t fence=g_fence+1;
    for(unsigned i=0;i<splr_wb_npending;i++){
        uint64_t serial=splr_wb_pending[i];
        pthread_mutex_lock(&g_smu);
        wb_ent *e=nvn_hm_get(&g_wb,&serial);
        if(!e||e->t.L.size>65536||e->t.d.target!=1||e->t.d.samples>1||fmt_depth(e->t.d.format)){
            pthread_mutex_unlock(&g_smu);continue;
        }
        int bw,bh;
        if(nvn_fmt_bpb(e->t.d.format,&bw,&bh)<=0||bw!=1||bh!=1){
            pthread_mutex_unlock(&g_smu);continue;
        }
        tex_t t=e->t;size_t total=0,pitch;
        unsigned layers=t.L.layers?t.L.layers:1;
        for(unsigned l=0;l<t.d.levels;l++)total+=splr_wb_level(&t,l,&pitch)*layers;
        id o=(__bridge id)e->obj;
        id<MTLTexture> mt=[o isKindOfClass:[NvPkg class]]?((NvPkg *)o)->tex:o;
        id<MTLBuffer> buf=e->stage?(__bridge id)e->stage:nil;
        if(!total||total>65536||!mt){pthread_mutex_unlock(&g_smu);continue;}
        if(!buf||buf.length<total){
            if(e->stage){defer_obj_release((__bridge id)e->stage);CFRelease(e->stage);e->stage=NULL;}
            buf=[g_dev newBufferWithLength:total options:MTLResourceStorageModeShared];
            if(buf)e->stage=(void *)CFBridgingRetain(buf);
        }
        void *stage=e->stage;
        pthread_mutex_unlock(&g_smu);
        if(!buf)continue;
        res_add(buf);size_t off=0;
        for(unsigned l=0;l<t.d.levels;l++)for(unsigned y=0;y<layers;y++){
            size_t n=splr_wb_level(&t,l,&pitch);
            enc_b_copy_texture_buffer(blit(),mt,y,l,MTLOriginMake(0,0,0),
                MTLSizeMake(MAX(t.d.width>>l,1u),MAX(t.d.height>>l,1u),1),buf,off,pitch,n);
            off+=n;
        }
        pthread_mutex_lock(&g_smu);e=nvn_hm_get(&g_wb,&serial);
        if(e&&e->stage==stage)e->stage_fence=fence;
        pthread_mutex_unlock(&g_smu);splr_wb_staged++;
    }
    splr_wb_npending=0;
}
int splr_wb_from_stage(void *entry) {
    wb_ent *e=entry;
    if(!BOTW_WB_IS_STAGED(e))return -1;
    const tex_t *t=&e->t;const uint8_t *src;
    @autoreleasepool {src=((__bridge id<MTLBuffer>)e->stage).contents;}
    void *tok;if(!wb_target_begin(t,&tok))return WB_POOL_GONE;
    size_t off=0,pitch;int ok=1;unsigned layers=t->L.layers?t->L.layers:1;
    for(unsigned l=0;l<t->d.levels&&ok;l++)for(unsigned y=0;y<layers&&ok;y++){
        size_t n=splr_wb_level(t,l,&pitch);
        ok=!nvn_swizzle(&t->d,l,y,src+off,pitch,t->mem);off+=n;
    }
    wb_target_end(tok);if(ok)g_wb_bytes+=off;
    if(++splr_wb_landed==1||splr_wb_landed%5000==0)
        MLOG("[splr-writeback] %llu staged feedback copies consumed (%llu encoded)",
            (unsigned long long)splr_wb_landed,(unsigned long long)splr_wb_staged);
    return ok;
}
