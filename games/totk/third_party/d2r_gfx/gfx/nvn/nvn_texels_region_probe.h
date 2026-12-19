/* Production ReadTexels/WriteTexels roundtrip, including the guest pool and Metal mirror. */
int mtl_probe_texels_region(void) {
    mtl_init();int checked=0;
    const int formats[]={0x25,0x19,0x1d,0x22,0x3a,0x3b,0x3c,0x41,0x48,0x79};
    for(int c=0;c<14;c++) {@autoreleasepool {
        tex_t t={0};t.serial=0xffffd000u+c;
        t.d=(nvn_texdesc){.width=2048,.height=1024,.depth=1,.levels=2,.target=1,.format=c<10?formats[c]:0x25,.samples=1};
        t.d.gob_switch2=c&1;   /* odd cases in the Switch 2's order inside a GOB, even ones in the Tegra X1's: the kernels
                                  take the texture's own (nvn_deswizzle_gpu.m s2), the expectation follows it */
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
#if defined(GAME_SPLR) && !TARGET_OS_IPHONE
        if (c==0 || c==11) {
            /* Cross a GOB boundary with a padded source. Verify all pool bytes
               in both orders, including the second layer of a mipmapped array. */
            uint8_t block[64];
            for (unsigned i=0;i<sizeof block;i++) block[i]=(uint8_t)(127-i);
            for (unsigned h=1;h<=4;h*=2) {
                unsigned w=4/h, layer=c==11;
                NVNcopyRegion tiny={.xoffset=15,.yoffset=7,.zoffset=layer,.width=w,.height=h,.depth=1};
                uint32_t rb,rs,zs,bpb_; uint64_t base; unsigned th,td;
                if (nvn_deswizzle_geom(&t.d,lv,layer,&rb,&rs,&zs,&base,&th,&td,&bpb_) || bpb_!=4) MDIE("tiny region geometry");
                for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w*4;x++)
                    expected[base+nvn_bl_offset_order(60+x,7+y,0,rb,rs,th,td,t.d.gob_switch2)]=block[16*y+x];
                nvn_dirty_protect(mem,size);
                uint64_t before=atomic_load(&g_texels_gpu_writes), stamp=nvn_dirty_now();
                mtl_write_texels(&t,lv,0,&tiny,block,16,sizeof block);
                if (memcmp(mem,expected,size)||before!=atomic_load(&g_texels_gpu_writes)||!nvn_dirty_since(mem,size,stamp))
                    MDIE("tiny region c%d h%u: wrong bytes, GPU wait or missing dirty mark",c,h);
                checked++;
            }
        }
#endif
        NVNcopyRegion r={.xoffset=17*bw,.yoffset=19*bh,.zoffset=c==11?1:c==12?2:0,.width=11*bw,.height=7*bh,.depth=c>=10&&c<=12?2:1};
        size_t wb=11*bpb,hb=7,row=wb+13,img=row*hb+29,n=img*r.depth+17;
        uint8_t *got=malloc(n),*want=malloc(n),*src=malloc(n);
        if(!got||!want||!src)MDIE("texels-region probe CPU buffers");memset(got,0xa7,n);memset(want,0xa7,n);
        for(int k=0;k<r.depth;k++){
            unsigned layer=is3d?0:r.zoffset+k;uint32_t rb,rs,zs,bpb_;uint64_t base;unsigned th,td;
            if(nvn_deswizzle_geom(&t.d,lv,layer,&rb,&rs,&zs,&base,&th,&td,&bpb_))MDIE("texels-region probe geometry");
            for(size_t j=0;j<hb;j++)for(size_t i=0;i<wb;i++)want[k*img+j*row+i]=mem[base+nvn_bl_offset_order(r.xoffset/bw*bpb+i,r.yoffset/bh+j,is3d?r.zoffset+k:0,rb,rs,th,td,t.d.gob_switch2)];
        }
        uint64_t reads=atomic_load(&g_texels_gpu_reads),writes=atomic_load(&g_texels_gpu_writes),res0[4],res1[4];
        mtl_pool_res_stats(res0);
        mtl_read_texels(&t,lv,0,&r,got,row,img);
        if(memcmp(got,want,n)){size_t nd=0,first=n;for(size_t i=0;i<n;i++)if(got[i]!=want[i]){nd++;if(first==n)first=i;}
            MLOG("[texels-region] case%d read: %zu of %zu bytes differ, the first at %zu (row %zu, column %zu of rows of %zu); got %02x %02x %02x %02x %02x %02x %02x %02x, want %02x %02x %02x %02x %02x %02x %02x %02x; tileH=%u tileD=%u layout size %llu",c,nd,n,first,first%img/row,first%img%row,row,
                 got[first],got[first+1],got[first+2],got[first+3],got[first+4],got[first+5],got[first+6],got[first+7],want[first],want[first+1],want[first+2],want[first+3],want[first+4],want[first+5],want[first+6],want[first+7],t.L.tileH,t.L.tileD,(unsigned long long)t.L.size);}
        if(memcmp(got,want,n)||memcmp(mem,expected,size)||atomic_load(&g_texels_gpu_reads)!=reads+(c!=13))MDIE("texels-region production read/guards/coverage case%d: data differs %d, pool changed %d, GPU reads +%llu (expected +%d), failures %llu",c,memcmp(got,want,n)!=0,memcmp(mem,expected,size)!=0,(unsigned long long)(atomic_load(&g_texels_gpu_reads)-reads),c!=13,(unsigned long long)atomic_load(&g_texels_gpu_failures));
        for(size_t i=0;i<n;i++)src[i]=(uint8_t)(i*19+(i>>3)+31);
        for(int k=0;k<r.depth;k++){
            unsigned layer=is3d?0:r.zoffset+k;uint32_t rb,rs,zs,bpb_;uint64_t base;unsigned th,td;
            nvn_deswizzle_geom(&t.d,lv,layer,&rb,&rs,&zs,&base,&th,&td,&bpb_);
            for(size_t j=0;j<hb;j++)for(size_t i=0;i<wb;i++)expected[base+nvn_bl_offset_order(r.xoffset/bw*bpb+i,r.yoffset/bh+j,is3d?r.zoffset+k:0,rb,rs,th,td,t.d.gob_switch2)]=src[k*img+j*row+i];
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
            for(size_t j=0;j<hb;j++)for(size_t i=0;i<wb;i++)expected[base+nvn_bl_offset_order(r.xoffset*4+i,r.yoffset+j,0,rb,rs,th,td,t.d.gob_switch2)]=src[j*row+i];
            if(memcmp(mem,expected,size))MDIE("texels-region GPU-owned guest pool mirror");res_remove(out);mtl_tex_release(&t);checked+=2;
        }
        if(c==1){
            /* CPU aliases retain the old operation ordering rather than snapshotting all source rows. */
            uint32_t rb,rs,zs,bpb_;uint64_t base;unsigned th,td;nvn_deswizzle_geom(&t.d,lv,0,&rb,&rs,&zs,&base,&th,&td,&bpb_);
            for(size_t j=0;j<hb;j++)for(size_t i=0;i<wb;i++)expected[base+nvn_bl_offset_order(r.xoffset*3+i,r.yoffset+j,0,rb,rs,th,td,t.d.gob_switch2)]=mem[3+j*row+i];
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
                for(size_t j=0;j<hb;j++)for(size_t i=0;i<wb;i++)expected[base+nvn_bl_offset_order(r.xoffset/bw*bpb+i,r.yoffset/bh+j,is3d?r.zoffset+k:0,rb,rs,th,td,t.d.gob_switch2)]=src[k*img+j*row+i];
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
    if(atomic_load(&g_texels_gpu_failures))MDIE("texels-region GPU failure");mtl_texels_gpu_report();return checked;
}
