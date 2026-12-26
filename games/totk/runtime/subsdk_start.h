/* Validate jobs while main is private and writable. Restore all original words
 * in the service snapshot, then disable a failing job before main is sealed. */
#include "subsdk_service.h"
#include <spawn.h>
#include <sys/wait.h>
#include <mach-o/dyld.h>
#include <limits.h>

typedef struct {
    uint32_t slot,distance,length,first,original[16];
} ExlDirectory;
typedef struct {
    ExlDirectory entry;
    struct { unsigned count; ExlRecord *hooks; } records;
    uint32_t *original;
    size_t prefix, input, image, extent;
    unsigned extended,nlinks,parents;
    ExlBinding *links;
    uint8_t **targets;
    const uint8_t *job, *expected;
    uint8_t *state;
    size_t bytes;
    unsigned rw, direct, active, scalar_lo, scalar_hi;
} ExlJob;
static ExlJob exl_jobs[9];
static unsigned exl_count,exl_tracked;
static unsigned char *exl_direct,*exl_disabled;
static uint32_t *exl_counters;
static const uint32_t *exl_sites;
static int exl_dynamic;

static void exl_parse(Module *m,ExlJob *j) {
    const uint8_t *end=m->base+m->file_size;
    unsigned distance=j->entry.distance,length=j->entry.length;
    need(distance<=m->file_size && length<=0x2000000 &&
         distance>=length+sizeof(ExlResult)+0xc010,"plugin packet extent");
    const uint8_t *job=end-distance;
    uint32_t header[8];
    need(length>=sizeof header,"short plugin job");
    memcpy(header,job,sizeof header);
    uint32_t image=header[0],rw=header[5];
    need(image<=0x200000 && rw<image && !(rw&4095) && !(image&7) &&
         header[3]<=8192 && length>=sizeof header+image+8*header[3],"invalid plugin layout");
    size_t cursor=sizeof header+image+8*header[3];
    if(header[4]&EXL_SCALARS) {
        need(cursor+8==length,"private scalar extent");
        memcpy(&j->scalar_lo,job+cursor,4);
        memcpy(&j->scalar_hi,job+cursor+4,4);
        cursor+=8;
        need(j->scalar_lo>=rw && j->scalar_lo<j->scalar_hi &&
             j->scalar_hi<=image-((header[4]&EXL_EXT)?16:0) &&
             !((j->scalar_lo|j->scalar_hi)&7),"private BSS bounds");
        for(unsigned i=0;i<header[3];i++) {
            uint32_t at;
            memcpy(&at,job+32+image+8*i,4);
            need(at<j->scalar_lo || at>=j->scalar_hi,"relocation in private scalar range");
        }
    }
    if(header[4]&EXL_ENV) {
        unsigned n;
        need((header[4]&EXL_EXT) && cursor+4<=length,"peer directory");
        memcpy(&n,job+cursor,4);
        cursor+=4;
        need(n && n<10,"peer count");
        while(n--) {
            uint32_t h[4];
            need(cursor+16<=length,"peer header");
            memcpy(h,job+cursor,16);
            cursor+=16;
            need(h[0]<10 && !(j->parents&(1u<<h[0])) && h[3]<=length-cursor,"peer layout");
            j->parents|=1u<<h[0];
            cursor+=h[3];
        }
    }
    need(cursor==length,"job extent");
    const uint8_t *expected=job+length;
    uint32_t count;
    memcpy(&count,expected,4);
    j->extended=header[4]&EXL_EXT;
    j->image=j->extent=image;
    need((count || j->extended) && count<=(exl_dynamic?EXL_SIZE/4:16),"invalid plugin count");
    j->prefix=4+sizeof(ExlRecord)*(count<16?16:count);
    j->input=(header[4]>>31)?EXL_SIZE:EXL_INPUT;
    size_t bytes=image+(j->extended?EXL_BIG_HEAP:EXL_HEAP)-rw,total=j->prefix+bytes;
    need(distance>=length+total+0xc010,"short plugin result");
    size_t data_off=page_up(expected+total-m->base+rw);
    need(data_off+page_up(bytes)+0xc010<=m->file_size,"plugin state extent");

    j->records.count=count;
    j->records.hooks=calloc(count+1,sizeof(ExlRecord));
    need(j->records.hooks!=NULL,"record allocation");
    memcpy(j->records.hooks,expected+4,count*sizeof(ExlRecord));
    j->original=j->entry.original;
    if(exl_dynamic) {
        need((size_t)(job-m->base)>=4*count && !(distance&3),"original words extent");
        j->original=(uint32_t *)(job-4*count);
    }
    j->job=job;
    j->expected=expected;
    j->state=m->base+data_off;
    j->bytes=bytes;
    j->rw=rw;
    j->direct=!header[2];
    if(j->extended) {
        ExlFooter footer;
        need(exl_dynamic && image-rw>=16 && !(image&15),"extended image");
        memcpy(&footer,job+32+image-16,16);
        need(footer.slot==j->entry.slot && footer.count<=(image-rw-16)/16,"binding extent");
        j->nlinks=footer.count;
        j->links=calloc(footer.count+1,sizeof(ExlBinding));
        j->targets=calloc(footer.count+1,sizeof(uint8_t *));
        need(j->links && j->targets,"binding allocation");
        size_t limit=image-16-16*footer.count;
        j->extent=limit;
        memcpy(j->links,job+32+limit,16*footer.count);
        for(unsigned i=0;i<footer.count;i++) {
            ExlBinding b=j->links[i];
            if(b.shadow<j->extent) j->extent=b.shadow;
            need(b.size && b.shadow>=rw && b.shadow<=limit && b.size<=limit-b.shadow,
                 "shadow extent");
        }
    }

}

