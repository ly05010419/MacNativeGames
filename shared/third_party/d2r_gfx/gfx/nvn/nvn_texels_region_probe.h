/* Production ReadTexels/WriteTexels roundtrip, including the guest pool and Metal mirror. */
#if defined(GAME_TMNT)
typedef struct { uint8_t *p; size_t n; _Atomic int stop; } dirty_create_race;
static void *dirty_create_racer(void *v) {
    dirty_create_race *r=v;
    while (!atomic_load(&r->stop)) { nvn_dirty_protect(r->p,r->n); dm_guest_write_prepare(r->p,r->n); }
    return NULL;
}
#endif
int mtl_probe_texels_region(void) {
    mtl_init();int checked=0;
    const int formats[]={0x25,0x19,0x1d,0x22,0x3a,0x3b,0x3c,0x41,0x48,0x79};
    for(int c=0;c<14;c++) {@autoreleasepool {
        tex_t t={0};t.serial=0xffffd000u+c;
        t.d=(nvn_texdesc){.width=2048,.height=1024,.depth=1,.levels=2,.target=1,.format=c<10?formats[c]:0x25,.samples=1};
        unsigned lv=0;
        if(c==10){t.d.target=2;t.d.width=1024;t.d.height=512;t.d.depth=4;lv=1;}
        if(c==11){t.d.target=4;t.d.depth=3;lv=1;}
        if(c==12){t.d.target=8;t.d.width=t.d.height=1024;t.d.levels=1;}
        if(c==13){t.d.width=t.d.height=128;t.d.levels=1;}
        nvn_tex_layout(&t.d,&t.L);size_t size=(t.L.size+getpagesize()-1)&~((size_t)getpagesize()-1);
        uint8_t *mem=mmap(NULL,size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0),*expected=malloc(size);
        if(mem==MAP_FAILED||!expected)MDIE("texels-region probe allocation");
        for(size_t i=0;i<size;i++)mem[i]=(uint8_t)(i*13+(i>>9)+c);memcpy(expected,mem,size);
        pool_t pool={0};pool.mem=mem;pool.size=size;pool.flags=0x24;t.pool=&pool;t.mem=mem;
        mtl_pool_add(mem,size);nvn_dirty_add_range(mem,size);
        int bw,bh,bpb=nvn_fmt_bpb(t.d.format,&bw,&bh),is3d=t.d.target==2;
        NVNcopyRegion r={.xoffset=17*bw,.yoffset=19*bh,.zoffset=c==11?1:c==12?2:0,.width=11*bw,.height=7*bh,.depth=c>=10&&c<=12?2:1};
        size_t wb=11*bpb,hb=7,row=wb+13,img=row*hb+29,n=img*r.depth+17;
        uint8_t *got=malloc(n),*want=malloc(n),*src=malloc(n);
        if(!got||!want||!src)MDIE("texels-region probe CPU buffers");memset(got,0xa7,n);memset(want,0xa7,n);
        for(int k=0;k<r.depth;k++){
            unsigned layer=is3d?0:r.zoffset+k;uint32_t rb,rs,zs,bpb_;uint64_t base;unsigned th,td;
            if(nvn_deswizzle_geom(&t.d,lv,layer,&rb,&rs,&zs,&base,&th,&td,&bpb_))MDIE("texels-region probe geometry");
            for(size_t j=0;j<hb;j++)for(size_t i=0;i<wb;i++)want[k*img+j*row+i]=mem[base+nvn_bl_offset(r.xoffset/bw*bpb+i,r.yoffset/bh+j,is3d?r.zoffset+k:0,rb,rs,th,td)];
        }
        uint64_t reads=atomic_load(&g_texels_gpu_reads),writes=atomic_load(&g_texels_gpu_writes),res0[4],res1[4];
        mtl_pool_res_stats(res0);
        mtl_read_texels(&t,lv,0,&r,got,row,img);
        if(memcmp(got,want,n)||memcmp(mem,expected,size)||atomic_load(&g_texels_gpu_reads)!=reads+(c!=13))MDIE("texels-region production read/guards/coverage case%d",c);
        for(size_t i=0;i<n;i++)src[i]=(uint8_t)(i*19+(i>>3)+31);
        for(int k=0;k<r.depth;k++){
            unsigned layer=is3d?0:r.zoffset+k;uint32_t rb,rs,zs,bpb_;uint64_t base;unsigned th,td;
            nvn_deswizzle_geom(&t.d,lv,layer,&rb,&rs,&zs,&base,&th,&td,&bpb_);
            for(size_t j=0;j<hb;j++)for(size_t i=0;i<wb;i++)expected[base+nvn_bl_offset(r.xoffset/bw*bpb+i,r.yoffset/bh+j,is3d?r.zoffset+k:0,rb,rs,th,td)]=src[k*img+j*row+i];
        }
        nvn_dirty_protect(mem,size);uint64_t stamp=nvn_dirty_now();mtl_write_texels(&t,lv,0,&r,src,row,img);
        if(memcmp(mem,expected,size)||atomic_load(&g_texels_gpu_writes)!=writes+(c!=13)||!nvn_dirty_since(mem,size,stamp))MDIE("texels-region production write case%d data=%d delta=%llu dirty=%d failures=%llu",c,memcmp(mem,expected,size),(unsigned long long)(atomic_load(&g_texels_gpu_writes)-writes),nvn_dirty_since(mem,size,stamp),(unsigned long long)atomic_load(&g_texels_gpu_failures));
        /* 2026-12-11: the conversion binds the texture's own storage; its pool stays out of the residency set, whose every
           allocation the driver wires whole at each submission (Tears of the Kingdom NS2's 4,512 MB texture pool went in
           at a ReadTexels, nvn_mtl.m texels_storage_buffer). TOTK_TEXELS_POOL_BUFFER=1 (the pool's buffer) fails here. */
        mtl_pool_res_stats(res1);
        if(res1[2]!=res0[2]||res1[3]!=res0[3])MDIE("texels-region case%d: ReadTexels / WriteTexels put the pool into the residency set (%llu pools of %llu bytes before, %llu of %llu after)",c,(unsigned long long)res0[2],(unsigned long long)res0[3],(unsigned long long)res1[2],(unsigned long long)res1[3]);
        checked++;
        if(c==0){
            /* First Metal sample must see the completed pool write; an already GPU-owned texture must
               keep BOTH its pool mirror and its Metal texture updated by a later WriteTexels. */
            op_hdr end={OP_END,8};mtl_sub_begin();mtl_exec((const uint8_t *)&end);id<MTLTexture> mt=tex_mtl(&t);
            if(!mt)MDIE("texels-region first texture");id<MTLBuffer> out=probe_buf(wb*hb);
            enc_b_copy_texture_buffer(blit(),mt,0,0,MTLOriginMake(r.xoffset,r.yoffset,0),MTLSizeMake(r.width,r.height,1),out,0,wb,wb*hb);
            mtl_sub_commit();mtl_finish();
            for(size_t j=0;j<hb;j++)if(memcmp((uint8_t *)out.contents+j*wb,src+j*row,wb))MDIE("texels-region first GPU sample");
            gpu_owned_mark(t.serial);for(size_t i=0;i<n;i++)src[i]^=0x69;
            mtl_write_texels(&t,lv,0,&r,src,row,img);memset(got,0xa7,n);mtl_read_texels(&t,lv,0,&r,got,row,img);
            for(size_t j=0;j<hb;j++)if(memcmp(got+j*row,src+j*row,wb))MDIE("texels-region GPU-owned Metal mirror");
            uint32_t rb,rs,zs,bpb_;uint64_t base;unsigned th,td;nvn_deswizzle_geom(&t.d,lv,0,&rb,&rs,&zs,&base,&th,&td,&bpb_);
            for(size_t j=0;j<hb;j++)for(size_t i=0;i<wb;i++)expected[base+nvn_bl_offset(r.xoffset*4+i,r.yoffset+j,0,rb,rs,th,td)]=src[j*row+i];
            if(memcmp(mem,expected,size))MDIE("texels-region GPU-owned guest pool mirror");res_remove(out);mtl_tex_release(&t);checked+=2;
        }
        if(c==1){
            /* CPU aliases retain the old operation ordering rather than snapshotting all source rows. */
            uint32_t rb,rs,zs,bpb_;uint64_t base;unsigned th,td;nvn_deswizzle_geom(&t.d,lv,0,&rb,&rs,&zs,&base,&th,&td,&bpb_);
            for(size_t j=0;j<hb;j++)for(size_t i=0;i<wb;i++)expected[base+nvn_bl_offset(r.xoffset*3+i,r.yoffset+j,0,rb,rs,th,td)]=mem[3+j*row+i];
            uint64_t before=atomic_load(&g_texels_gpu_writes);mtl_write_texels(&t,lv,0,&r,mem+3,row,img);
            if(memcmp(mem,expected,size)||atomic_load(&g_texels_gpu_writes)!=before)MDIE("texels-region overlapping source CPU fallback");checked++;
        }
        if(c!=13&&!texels_pool_buffer()){
            /* A buffer made over read-only pages takes none of the GPU's writes, with no error (probe, M6): the storage's
               buffer for a write is made with the tracked pages writable, also when they are protected at the time (another
               thread protecting them between WriteTexels' write preparation and the conversion). Without that, no byte of
               this write would arrive. */
            for(size_t i=0;i<n;i++)src[i]^=0x5a;
            for(int k=0;k<r.depth;k++){
                unsigned layer=is3d?0:r.zoffset+k;uint32_t rb,rs,zs,bpb_;uint64_t base;unsigned th,td;
                nvn_deswizzle_geom(&t.d,lv,layer,&rb,&rs,&zs,&base,&th,&td,&bpb_);
                for(size_t j=0;j<hb;j++)for(size_t i=0;i<wb;i++)expected[base+nvn_bl_offset(r.xoffset/bw*bpb+i,r.yoffset/bh+j,is3d?r.zoffset+k:0,rb,rs,th,td)]=src[k*img+j*row+i];
            }
            nvn_dirty_protect(mem,size);
            if(!texels_gpu_region(&t,lv,0,&r,src,row,img,0)||memcmp(mem,expected,size))MDIE("texels-region case%d: a GPU write over read-only tracked pages did not arrive (%s)",c,memcmp(mem,expected,size)?"bytes differ":"not converted");
            /* A span the write tracking does not hold whole may have read-only pages it cannot make writable: the CPU writes
               it. A read goes through as usual. */
            nvn_dirty_remove_range(mem);uint64_t left=atomic_load(&g_texels_gpu_cpu_writes);
            if(texels_gpu_region(&t,lv,0,&r,src,row,img,0)||atomic_load(&g_texels_gpu_cpu_writes)!=left+1)MDIE("texels-region case%d: the GPU wrote a span the write tracking does not hold",c);
            memset(got,0xa7,n);
            if(!texels_gpu_region(&t,lv,0,&r,got,row,img,1))MDIE("texels-region case%d: a read of an untracked span was not converted",c);
            for(int k=0;k<r.depth;k++)for(size_t j=0;j<hb;j++)if(memcmp(got+k*img+j*row,src+k*img+j*row,wb))MDIE("texels-region case%d: an untracked span read back wrong",c);
            nvn_dirty_add_range(mem,size);checked+=3;
        }
        mtl_pool_del(mem);nvn_dirty_remove_range(mem);mtl_finish();munmap(mem,size);free(expected);free(got);free(want);free(src);checked++;
    }}
#if defined(GAME_TMNT)
    /* A pool can share a protected page with an older pool. The Metal buffer must still support GPU writes. */
    { size_t pg=getpagesize(), size=3*pg;
      uint8_t *mem=mmap(NULL,size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0);
      if(mem==MAP_FAILED)MDIE("protected pool probe allocation");
      memset(mem,0,size); mtl_pool_add(mem,2*pg); nvn_dirty_add_range(mem,2*pg);
      nvn_dirty_protect(mem+pg,pg); mtl_pool_add(mem+pg,2*pg);
      void *mapped=NULL;uint64_t off=0;
      if(!mtl_addr((uint64_t)(mem+pg),2*pg,&mapped,&off))MDIE("protected pool lookup");
      id<MTLCommandBuffer> c=q_cb();id<MTLBlitCommandEncoder> e=[c blitCommandEncoder];
      [e fillBuffer:(__bridge id<MTLBuffer>)mapped range:NSMakeRange(off,2*pg) value:0x5a];
      [e endEncoding];cb_commit(c);cb_wait(c);dm_guest_write_prepare(mem,size);
      if(c.status!=MTLCommandBufferStatusCompleted || mem[pg]!=0x5a || mem[2*pg]!=0x5a)
          MDIE("protected pool GPU write mismatch status=%lu first=%u second=%u",(unsigned long)c.status,mem[pg],mem[2*pg]);
      mtl_pool_del(mem+pg);mtl_pool_del(mem);nvn_dirty_remove_range(mem);mtl_finish();munmap(mem,size);checked++;
    }
    { size_t pg=getpagesize(), size=3*pg; uint8_t *mem=mmap(NULL,size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0);
      if(mem==MAP_FAILED)MDIE("pool race probe allocation");
      memset(mem,0,size);mtl_pool_add(mem,2*pg);nvn_dirty_add_range(mem,2*pg);
      dirty_create_race r={.p=mem+pg,.n=pg};pthread_t worker;
      if(pthread_create(&worker,NULL,dirty_create_racer,&r))MDIE("pool race probe thread");
      for(int i=0;i<40;i++) { @autoreleasepool {
        mtl_pool_add(mem+pg,2*pg);void *mapped=NULL;uint64_t off=0;
        if(!mtl_addr((uint64_t)(mem+pg),2*pg,&mapped,&off))MDIE("pool race lookup");
        id<MTLCommandBuffer> c=q_cb();id<MTLBlitCommandEncoder> e=[c blitCommandEncoder];
        [e fillBuffer:(__bridge id<MTLBuffer>)mapped range:NSMakeRange(off,2*pg) value:(uint8_t)(i+1)];
        [e endEncoding];cb_commit(c);cb_wait(c);dm_guest_write_prepare(mem+pg,2*pg);
        if(c.status!=MTLCommandBufferStatusCompleted || mem[pg]!=(uint8_t)(i+1) || mem[2*pg]!=(uint8_t)(i+1))MDIE("pool race GPU mismatch iteration=%d",i);
        mtl_pool_del(mem+pg);
      }}
      atomic_store(&r.stop,1);pthread_join(worker,NULL);mtl_pool_del(mem);nvn_dirty_remove_range(mem);mtl_finish();munmap(mem,size);checked++;
    }
#endif
    if(atomic_load(&g_texels_gpu_failures))MDIE("texels-region GPU failure");mtl_texels_gpu_report();return checked;
}