static int exl_accept(ExlJob *j,const uint8_t *result) {
    const uint8_t *ref=j->expected;
    if(memcmp(result,ref,4)) return 0;
    size_t used=4+16ul*j->records.count;
    if(memcmp(result+used,ref+used,j->prefix-used)) return 0;
    const uint8_t *live=result+j->prefix,*saved=ref+j->prefix;
    if(memcmp(live,saved,j->bytes)) {
        if(!j->scalar_hi || j->nlinks) return 0;
        size_t lo=j->scalar_lo-j->rw,hi=j->scalar_hi-j->rw;
        if(memcmp(live,saved,lo) || memcmp(live+hi,saved+hi,j->bytes-hi)) return 0;
        for(size_t i=lo;i<hi;i+=8) {
            uint64_t a,b;
            memcpy(&a,live+i,8);
            memcpy(&b,saved+i,8);
            if(a!=b && (!a || !b || a>UINT32_MAX || b>UINT32_MAX)) return 0;
        }
    }
    for(unsigned i=0;i<j->records.count;i++) {
        ExlRecord r,old=j->records.hooks[i];
        memcpy(&r,result+4+16*i,16);
        if(!memcmp(&old,&r,16)) continue;
        if(!j->direct || old.fp!=4 || r.fp!=4 || r.site!=old.site || r.call!=old.call ||
           r.site<EXL_RO || r.site>EXL_SIZE-4 || (r.site&3)) return 0;
        for(unsigned b=0;b<32;b+=8)
            if(!((old.callback^old.call)>>b&255)!=!((r.callback^r.call)>>b&255)) return 0;
    }
    // Commit only after every record and the normalized state passed.
    memcpy(j->records.hooks,result+4,used-4);
    memcpy(j->state,result+j->prefix,j->bytes);
    return 1;
}

static int exl_verify(ExlJob *j,const uint8_t *snapshot) {
    size_t total=j->prefix+j->bytes;
    FILE *input=tmpfile();
    need(input && fwrite(j->job,1,j->entry.length,input)==j->entry.length,"plugin job");
    if(j->direct || j->parents)
        need(fwrite(snapshot,1,j->input,input)==j->input,"plugin snapshot");
    need(!fseek(input,0,SEEK_SET),"plugin input rewind");
    int fd[2];
    need(!pipe(fd),"plugin result pipe");
    char exe[PATH_MAX];
    uint32_t size=sizeof exe;
    need(!_NSGetExecutablePath(exe,&size),"plugin executable path");
    char *args[]={exe,"--plugin-init",NULL}, *env[]={NULL};
    posix_spawn_file_actions_t actions;
    posix_spawnattr_t attr;
    need(!posix_spawnattr_init(&attr) &&
         !posix_spawnattr_setflags(&attr,POSIX_SPAWN_CLOEXEC_DEFAULT) &&
         !posix_spawn_file_actions_init(&actions) &&
         !posix_spawn_file_actions_adddup2(&actions,fileno(input),0) &&
         !posix_spawn_file_actions_adddup2(&actions,fd[1],1) &&
         !posix_spawn_file_actions_addopen(&actions,2,"/dev/null",O_WRONLY,0),
         "plugin service descriptors");
    pid_t pid;
    need(!posix_spawn(&pid,exe,&actions,&attr,args,env),"plugin service spawn");
    posix_spawn_file_actions_destroy(&actions);
    posix_spawnattr_destroy(&attr);
    fclose(input);
    close(fd[1]);
    int status=0;
    pid_t done=0;
    uint8_t *result=malloc(total);
    size_t got=0;
    need(result && !fcntl(fd[0],F_SETFL,O_NONBLOCK),"plugin result buffer");
    for(unsigned j=0;j<600;j++) {
        while(got<total) {
            ssize_t n=read(fd[0],result+got,total-got);
            if(n<=0) break;
            got+=n;
        }
        if(done) break;
        done=waitpid(pid,&status,WNOHANG);
        if(done<0 && errno==EINTR) done=0;
        if(!done) usleep(10000);
    }
    close(fd[0]);
    if(!done){kill(pid,SIGKILL);waitpid(pid,&status,0);}
    int ok=done==pid && WIFEXITED(status) && !WEXITSTATUS(status) && got==total &&
           exl_accept(j,result);
    if(!ok) {
        const char *reason=!done || (WIFSIGNALED(status) && WTERMSIG(status)==SIGALRM) ? "timeout" :
            done<0 ? "wait failed" : WIFSIGNALED(status) ? "child crashed" :
            WEXITSTATUS(status) ? "initialization rejected" :
            got!=total ? "incomplete response" : "startup result mismatch";
        fprintf(stderr,"[plugin-init] subsdk%u verification failed: %s (status=%d, bytes=%zu/%zu)\n",
                j->entry.slot,reason,status,got,total);
    }
    if(!ok && got==total) {
        size_t first=0;
        while(first<got && result[first]==j->expected[first]) first++;
        if(first<got) fprintf(stderr,"[plugin-init] first result difference at %#zx\n",first);
    }
    free(result);
    return ok;
}

typedef struct { uint8_t *base; size_t begin,end; } ExlRegion;
static ExlRegion exl_regions[13];
static pthread_key_t exl_tls_key,exl_tlr_key;

static int exl_runtime_write(unsigned owner,unsigned off,const void *src,size_t n) {
    if(owner>=13) return -1;
    ExlRegion r=exl_regions[owner];
    if(!r.base || off<r.begin || off>r.end || n>r.end-off) return -1;
    memmove(r.base+off,src,n);
    return 0;
}

static ExlJob *exl_owner(unsigned slot) {
    for(unsigned i=0;i<exl_count;i++)
        if(exl_jobs[i].active && exl_jobs[i].entry.slot==slot) return exl_jobs+i;
    return NULL;
}

static void *(*exl_game_resolve)(const char *);
#define EXL_GAME_FUNCTION 0xaff
static int exl_bind(ExlJob *j) {
    unsigned fixes;
    memcpy(&fixes,j->job+12,4);
    for(unsigned k=0;k<fixes;k++) {
        unsigned target;
        memcpy(&target,j->job+32+j->image+8*k+4,4);
        unsigned id=UINT32_MAX-target;
        if(id<EXL_NIMPORT && !exl_imports[id]) return 0;
    }
    for(unsigned i=0;i<10;i++) if((j->parents&(1u<<i)) && !exl_owner(i)) return 0;
    for(unsigned k=0;k<j->records.count;k++) {
        ExlRecord w=j->records.hooks[k];
        if(w.fp!=EXL_WRITE) continue;
        unsigned owner=w.call&255;
        if(owner>=13 || w.call>>8>15 || !(w.call>>8) || (w.site&3)) return 0;
        ExlRegion r=owner==j->entry.slot?
            (ExlRegion){j->state-j->rw,j->rw,j->extent}:exl_regions[owner];
        if(!r.base || w.site>r.end || r.end-w.site<4) return 0;
        if(w.site<r.begin && memcmp(r.base+w.site,j->original+k,4)) return 0;
    }
    for(unsigned k=0;k<j->nlinks;k++) {
        ExlBinding b=j->links[k];
        if(b.owner==EXL_GAME_FUNCTION) {
            if(!exl_game_resolve || b.size!=4 || b.offset!=b.shadow+4 || b.offset>=j->image) return 0;
            const char *name=(const char *)j->job+32+b.offset;
            size_t len=strnlen(name,j->image-b.offset);
            if(!len || len>=256 || len==j->image-b.offset || strncmp(name,"_ZN2nn",6)) return 0;
            if(!j->targets[k]) j->targets[k]=exl_game_resolve(name);
            if(!j->targets[k]) return 0;
            continue;
        }
        if(b.owner&EXL_LITERAL) continue;
        unsigned owner=b.owner&255;
        if(owner>=12) return 0;
        ExlRegion r=exl_regions[owner];
        if(b.owner&EXL_DEPEND) {
            if(!r.base) return 0;
            continue;
        }
        if(b.owner&EXL_FUNCTION) {
            if(!r.base || owner>=10 || (b.offset&3) || b.offset>=r.begin ||
               b.size>r.begin-b.offset) return 0;
            j->targets[k]=r.base+b.offset;
            continue;
        }
        if(!r.base || b.offset<r.begin || b.offset>r.end || b.size>r.end-b.offset) return 0;
        j->targets[k]=r.base+b.offset;
        // A disabled earlier writer makes this snapshot stale.
        for(ExlJob *prev=exl_jobs;prev<j;prev++) if(!prev->active)
            for(unsigned l=0;l<prev->nlinks;l++) {
                ExlBinding p=prev->links[l];
                if(p.owner==b.owner && p.offset==b.offset) return 0;
            }
    }
    return 1;
}

static uintptr_t exl_local(const ExlJob *j,size_t off) {
    for(unsigned i=0;i<j->nlinks;i++) {
        ExlBinding b=j->links[i];
        if(j->targets[i] && off>=b.shadow && off-b.shadow<b.size)
            return (uintptr_t)j->targets[i]+(off-b.shadow);
    }
    return (uintptr_t)(j->state-j->rw)+off;
}

static void exl_prepare(Module *m) {
    if(m->file_size<0xc010) return;
    const uint8_t *end=m->base+m->file_size;
    if(memcmp(end-16,"MNGHOOK1",8)) return;
    need(memcmp(end-96,"EXLSVC01",8)!=0,"old plugin ABI; rebuild");
    int chains=!memcmp(end-96,"EXLSVC05",8);
    exl_dynamic=chains || !memcmp(end-96,"EXLSVC04",8);
    int group=exl_dynamic || !memcmp(end-96,"EXLSVC03",8);
    if(!group && memcmp(end-96,"EXLSVC02",8)) return;
    uint32_t tracked,offset;
    memcpy(&tracked,end-8,4);
    need(tracked<=(exl_dynamic?EXL_TEXT_END/4:16),"hook count");
    exl_tracked=tracked;
    exl_direct=calloc(tracked+1,1);
    exl_disabled=calloc(tracked+1,1);
    need(exl_direct && exl_disabled,"trace allocation");
    exl_sites=(const uint32_t *)(end-80);
    if(exl_dynamic) {
        uint32_t sites,counters;
        memcpy(&sites,end-80,4);
        memcpy(&counters,end-76,4);
        need(sites<=m->file_size && sites>=counters+(chains?8ull:4ull)*tracked &&
             counters>=0xc010+page_up(4*tracked) &&
             !((m->file_size-counters)&16383) && !(sites&3),"trace extent");
        exl_sites=(const uint32_t *)(end-sites);
        exl_counters=(uint32_t *)(end-counters);
    }
    if(group) {
        memcpy(&exl_count,end-88,4);
        memcpy(&offset,end-84,4);
        need(exl_count && exl_count<=9 && offset==0x9000,"plugin directory");
        size_t stride=exl_dynamic?16:sizeof(ExlDirectory);
        for(unsigned i=0;i<exl_count;i++)
            memcpy(&exl_jobs[i].entry,end-0xc010+offset+i*stride,stride);
    } else {
        exl_count=1;
        memcpy(&exl_jobs[0].entry.distance,end-88,8);
    }
    unsigned index=0,slots=0;
    uint8_t *snapshot=NULL;
    const uint8_t *previous=m->base+m->patch_off;
    for(unsigned i=0;i<exl_count;i++) {
        ExlJob *j=exl_jobs+i;
        exl_parse(m,j);
        need(j->entry.slot<10 && !(slots&(1u<<j->entry.slot)) && j->entry.first==index &&
             j->job>=previous && (!exl_dynamic || (const uint8_t *)j->original>=previous),"overlapping or invalid plugin");
        slots|=1u<<j->entry.slot;
        previous=j->state+page_up(j->bytes);
        uint32_t text;
        memcpy(&text,j->job+16,4);
        if(text&EXL_TP) {
            text &= EXL_TEXT_MASK;
            need(exl_dynamic && text<=j->rw,"plugin TLS text");
            size_t bytes=exl_tp_size(j->state-j->rw,text);
            need(previous<=(const uint8_t *)exl_sites &&
                 bytes<=(size_t)((const uint8_t *)exl_sites-previous),"plugin TLS space");
            need(exl_tp_patch(j->state-j->rw,text,(uint32_t *)previous,exl_tls_key,exl_tlr_key),
                 "plugin TLS rewrite");
            previous+=bytes;
        }
        if(exl_dynamic) need(previous<=(const uint8_t *)exl_sites,"trace overlaps state");
        if((j->direct || j->parents) && !snapshot) {
            need(m->file_size>=EXL_SIZE,"short main");
            snapshot=malloc(EXL_SIZE);
            need(snapshot!=NULL,"plugin snapshot memory");
            memcpy(snapshot,m->base,EXL_SIZE);
        }
        for(unsigned k=0;k<j->records.count;k++) {
            unsigned site=j->records.hooks[k].site;
            unsigned tag=j->records.hooks[k].fp;
            if(tag==EXL_DELTA) {
                need((site>>24)<10 && (j->parents&(1u<<(site>>24))) && !(site&7),"peer change");
                continue;
            }
            if(tag==EXL_WRITE) { need(j->extended,"module write protocol"); continue; }
            if(j->direct && tag>=4) {
                need(exl_dynamic && tag<=6 && site>=EXL_RO && site<EXL_SIZE && !(site&3) &&
                     j->original[k]==j->records.hooks[k].call,"data patch extent");
                continue;
            }
            need(!(site&3) && site<EXL_TEXT_END,"plugin site");
            if(!group && j->direct) j->original[k]=j->records.hooks[k].call;
            if(j->direct && j->records.hooks[k].fp==2) continue;
            uint32_t item;
            need(index<tracked,"short hook table");
            memcpy(&item,exl_sites+index,4);
            if(chains) item &= 0x7fffffff;
            need(item==site,"hook order");
            exl_direct[index++]=j->direct;
        }
    }
    need(index==tracked,"inconsistent hook count");
    if(snapshot) for(unsigned i=0;i<exl_count;i++) {
        ExlJob *j=exl_jobs+i;
        for(unsigned k=0;k<j->records.count;k++)
            if(j->records.hooks[k].fp<EXL_WRITE) memcpy(snapshot+j->records.hooks[k].site,&j->original[k],4);
    }
    // Publish all region addresses before resolving forward function bindings.
    for(unsigned i=0;i<exl_count;i++) {
        ExlJob *j=exl_jobs+i;
        char key[48];
        snprintf(key,sizeof key,"TOTK_DISABLE_SUBSDK%u",j->entry.slot);
        const char *off=group?getenv(key):NULL;
        j->active=!(off && !strcmp(off,"1"));
        if(j->active)
            exl_regions[j->entry.slot]=(ExlRegion){j->state-j->rw,j->rw,j->extent};
    }
    for(unsigned i=0;i<exl_count;i++) {
        ExlJob *j=exl_jobs+i;
        if(j->active && (!exl_bind(j) || !exl_verify(j,snapshot))) j->active=0;
    }
    // A failed provider can invalidate an earlier member of the same cycle.
    for(unsigned pass=0;pass<exl_count;pass++) {
        int changed=0;
        for(unsigned i=0;i<exl_count;i++) {
            ExlJob *j=exl_jobs+i;
            if(!j->active) {
                exl_regions[j->entry.slot]=(ExlRegion){0};
            } else if(!exl_bind(j)) {
                j->active=0;
                exl_regions[j->entry.slot]=(ExlRegion){0};
                changed=1;
            }
        }
        if(!changed && pass) break;
    }
    for(unsigned i=0;i<exl_count;i++) {
        ExlJob *j=exl_jobs+i;
        if(j->active) continue;
        need(group,"plugin init changed; rebuild required");
        unsigned first=j->entry.first;
        for(unsigned k=0;k<j->records.count;k++) {
            if(j->records.hooks[k].fp>=EXL_WRITE) continue;
            if(j->direct && j->records.hooks[k].fp>=4) continue;
            if(chains && (!j->direct || j->records.hooks[k].fp!=2) &&
               (exl_sites[first]&0x80000000u)) {
                if(j->direct) {
                    // A replacement has no replay instruction in its wrapper.
                    unsigned live=0;
                    for(unsigned n=0;n<exl_count;n++) {
                        ExlJob *peer=exl_jobs+n;
                        if(!peer->active || !peer->direct) continue;
                        for(unsigned t=0;t<peer->records.count;t++)
                            if(peer->records.hooks[t].site==j->records.hooks[k].site &&
                               (peer->records.hooks[t].fp==0 || peer->records.hooks[t].fp==3)) live=1;
                    }
                    if(!live) memcpy(m->base+j->records.hooks[k].site,&j->original[k],4);
                }
                ((uint32_t *)exl_sites)[tracked+first]=1;
                exl_disabled[first++]=1;
                continue;
            }
            memcpy(m->base+j->records.hooks[k].site,&j->original[k],4);
            if(!j->direct || j->records.hooks[k].fp!=2) exl_disabled[first++]=1;
        }
        fprintf(stderr,"[plugin-init] subsdk%u disabled (%s), skipped %u records\n",
                j->entry.slot,"requested, failed or unavailable dependency",j->records.count);
    }
    free(snapshot);
}

static uintptr_t exl_rebase(Module *m,const ExlJob *j,uintptr_t value) {
    if(value-EXL_MAIN<EXL_SIZE) return (uintptr_t)m->base+(value-EXL_MAIN);
    if(value-EXL_MODULE<j->bytes+j->rw) return exl_local(j,value-EXL_MODULE);
    if(value-EXL_IMPORT<EXL_NIMPORT) return exl_imports[value-EXL_IMPORT];
    if(value-EXL_PEER<(10ul<<24)) {
        ExlJob *owner=exl_owner((unsigned)((value-EXL_PEER)>>24));
        size_t off=value&0xffffff;
        need(owner && off<owner->rw+owner->bytes,"peer pointer");
        return exl_local(owner,off);
    }
    return value;
}

static void exl_activate(Module *m,const ExlJob *j) {
    uint8_t *state=j->state,*module=state-j->rw;
    size_t bytes=j->bytes;
    if(j->extended) {
        exl_lo[j->entry.slot]=(uintptr_t)module+j->image;
        exl_hi[j->entry.slot]=(uintptr_t)state+bytes;
    }

    for(size_t i=0;i<bytes;i+=8) {
        uintptr_t v;
        memcpy(&v,state+i,8);
        v=exl_rebase(m,j,v);
        memcpy(state+i,&v,8);
    }
    for(unsigned k=0;k<j->nlinks;k++) {
        ExlBinding b=j->links[k];
        if(b.owner>=EXL_LITERAL) continue;
        const uint8_t *old=j->job+32+b.shadow,*src=module+b.shadow;
        for(unsigned n=0;n<b.size;n++)
            if(src[n]!=old[n]) j->targets[k][n]=src[n];
    }
    unsigned edits=0;
    for(unsigned k=0;k<j->records.count;k++) edits+=j->records.hooks[k].fp>=EXL_WRITE;
    if(edits) fprintf(stderr,"[plugin-init] subsdk%u applied %u module word edits\n",j->entry.slot,edits);
    fprintf(stderr,"[plugin-init] subsdk%u verified %u %s and %zu state bytes before boot\n",
            j->entry.slot,j->records.count-edits,j->direct?"main writes":"inline hooks",bytes);
}

// Apply changed bytes only, leaving untouched bytes of relocated words intact.
static void exl_apply_data(Module *m) {
    for(unsigned i=0;i<exl_count;i++) {
        ExlJob *j=exl_jobs+i;
        if(!j->active) continue;
        exl_activate(m,j);
        for(unsigned k=0;k<j->records.count;k++) {
            ExlRecord r=j->records.hooks[k];
            if(r.fp==EXL_DELTA) {
                ExlJob *owner=exl_owner(r.site>>24);
                unsigned off=r.site&0xffffff;
                need(owner && off>=owner->rw && off-owner->rw<=owner->bytes-8,"peer state offset");
                uintptr_t value=exl_rebase(m,owner,((uintptr_t)r.call<<32)|r.callback);
                memcpy(owner->state+(off-owner->rw),&value,8);
                continue;
            }
            if(r.fp==EXL_WRITE) {
                uint8_t *dst=exl_regions[r.call&255].base+r.site;
                for(unsigned b=0;b<4;b++) if(r.call&(256u<<b))
                    dst[b]=(uint8_t)(r.callback>>(8*b));
                continue;
            }
            if(!j->direct) continue;
            if(r.fp==5) {
                need(!(r.site&7) && k+1<j->records.count,"incomplete pointer");
                ExlRecord high=j->records.hooks[++k];
                need(high.fp==6 && high.site==r.site+4,"pointer pair");
                uintptr_t ptr=r.callback|((uintptr_t)high.callback<<32);
                if(ptr-EXL_MAIN<EXL_SIZE) ptr=(uintptr_t)m->base+(ptr-EXL_MAIN);
                else {
                    need(ptr-EXL_MODULE<j->rw+j->bytes,"pointer target");
                    ptr=exl_local(j,ptr-EXL_MODULE);
                }
                memcpy(m->base+r.site,&ptr,8);
                continue;
            }
            need(r.fp!=6,"orphan pointer");
            if(r.fp!=4) continue;
            for(unsigned b=0;b<4;b++)
                if(((r.callback^r.call)>>(8*b))&255)
                    m->base[r.site+b]=(uint8_t)(r.callback>>(8*b));
        }
    }
}

static inline int exl_owns_instruction(unsigned site) {
    for(unsigned i=0;i<exl_count;i++) {
        const ExlJob *j=exl_jobs+i;
        if(!j->active) continue;
        for(unsigned k=0;k<j->records.count;k++) {
            ExlRecord r=j->records.hooks[k];
            if(r.fp<=3 && r.site==site) return 1;
        }
    }
    return 0;
}

static void exl_start(Module *m) {
    if(exl_counters && exl_tracked)
        need(!mprotect(exl_counters,page_up(4*exl_tracked),PROT_READ|PROT_WRITE),"trace permissions");
    (void)m;
    exl_live_write=exl_runtime_write;
    for(unsigned i=0;i<exl_count;i++) {
        ExlJob *j=exl_jobs+i;
        if(!j->active) continue;
        need(!mprotect(j->state,page_up(j->bytes),PROT_READ|PROT_WRITE),"plugin data permissions");
        if(!j->extended) continue;
        ExlFooter *footer=(ExlFooter *)(j->state-j->rw+j->image-16);
        unsigned remaining=EXL_BIG_HEAP/sizeof(ExlTls);
        for(ExlTls *t=(ExlTls *)footer->tls;t;t=t->next) {
            need(remaining-- && (uintptr_t)t>=exl_lo[j->entry.slot] &&
                 (uintptr_t)t<=exl_hi[j->entry.slot]-sizeof *t,"TLS ledger");
            if(t->live) need(!exl_new_key(t->id,t->destructor,t->value),"TLS slot");
        }
    }
}
