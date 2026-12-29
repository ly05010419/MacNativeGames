/* Read-only game RomFS, backed by the player's fully IVFC-verified image. */
#include "runtime.h"
#include "handle_close.h"   /* the closes of RomFS files (PR #2564) */
#include "image_steady.h"   /* a file that changes while it is hashed */
#include "start_notice.h"   /* overlay_file_check; a mods folder that does not match its manifest, told to the player */
#include "totk_ui_lang.h"
#include "game_data.h"
#include "game_version.h"
#include "fs_host.h"
#include "romfs_path.h"
#include "romfs_mounts.h"
#include "romfs_heap.h"
#include "manifest_read.h"
#ifdef GAME_BOTW2
#include "bw2_overlay_guard.h"
#endif
#include <CommonCrypto/CommonDigest.h>
#include <TargetConditionals.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <stdatomic.h>
#include "feedback_settings.h"

/* Explicit launch-only opt-in, separate from the player's other mods. Legacy texture-pack.txt is intentionally ignored. */
static int runtime_texture_pack_choice(void) {
#if TARGET_OS_IPHONE || defined(GAME_BOTW) || (defined(GAME_NS2) && !defined(GAME_TOTK2))
 return 0;
#else
 const char *e=getenv("TOTK_TEXTURE_PACK");return e&&!strcmp(e,"1");
#endif
}
static int runtime_texture_pack_path(char *out,size_t size) {
 const char *e=getenv("TOTK_TEXTURE_PACK_DIR");
 if(e){if(!*e||strlen(e)>=size)return 0;strcpy(out,e);return 1;}
 if(!runtime_setting_word("texture-pack-path.txt",out,size))return 0;
 const char *start;size_t n=feedback_word(out,&start);if(!n||n>=size-1)return 0;
 memmove(out,start,n);out[n]=0;return out[0]=='/';
}
static pthread_once_t texture_pack_once=PTHREAD_ONCE_INIT;
static int texture_pack_on;
static char texture_pack_dir[4096];
static void texture_pack_init(void) {
 texture_pack_on=runtime_texture_pack_choice();
 if(texture_pack_on&&!runtime_texture_pack_path(texture_pack_dir,sizeof texture_pack_dir)){start_notice_pack("texture-pack-path.txt");runtime_fail("texture pack enabled but no installed pack path (texture-pack-path.txt)");}
}
int runtime_texture_pack_active(void) {pthread_once(&texture_pack_once,texture_pack_init);return texture_pack_on;}
#define NOT_FOUND 0x202u
#define UNSUPPORTED 0x6402u
#define INVALID 0xe402u
#define NH 65536
/* The image's size and SHA-256 and the index's SHA-256 from the player's verified extraction: romfs-config.txt in the game
   data folder (game_data.h, scripts/prepare_romfs_backend.py), read when the RomFS is opened. */
static uint64_t romfs_image_size;static const char *romfs_image_sha256,*romfs_index_sha256;
#define ROMFS_IMAGE_SIZE romfs_image_size
#define ROMFS_IMAGE_SHA256 romfs_image_sha256
#define ROMFS_INDEX_SHA256 romfs_index_sha256
static uint8_t *index_bytes;
static size_t index_size;
static uint64_t file_count,strings_offset;
static int image_fd=-1;
/* Split image: romfs.bin.000, .001, ... of equal size (the last one shorter), read in place. The phone gets the 17 GB
   image this way: devicectl drops the connection on a single file of that size, and joining the parts on the device
   would need the space twice. image_fd is then the first part; src_pread routes image offsets to their part. */
#define MAX_CHUNKS 64
static int chunk_fds[MAX_CHUNKS];
static unsigned nchunks;
static uint64_t chunk_size;
static ssize_t src_pread(int fd,void *buf,size_t n,off_t off) {
 if(!nchunks||fd!=image_fd)return pread(fd,buf,n,off);
 uint64_t c=(uint64_t)off/chunk_size,o=(uint64_t)off%chunk_size;if(c>=nchunks)return 0;
 if(n>chunk_size-o)n=(size_t)(chunk_size-o);
 return pread(chunk_fds[c],buf,n,(off_t)o);
}
static const uint8_t *image_map;
/* The names the game mounted the RomFS under (nn::fs::MountRom, romfs_mounts.h): Horizon mounts the same RomFS under each. */
static RomfsMounts rom_mounts;
static pthread_rwlock_t rom_mounts_lock=PTHREAD_RWLOCK_INITIALIZER;
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static _Atomic uint64_t read_calls,read_bytes,read_ns,read_prepare_ns,read_report_ns;
static uint64_t handles[NH]; /* file index + 1; 0 is free */
static uint64_t handle_last[NH],handle_closer[NH]; /* a free slot: the file index + 1 it last held and the thread that closed it (handle_close.h) */
/* Overlays: files listed in a directory's manifest.tsv are served in place of the originals. Each line names a RomFS
   path, the overlay's size and SHA-256 and the original's SHA-256; a missing path, a size or hash mismatch or a changed
   original stops the start. The directories, in this order: the build's patches (scripts/make_romfs_patches.py;
   TOTK_ROMFS_PATCHES, default extracted/<version>/romfs-patches, 0 = none), the true-2K HeapDef overlay
   (scripts/make_output_res_overlay.py) and the player's mods (TOTK_ROMFS_MODS, which the launcher sets to
   <data>/mods/<version>; no manifest there = none). Each file can be replaced once, except that a mod file merged with the
   build's edit takes the place of the build's overlay, and a mod's file that of the texture pack's (overlay_load; the
   resource size table: overlay_pack_table). An overlay file is opened when the
   game opens it, so a mod can replace thousands of files (a dub's voice streams) without holding a descriptor each; the
   file's identity (device, inode, size, modification time) is kept from the start check, and an open that finds another
   file there stops the game instead of serving bytes nobody checked. scripts/make_mod_manifest.py writes a mod's manifest.
   A line whose original SHA-256 is "-" adds a file the RomFS lacks (issue #48: The Second Quest adds 874): it is numbered
   after the RomFS's own files (file_count + k, k in path order, added[]), opens and reads like a replacement, and its
   folders exist for runtime_romfs_entry_type. The RomFS has no directory listing here, so nothing else needs to know. */
typedef struct { uint64_t index,size; char *path; dev_t dev; ino_t ino; struct timespec mtime; char *name; char sha[65]; } Overlay;
static Overlay *overlays; /* sorted by RomFS index after overlay_init */
static size_t noverlay,overlay_cap;
static size_t pack_files;  /* the texture pack's overlays, loaded first: overlays[0 .. pack_files) until they are sorted */
#define ADDED UINT64_MAX   /* an added file's index until overlay_init numbers it */
static char **added;       /* RomFS paths of the added files, sorted; added[k] is index file_count + k */
static size_t nadded;
static uint32_t handle_ovl[NH]; /* overlay slot + 1 of an open handle, 0 = original */
static int handle_fd[NH];       /* the handle's open overlay file, when handle_ovl is set */
typedef struct { uint64_t offset,size;uint32_t name,len; } Entry;
_Static_assert(sizeof(Entry)==24,"index entry layout");
static Entry entry(uint64_t i) {Entry e;memcpy(&e,index_bytes+24+i*24,24);return e;}
static const char *entry_name(Entry e) {return (char *)index_bytes+strings_offset+e.name;}
static void need(int c,const char *m) {if(!c)runtime_fail(m);}
static void sha_fd(int fd,const char *expected,uint64_t total,const char *stage) {
 CC_SHA256_CTX c;CC_SHA256_Init(&c);uint8_t *buffer=malloc(8<<20);need(buffer!=NULL,"hash buffer");
 for(off_t off=0;;){ssize_t n=src_pread(fd,buffer,8<<20,off);need(n>=0,"read hash input");if(!n)break;CC_SHA256_Update(&c,buffer,(CC_LONG)n);off+=n;
  if(stage&&((uint64_t)off%(256u<<20)<(8u<<20)||!n))runtime_boot_progress(stage,(uint64_t)off,total);}
 uint8_t d[32];char hex[65];CC_SHA256_Final(d,&c);free(buffer);for(unsigned i=0;i<32;i++)snprintf(hex+i*2,3,"%02x",d[i]);need(!strcmp(hex,expected),"RomFS integrity mismatch");
}
/* A successful full hash may be reused only while the same regular file has
   unchanged filesystem identity and modification metadata. This is a startup
   shortcut, not a fresh integrity proof; TOTK_ROMFS_VERIFY=full forces one. */
typedef struct {
 char magic[16], sha256[65];
 uint64_t dev,ino,size;
 int64_t mtime_sec,mtime_nsec,ctime_sec,ctime_nsec,birth_sec,birth_nsec;
} RomfsProof;
static RomfsProof proof_for(const struct stat *s) {
 RomfsProof p={0};memcpy(p.magic,"TOTKRFS-PROOF-1",16);memcpy(p.sha256,ROMFS_IMAGE_SHA256,65);
 p.dev=(uint64_t)s->st_dev;p.ino=(uint64_t)s->st_ino;p.size=(uint64_t)s->st_size;
 p.mtime_sec=s->st_mtimespec.tv_sec;p.mtime_nsec=s->st_mtimespec.tv_nsec;
 p.ctime_sec=s->st_ctimespec.tv_sec;p.ctime_nsec=s->st_ctimespec.tv_nsec;
 p.birth_sec=s->st_birthtimespec.tv_sec;p.birth_nsec=s->st_birthtimespec.tv_nsec;
 return p;
}
static int proof_equal(const RomfsProof *a,const RomfsProof *b) {
 return !memcmp(a->magic,b->magic,sizeof a->magic)&&!memcmp(a->sha256,b->sha256,sizeof a->sha256)
  &&a->size==b->size
#if TARGET_OS_IPHONE
  /* iOS rewrites ctime and birthtime when a sealed app bundle is read for the first time, so a fresh
     install never matched its own before/after stat ("FAIL: RomFS changed during verification").
     The record exists to identify the bytes, and the SHA256 pass above already proved them. */
  ;
#else
  &&a->dev==b->dev&&a->ino==b->ino
  &&a->mtime_sec==b->mtime_sec&&a->mtime_nsec==b->mtime_nsec
  &&a->ctime_sec==b->ctime_sec&&a->ctime_nsec==b->ctime_nsec
  &&a->birth_sec==b->birth_sec&&a->birth_nsec==b->birth_nsec;
#endif
}
/* Split image: one record per part, all of which must be unchanged for the earlier full hash to be reused. */
static void chunk_proofs(RomfsProof *out) {
 /* ctime is left out: reinstalling the iOS app touches the data container's file metadata (ctime) without changing a
    byte, which made every launch hash 17 GB again. A content change still moves mtime (and size). */
 for(unsigned c=0;c<nchunks;c++){struct stat st;need(fstat(chunk_fds[c],&st)==0&&S_ISREG(st.st_mode),"RomFS part stat");out[c]=proof_for(&st);out[c].ctime_sec=out[c].ctime_nsec=0;}
}
static void verify_chunks(const char *dir) {
 RomfsProof want[MAX_CHUNKS],saved[MAX_CHUNKS],after[MAX_CHUNKS];size_t bytes=nchunks*sizeof(RomfsProof);chunk_proofs(want);
 const char *pdir=getenv("TOTK_ROMFS_PROOF_DIR");if(pdir&&*pdir)dir=pdir;   /* iOS: directories devicectl creates belong to root */
 char path[4096],tmp[4096];need(snprintf(path,sizeof(path),"%s/.romfs-verified-parts-v1",dir)<(int)sizeof(path),"RomFS proof path");
 int force=getenv("TOTK_ROMFS_VERIFY")&&!strcmp(getenv("TOTK_ROMFS_VERIFY"),"full");
 int proof_fd=open(path,O_RDONLY|O_NOFOLLOW);
 if(proof_fd>=0){struct stat ps;int ok=fstat(proof_fd,&ps)==0&&S_ISREG(ps.st_mode)&&(size_t)ps.st_size==bytes&&read(proof_fd,saved,bytes)==(ssize_t)bytes;close(proof_fd);
  if(ok&&!force&&!memcmp(saved,want,bytes)){fprintf(stderr,"[totk] RomFS parts unchanged; reused full SHA256 verification record (%u parts)\n",nchunks);runtime_boot_progress(TOTK_UI("游戏资源校验记录有效","Game data verification record is valid"),ROMFS_IMAGE_SIZE,ROMFS_IMAGE_SIZE);return;}}
 fprintf(stderr,"[totk] verifying local RomFS SHA256 over %u parts (%llu bytes)%s\n",nchunks,(unsigned long long)ROMFS_IMAGE_SIZE,force?" [forced]":"");
 runtime_boot_progress(TOTK_UI("校验游戏资源","Verifying game data"),0,ROMFS_IMAGE_SIZE);sha_fd(image_fd,ROMFS_IMAGE_SHA256,ROMFS_IMAGE_SIZE,TOTK_UI("校验游戏资源","Verifying game data"));
 chunk_proofs(after);need(!memcmp(after,want,bytes),"RomFS changed during verification");
 if(snprintf(tmp,sizeof(tmp),"%s/.romfs-verified-parts-v1.%ld.tmp",dir,(long)getpid())>=(int)sizeof(tmp))return;
 int out=open(tmp,O_WRONLY|O_CREAT|O_EXCL,0600);
 if(out>=0){ssize_t n=write(out,want,bytes);int ok=n==(ssize_t)bytes&&fsync(out)==0;close(out);if(ok){if(rename(tmp,path)!=0)unlink(tmp);}else unlink(tmp);}
}
static void open_chunks(const char *dir) {
 uint64_t total=0;
 for(;nchunks<MAX_CHUNKS;nchunks++){char path[4096];need(snprintf(path,sizeof(path),"%s/romfs.bin.%03u",dir,nchunks)<(int)sizeof(path),"RomFS part path");
  int fd=open(path,O_RDONLY);if(fd<0)break;struct stat st;need(fstat(fd,&st)==0&&st.st_size>0,"RomFS part stat");
  if(!nchunks)chunk_size=(uint64_t)st.st_size;else need(chunk_fds[nchunks-1]>=0&&total==(uint64_t)nchunks*chunk_size,"RomFS parts must have equal sizes except the last");
  chunk_fds[nchunks]=fd;total+=(uint64_t)st.st_size;}
 need(nchunks>0,"RomFS image missing (romfs.bin or romfs.bin.000...)");
 need(total==ROMFS_IMAGE_SIZE,"RomFS parts do not add up to the image size");
 image_fd=chunk_fds[0];
 fprintf(stderr,"[totk] RomFS image in %u parts of %llu bytes\n",nchunks,(unsigned long long)chunk_size);
}
static void verify_image(int fd,const char *dir) {
 if(nchunks){verify_chunks(dir);return;}
 const char *pdir=getenv("TOTK_ROMFS_PROOF_DIR");if(pdir&&*pdir)dir=pdir;
 struct stat before,after;need(fstat(fd,&before)==0&&S_ISREG(before.st_mode),"RomFS image stat");
 RomfsProof want=proof_for(&before),saved;
 char path[4096],tmp[4096];need(snprintf(path,sizeof(path),"%s/.romfs-verified-v1",dir)<(int)sizeof(path),"RomFS proof path");
 int force=getenv("TOTK_ROMFS_VERIFY")&&!strcmp(getenv("TOTK_ROMFS_VERIFY"),"full");
 int proof_fd=open(path,O_RDONLY|O_NOFOLLOW);
 if(proof_fd>=0){struct stat ps;int ok=fstat(proof_fd,&ps)==0&&S_ISREG(ps.st_mode)&&ps.st_size==sizeof(saved)&&read(proof_fd,&saved,sizeof(saved))==sizeof(saved);close(proof_fd);
  if(ok&&!force&&proof_equal(&saved,&want)){fprintf(stderr,"[totk] RomFS unchanged; reused full SHA256 verification record (%llu bytes)\n",(unsigned long long)want.size);runtime_boot_progress(TOTK_UI("游戏资源校验记录有效","Game data verification record is valid"),want.size,want.size);return;}}
 fprintf(stderr,"[totk] verifying local RomFS SHA256 (%llu bytes)%s\n",(unsigned long long)want.size,force?" [forced]":"");
 for(int pass=1,steady=0;!steady;pass++){
  runtime_boot_progress(TOTK_UI("校验游戏资源","Verifying game data"),0,want.size);sha_fd(fd,ROMFS_IMAGE_SHA256,want.size,TOTK_UI("校验游戏资源","Verifying game data"));
  need(fstat(fd,&after)==0,"RomFS image stat after hash");
  steady=image_steady("RomFS",&before,&after,pass);need(steady>=0,"RomFS changed during verification");
  before=after;want=proof_for(&after);}
 if(snprintf(tmp,sizeof(tmp),"%s/.romfs-verified-v1.%ld.tmp",dir,(long)getpid())>=(int)sizeof(tmp))return;
 int out=open(tmp,O_WRONLY|O_CREAT|O_EXCL,0600);
 if(out>=0){ssize_t n=write(out,&want,sizeof(want));int ok=n==sizeof(want)&&fsync(out)==0;close(out);
  if(ok){if(rename(tmp,path)!=0)unlink(tmp);}else unlink(tmp);}
}
static void sha_range(int fd,uint64_t offset,uint64_t size,const char *expected,const char *what) {
 size_t cap=size<(8u<<20)?(size_t)size:(8u<<20);CC_SHA256_CTX c;CC_SHA256_Init(&c);uint8_t *buffer=malloc(cap?cap:1);need(buffer!=NULL,"hash buffer");
 for(uint64_t done=0;done<size;){size_t chunk=size-done>cap?cap:(size_t)(size-done);ssize_t n=src_pread(fd,buffer,chunk,(off_t)(offset+done));need(n>0,"read hash input");CC_SHA256_Update(&c,buffer,(CC_LONG)n);done+=(uint64_t)n;}
 uint8_t d[32];char hex[65];CC_SHA256_Final(d,&c);free(buffer);for(unsigned i=0;i<32;i++)snprintf(hex+i*2,3,"%02x",d[i]);
 if(strcmp(hex,expected)){fprintf(stderr,"[totk] RomFS overlay: %s SHA-256 %s, manifest says %s\n",what,hex,expected);overlay_content_fail(what);}
}
static uint64_t lower(const char *name);
static int path_ok(const char *p);
/* With mods set (the player's mods), a line whose original SHA-256 is that of an overlay loaded before it for the same path
   (the build's romfs-patches) replaces that overlay: scripts/make_mod_manifest.py wrote it by applying the build's edit to the
   mod's own file (issue #73: translations replace the UI archive the build patches for the quick-menu capture). Its
   original is then the build's checked file, so the RomFS original is not read again. A mod's file also replaces the
   texture pack's: the pack is the picture's ground, the mod the player's choice for that one. Any other collision stops the
   start. */
#if !TARGET_OS_IPHONE && (!defined(GAME_NS2) || defined(GAME_TOTK2))
/* Tears of the Kingdom (1.4.3 and its NS2 Edition) and Breath of the Wild on the Mac (PR #2341; Tears of the Kingdom too since 2026-11-22, user's call):
   a verification record for the player's mods (TOTK_ROMFS_MODS), as the RomFS image has one. Breath of the Wild's HD
   texture pack is 3,657 files: its full check hashes 24.5 GB (the pack and the RomFS originals it replaces) and took 61 s
   at every start on the M2 Air (2026-11-20). iOS and the other Switch 2 games keep the full check. The record is a SHA-256 over the manifest's bytes, the RomFS image's
   identity (the originals are slices of it) and each listed file's identity (device, inode, size, mtime, birth time; ctime
   left out as in chunk_proofs). It lives in TOTK_ROMFS_PROOF_DIR (the player's data folder), never in the mods folder, and
   holds one set: another pack or a changed file hashes again. Like the RomFS record it is a startup shortcut for unchanged
   files, not a fresh integrity proof; TOTK_ROMFS_VERIFY=full hashes again. The key also covers the overlays loaded before
   the mods (pre: their RomFS index and SHA-256): a mod line whose original is a build overlay's edit is trusted only while
   that overlay is the same. */
static void mods_pre(size_t first,uint8_t out[32]) {
 CC_SHA256_CTX c;CC_SHA256_Init(&c);
 for(size_t k=0;k<first;k++){CC_SHA256_Update(&c,&overlays[k].index,sizeof overlays[k].index);CC_SHA256_Update(&c,overlays[k].sha,64);}
 CC_SHA256_Final(out,&c);
}
static int mods_key(const char *dir,const uint8_t pre[32],uint8_t out[32]) {
 char p[4096];if(snprintf(p,sizeof p,"%s/manifest.tsv",dir)>=(int)sizeof p)return 0;FILE *m=fopen(p,"r");if(!m)return 0;
 CC_SHA256_CTX c;CC_SHA256_Init(&c);CC_SHA256_Update(&c,"TOTK-MODS-PROOF-2",17);CC_SHA256_Update(&c,pre,32);
 struct stat is;if(fstat(image_fd,&is)){fclose(m);return 0;}RomfsProof ip=proof_for(&is);ip.ctime_sec=ip.ctime_nsec=0;CC_SHA256_Update(&c,&ip,sizeof ip);
 if(nchunks){RomfsProof cp[MAX_CHUNKS];chunk_proofs(cp);CC_SHA256_Update(&c,cp,(CC_LONG)(nchunks*sizeof *cp));}
 char line[8192];
 while(fgets(line,sizeof line,m)){
  CC_SHA256_Update(&c,line,(CC_LONG)strlen(line));if(line[0]=='#'||line[0]=='\n')continue;
  char *t=strchr(line,'\t');if(!t)continue;*t=0;char f[8200];struct stat st;
  if(snprintf(f,sizeof f,"%s/%s",dir,line)>=(int)sizeof f||stat(f,&st)||!S_ISREG(st.st_mode)){fclose(m);return 0;}
  RomfsProof fp=proof_for(&st);fp.ctime_sec=fp.ctime_nsec=0;CC_SHA256_Update(&c,&fp,sizeof fp);
 }
 fclose(m);CC_SHA256_Final(out,&c);return 1;
}
static int mods_proof_path(char *out,size_t n) {
 const char *d=getenv("TOTK_ROMFS_PROOF_DIR");return d&&*d&&snprintf(out,n,"%s/.mods-verified-v1",d)<(int)n;
}
static int mods_proof_matches(const uint8_t key[32]) {
 char p[4096];uint8_t saved[32];if(!mods_proof_path(p,sizeof p))return 0;
 const char *v=getenv("TOTK_ROMFS_VERIFY");if(v&&!strcmp(v,"full"))return 0;
 int fd=open(p,O_RDONLY|O_NOFOLLOW|O_CLOEXEC);if(fd<0)return 0;struct stat st;
 int ok=fstat(fd,&st)==0&&S_ISREG(st.st_mode)&&st.st_size==32&&read(fd,saved,32)==32;close(fd);
 return ok&&!memcmp(saved,key,32);
}
static void mods_proof_write(const uint8_t key[32]) {
 char p[4096],tmp[4200];if(!mods_proof_path(p,sizeof p)||snprintf(tmp,sizeof tmp,"%s.%ld.tmp",p,(long)getpid())>=(int)sizeof tmp)return;
 int out=open(tmp,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);if(out<0)return;
 int ok=write(out,key,32)==32&&fsync(out)==0;close(out);if(!ok||rename(tmp,p)!=0)unlink(tmp);
}
#endif
static void overlay_load(const char *dir,int required,int mods) {
 char path[4096];need(snprintf(path,sizeof(path),"%s/manifest.tsv",dir)<(int)sizeof(path),"RomFS overlay path");errno=0;FILE *m=fopen(path,"r");
 if(!m&&required){fprintf(stderr,"[totk] RomFS overlay: %s missing; build it with scripts/make_output_res_overlay.py <w>x<h>\n",path);runtime_fail("true-2K HeapDef overlay missing (make romfs-patches-out OUTPUT_RES=<w>x<h>)");}
 if(!m){
  if(errno!=ENOENT){fprintf(stderr,"[totk] RomFS overlay: cannot open %s (%s)\n",path,strerror(errno));runtime_fail("RomFS overlay manifest cannot be opened");}
  fprintf(stderr,"[totk] RomFS overlay: none (%s)\n",path);return;}
 char line[8192];size_t first=noverlay,replaced=0,packs=0;uint64_t hashed=0,t0=runtime_now_ns();
#if !TARGET_OS_IPHONE && (!defined(GAME_NS2) || defined(GAME_TOTK2))
 /* only the player's mods folder: the button icons (TOTK_ROMFS_BUTTON_ICONS) are also loaded as a mod, and a second record
    for them would overwrite this one at every start; they are small and hash in milliseconds */
 const char *mv=getenv("TOTK_ROMFS_MODS");
 uint8_t pre[32],mkey[32];mods_pre(first,pre);int mkeyok=mods&&mv&&!strcmp(dir,mv)&&mods_key(dir,pre,mkey),trusted=mkeyok&&mods_proof_matches(mkey);
#else
 const int trusted=0;
#endif
 ManifestReader mr;manifest_reader_init(&mr,m);
 for(;;){
  ManifestLineStatus st_line=manifest_reader_next(&mr,line,sizeof line);
  if(st_line==MANIFEST_LINE_EOF)break;
  if(st_line==MANIFEST_LINE_ERR_IO){fclose(m);runtime_fail("RomFS overlay manifest read error");}
  if(st_line==MANIFEST_LINE_ERR_NUL){fclose(m);runtime_fail("RomFS overlay manifest line contains NUL byte");}
  if(st_line==MANIFEST_LINE_ERR_LONG){fclose(m);runtime_fail("RomFS overlay manifest line too long");}
  if(!line[0]||line[0]=='#')continue;
  const char *name=NULL,*sha=NULL,*orig=NULL;uint64_t size=0;
  if(!manifest_parse_line(line,&name,&size,&sha,&orig)){fclose(m);runtime_fail("RomFS overlay manifest line");}
  if(!path_ok(name)){fclose(m);runtime_fail("RomFS overlay path");}
#ifdef GAME_BOTW2
  if(mods&&bw2_overlay_path_blocked(name)){fprintf(stderr,"[totk] RomFS overlay: skipping protected NS2 file %s\n",name);continue;}
#endif
  uint64_t i=lower(name);int known=i<file_count&&!strcmp(entry_name(entry(i)),name),add=!strcmp(orig,"-");
  if(!known&&!add){fprintf(stderr,"[totk] RomFS overlay: %s/manifest.tsv names %s, which the RomFS lacks; a new file has \"-\" as its original's SHA-256\n",dir,name);runtime_fail("RomFS overlay names a file the RomFS lacks");}
  if(known&&add){fprintf(stderr,"[totk] RomFS overlay: %s/manifest.tsv adds %s, which the RomFS already has; give its original's SHA-256\n",dir,name);runtime_fail("RomFS overlay adds a file the RomFS already has");}
  size_t over=SIZE_MAX;if(mods&&known)for(size_t k=0;k<first;k++)if(overlays[k].index==i&&(k<pack_files||!strcmp(overlays[k].sha,orig))){over=k;break;}
  int build=over!=SIZE_MAX&&over>=pack_files;   /* its original is the build's file */
  Entry e={0};if(known){e=entry(i);if(!build&&!trusted)sha_range(image_fd,e.offset,e.size,orig,"original");}else i=ADDED;
  char file[8200];need(snprintf(file,sizeof(file),"%s/%s",dir,name)<(int)sizeof(file),"RomFS overlay file path");struct stat st;int fd=overlay_file_check(file,size,&st);
  if(!trusted)sha_range(fd,0,size,sha,name);
#ifdef GAME_BOTW2
  if(mods){
   char why[256]="";
   if(bw2_overlay_fd_blocked(name,fd,size,known?image_fd:-1,known?e.offset:0,known?e.size:0,src_pread,why,sizeof why)){
    close(fd);fprintf(stderr,"[totk] RomFS overlay: skipping protected NS2 archive %s (%s)\n",name,why);continue;
   }
  }
#endif
  close(fd);
  if(!trusted)hashed+=(build?0:e.size)+size;
  if(noverlay==overlay_cap){overlay_cap=overlay_cap?overlay_cap*2:16;overlays=realloc(overlays,overlay_cap*sizeof(*overlays));need(overlays!=NULL,"RomFS overlay table");}
  char *copy=strdup(file),*rel=strdup(name);need(copy&&rel,"RomFS overlay path copy");Overlay o={i,size,copy,st.st_dev,st.st_ino,st.st_mtimespec,rel,{0}};memcpy(o.sha,sha,65);
  if(over!=SIZE_MAX){
   if(build)fprintf(stderr,"[totk] RomFS overlay: %s (%llu bytes) replaces the build's overlay %s (the mod holds its edit)\n",name,(unsigned long long)size,overlays[over].path);
   else packs++;
   free(overlays[over].path);free(overlays[over].name);overlays[over]=o;replaced++;continue;}
  overlays[noverlay++]=o;
  if(noverlay-first<=16)fprintf(stderr,"[totk] RomFS overlay: %s (%llu bytes) %s\n",name,(unsigned long long)size,add?"is added":"replaces the original");
 }
 fclose(m);
 if(packs)fprintf(stderr,"[totk] RomFS overlay: %zu files from %s replace the texture pack's\n",packs,dir);
 if(noverlay-first>16)fprintf(stderr,"[totk] RomFS overlay: %zu files from %s (%zu more not listed)\n",noverlay-first+replaced,dir,noverlay-first-16);
#if !TARGET_OS_IPHONE && (!defined(GAME_NS2) || defined(GAME_TOTK2))
 if(trusted&&(noverlay>first||replaced)){fprintf(stderr,"[totk] RomFS overlay: %s checked, %zu files, unchanged since their full SHA-256 check: record reused in %.2f s (TOTK_ROMFS_VERIFY=full hashes again)\n",dir,noverlay-first+replaced,(runtime_now_ns()-t0)/1e9);return;}
 if(mkeyok&&(noverlay>first||replaced)){uint8_t again[32];if(mods_key(dir,pre,again)&&!memcmp(again,mkey,32))mods_proof_write(mkey);}   /* only when nothing moved during the hash */
#endif
 if(noverlay>first||replaced)fprintf(stderr,"[totk] RomFS overlay: %s checked, %zu files, %.1f MB hashed in %.2f s\n",dir,noverlay-first+replaced,hashed/1048576.0,(runtime_now_ns()-t0)/1e9);
}
static int overlay_order(const void *a,const void *b) {uint64_t x=((const Overlay *)a)->index,y=((const Overlay *)b)->index;return (x>y)-(x<y);}
static int added_order(const void *a,const void *b) {const Overlay *x=*(Overlay *const *)a,*y=*(Overlay *const *)b;return strcmp(x->name,y->name);}
/* Number the added files in path order after the RomFS's own (file_count + k); two overlays adding one path stop the start. */
static void added_init(void) {
 Overlay **list=NULL;for(size_t k=0;k<noverlay;k++)if(overlays[k].index==ADDED){list=realloc(list,(nadded+1)*sizeof(*list));need(list!=NULL,"RomFS added files");list[nadded++]=&overlays[k];}
 if(!nadded)return;
 qsort(list,nadded,sizeof(*list),added_order);added=malloc(nadded*sizeof(*added));need(added!=NULL,"RomFS added files");
 for(size_t k=0;k<nadded;k++){
  if(k&&!strcmp(list[k]->name,list[k-1]->name)){fprintf(stderr,"[totk] RomFS overlay: %s and %s both add %s\n",list[k-1]->path,list[k]->path,list[k]->name);runtime_fail("RomFS overlay: two overlays add the same file (see the log; remove it from one of the manifests)");}
  list[k]->index=file_count+k;added[k]=list[k]->name;}
 free(list);fprintf(stderr,"[totk] RomFS overlay: %zu files added to the RomFS\n",nadded);
}
/* The index of RomFS path p (an added file: file_count + k), or UINT64_MAX. */
static uint64_t file_index(const char *p) {
 uint64_t i=lower(p);if(i<file_count&&!strcmp(p,entry_name(entry(i))))return i;
 size_t lo=0,hi=nadded;while(lo<hi){size_t m=lo+(hi-lo)/2;if(strcmp(added[m],p)<0)lo=m+1;else hi=m;}
 return lo<nadded&&!strcmp(added[lo],p)?file_count+lo:UINT64_MAX;
}
/* 1 when a RomFS file or an added one lies under folder (path ending in '/'). */
static int folder_exists(const char *folder) {
 size_t n=strlen(folder);uint64_t i=lower(folder);if(i<file_count&&!strncmp(entry_name(entry(i)),folder,n))return 1;
 size_t lo=0,hi=nadded;while(lo<hi){size_t m=lo+(hi-lo)/2;if(strcmp(added[m],folder)<0)lo=m+1;else hi=m;}
 return lo<nadded&&!strncmp(added[lo],folder,n);
}
/* The overlay slot + 1 that replaces RomFS file i, or 0. */
static uint32_t overlay_slot(uint64_t i) {size_t lo=0,hi=noverlay;while(lo<hi){size_t m=lo+(hi-lo)/2;if(overlays[m].index<i)lo=m+1;else hi=m;}return lo<noverlay&&overlays[lo].index==i?(uint32_t)(lo+1):0;}
/* The pack's resource size table among its overlays (its textures' sizes), or SIZE_MAX. */
#ifdef GAME_TOTK2
static const char tk2_pack_restbl[]="System/Resource/ResourceSizeTable.Product.143.Nin_Ounce_NVN2.rsizetable.zs";
static const char tk2_pack_heapdef[]="System/HeapSize/Product.Nin_Ounce_NVN2.HeapDef.byml.zs";
static int manifest_has_entry(const char *dir,const char *want) {
 char path[4400],line[8192];if(snprintf(path,sizeof path,"%s/manifest.tsv",dir)>=(int)sizeof path)return 0;
 FILE *m=fopen(path,"r");if(!m)return 0;int found=0;size_t len=strlen(want);
 while(fgets(line,sizeof line,m)){if(line[0]=='#'||line[0]=='\n')continue;if(!strncmp(line,want,len)&&line[len]=='\t'){found=1;break;}}
 fclose(m);return found;
}
static int overlay_range_has(size_t lo,size_t hi,const char *want) {
 for(size_t k=lo;k<hi;k++)if(!strcmp(overlays[k].name,want))return 1;
 return 0;
}
#endif
static size_t pack_table(void) {
#ifdef GAME_TOTK2
 for(size_t k=0;k<pack_files;k++)if(!strcmp(overlays[k].name,tk2_pack_restbl))return k;
#else
 for(size_t k=0;k<pack_files;k++)if(!strncmp(overlays[k].name,"System/Resource/ResourceSizeTable.",34))return k;
#endif
 return SIZE_MAX;
}
/* The mods' table has just taken the place of the pack's (pack_sha) at overlays[table]: the one the two were merged into
   (<mods>/.texture-pack, scripts/make_mod_manifest.py; romfs_heap.h) takes the place of both. */
static void overlay_pack_table(const char *mods,size_t table,const char *pack_sha) {
 char d[4200];need(snprintf(d,sizeof d,"%s/.texture-pack",mods)<(int)sizeof d,"RomFS overlay path");
 int why=romfs_pack_merged(d,overlays[table].name,pack_sha,overlays[table].sha);
 if(why){fprintf(stderr,"[totk] RomFS overlay: the texture pack %s and the mods in %s both change the resource size table, and %s; apply the mods again (MNG Launcher's Mods page, or scripts/make_mod_manifest.py <the mods folder> --app <this app>, with the pack's folder in texture-pack-path.txt)\n",texture_pack_dir,mods,why==ROMFS_HEAP_MISSING?"the two are not merged yet":"they changed since the two were merged");
  runtime_fail(why==ROMFS_HEAP_MISSING?"the texture pack's resource size table and the mods' are not merged yet (apply the mods again; see the line above)":"the texture pack's resource size table or the mods' changed since the two were merged (apply the mods again; see the line above)");}
 overlay_load(d,1,1);
 fprintf(stderr,"[totk] RomFS overlay: one resource size table for the texture pack and the mods (%s)\n",d);
}
/* The mods' heap table of one mode (a folder of romfs-patches-out/, or heap-default without an output overlay) takes the
   place of the one in `app`: the app's own folder or the texture pack's, NULL for the game's table. */
static void overlay_mods_heap(const char *mods,const char *heap,const char *mode,const char *app) {
 start_notice_mods(mods);char mine[4300];need(snprintf(mine,sizeof mine,"%s/%s",heap,mode)<(int)sizeof mine,"RomFS overlay path");
 int why=app?romfs_heap_mode(mine,app):ROMFS_HEAP_OK;   /* made from that one, as it is now */
 if(why){fprintf(stderr,"[totk] RomFS overlay: the mods in %s need heap sizes of their own, and their table for %s %s; apply the mods again (MNG Launcher's Mods page, or scripts/make_mod_manifest.py <the mods folder> --app <this app>)\n",mods,mode,why==ROMFS_HEAP_MISSING?"is missing":"was made for another build of this app or another texture pack");
  runtime_fail(why==ROMFS_HEAP_MISSING?"the mods' heap table for this output / scene size is missing (apply the mods again; see the line above)":"the mods' heap table was made for another build of this app or another texture pack (apply the mods again; see the line above)");}
 fprintf(stderr,"[totk] RomFS overlay: the mods' heap table for %s takes the place of %s's (%s)\n",mode,app?app:"the game",mine);
 overlay_load(mine,1,0);
}
/* TOTK_ROMFS_PATCHES (default extracted/<version>/romfs-patches; 0 = none); with a true-2K output bigger than 1920x1080
   also <TOTK_ROMFS_PATCHES_OUT, default extracted/<version>/romfs-patches-out>/<w>x<h> (the HeapDef sizes,
   scripts/make_output_res_overlay.py); then the player's mods in TOTK_ROMFS_MODS (0 = none). When the mods need heap sizes
   of their own, their tables (<mods>/.heap, romfs_heap.h) take the place of the app's: of its output overlay of the
   player's size, or of the game's table when no output overlay applies (#2551). A texture pack comes first and brings its
   own heap tables; with both, the ones the two were merged into (<mods>/.texture-pack/heap) take the place of the pack's.
   The notice on the screen is the pack's while the pack is read, the mods' while the mods are. */
static void overlay_init(void) {
 int texture=runtime_texture_pack_active();
 const char *mods=getenv("TOTK_ROMFS_MODS");char heap[4096];int heapmods=romfs_heap_mods(mods,heap,sizeof heap);
 if(texture&&heapmods)need(snprintf(heap,sizeof heap,"%s/.texture-pack/heap",mods)<(int)sizeof heap,"RomFS overlay path");
 if(texture){start_notice_pack(texture_pack_dir);char m[4200];snprintf(m,sizeof m,"%s/manifest.tsv",texture_pack_dir);need(!access(m,R_OK),"installed texture pack manifest missing (reconnect its disk or disable the pack)");
#ifdef GAME_TOTK2
  if(!manifest_has_entry(texture_pack_dir,tk2_pack_restbl)){fprintf(stderr,"[totk] RomFS overlay: texture pack %s lacks %s (install it with install_texture_pack.py --version tk2)\n",texture_pack_dir,tk2_pack_restbl);
   runtime_fail("texture pack is not installed for Tears of the Kingdom NS2 (missing Ounce resource size table; install with --version tk2)");}
#endif
  overlay_load(texture_pack_dir,1,0);pack_files=noverlay;
#ifdef GAME_TOTK2
  need(overlay_range_has(0,pack_files,tk2_pack_restbl),"texture pack is not installed for Tears of the Kingdom NS2 (missing Ounce resource size table; install with --version tk2)");
  start_notice_off();
  fprintf(stderr,"[totk] texture pack enabled: %s (NS2 memory layout)\n",texture_pack_dir);}
#else
  start_notice_off();
  fprintf(stderr,"[totk] texture pack enabled: %s (8 GB memory layout)\n",texture_pack_dir);}
#endif
 size_t table=pack_table();char pack_sha[65]="";if(table!=SIZE_MAX)memcpy(pack_sha,overlays[table].sha,65);
 const char *dir=getenv("TOTK_ROMFS_PATCHES");if(!dir||strcmp(dir,"0"))overlay_load(dir?dir:"extracted/" TOTK_GAME_DIR "/romfs-patches",0,0);
 /* A scene bigger than 1600x900 (TOTK_RENDER_RES, 1.4.3) grows the same heaps: its overlay is <w>x<h>-scene-<sw>x<sh>. */
 /* Breath of the Wild has no HeapDef: its heaps are patched in the code (game_patches_botw.c patch_output_res;
    its Switch 2 Edition: bw2_canvas.h). Pokopia neither: its GPU buffer heap is sized in its graphics manager's creation
    argument (game_patches_ns2.c runtime_pokopia_memcpy, ns2_resolution.h pokopia_buffer_heap_bytes). */
 char d[4300]="",mode[128]="heap-default";   /* the folder with the heap table of the app or the pack, if one applies */
#if defined(GAME_BOTW) || defined(GAME_BOTW2) || defined(GAME_POKOPIA)
 unsigned w=1920,h=1080,sw,sh;if(0){
#else
 unsigned w=1920,h=1080,sw,sh;if(runtime_output_res_extra_bytes()){
#endif
  runtime_output_res(&w,&h);const char *out=getenv("TOTK_ROMFS_PATCHES_OUT");char scene[64]="",pack_out[4200];
  if(texture){start_notice_pack(texture_pack_dir);snprintf(pack_out,sizeof pack_out,"%s/romfs-patches-out",texture_pack_dir);out=pack_out;}
  if(runtime_render_res(&sw,&sh)&&(double)sw*sh>1600.0*900.0)snprintf(scene,sizeof(scene),"-scene-%ux%u",sw,sh);
  snprintf(mode,sizeof mode,"romfs-patches-out/%ux%u%s",w,h,scene);
  need(snprintf(d,sizeof(d),"%s/%ux%u%s",out?out:"extracted/" TOTK_GAME_DIR "/romfs-patches-out",w,h,scene)<(int)sizeof(d),"RomFS output overlay path");
  /* build_app.py makes the 2560x1440 canvas and, for 1.4.3, the 1920x1080 / 2560x1440 scenes on either canvas; other sizes are one command. */
  char m[4400];snprintf(m,sizeof(m),"%s/manifest.tsv",d);
  if(access(m,R_OK)){fprintf(stderr,"[totk] RomFS overlay %s missing: make it with\n  .venv/bin/python scripts/make_output_res_overlay.py %ux%u%s%s --version " TOTK_GAME_DIR "%s%s\n",d,w,h,*scene?" --scene ":"",*scene?scene+7:"",out?" --output-root ":"",out?out:"");
   runtime_fail("HeapDef overlay for this output / scene size missing (see the line above)");}
 }
 else if(texture){start_notice_pack(texture_pack_dir);snprintf(d,sizeof d,"%s/heap-default",texture_pack_dir);}
#ifdef GAME_TOTK2
 if(texture&&*d&&!manifest_has_entry(d,tk2_pack_heapdef)){start_notice_pack(texture_pack_dir);
  fprintf(stderr,"[totk] RomFS overlay: texture pack heap overlay %s lacks %s (install it with install_texture_pack.py --version tk2)\n",d,tk2_pack_heapdef);
  runtime_fail("texture pack heap overlay is not for Tears of the Kingdom NS2 (missing Ounce HeapDef; install with --version tk2)");}
 size_t heap_first=noverlay;
#endif
 if(heapmods)overlay_mods_heap(mods,heap,mode,*d?d:NULL);
 else if(*d)overlay_load(d,1,0);
#ifdef GAME_TOTK2
 if(texture&&*d)need(overlay_range_has(heap_first,noverlay,tk2_pack_heapdef),"texture pack heap overlay is not for Tears of the Kingdom NS2 (missing Ounce HeapDef; install with --version tk2)");
#endif
 if(mods&&*mods&&strcmp(mods,"0")){start_notice_mods(mods);overlay_load(mods,0,1);}
 if(table!=SIZE_MAX&&strcmp(overlays[table].sha,pack_sha))overlay_pack_table(mods,table,pack_sha);
 added_init();
 if(noverlay)qsort(overlays,noverlay,sizeof(*overlays),overlay_order);
 for(size_t k=1;k<noverlay;k++)if(overlays[k].index==overlays[k-1].index){
  if(strstr(overlays[k].name,".HeapDef.byml.zs")){fprintf(stderr,"[totk] RomFS overlay: %s and %s replace the same file %s\n",overlays[k-1].path,overlays[k].path,overlays[k].name);
   runtime_fail("RomFS overlay: the mods replace the heap table the app's resolution overlay replaces; apply the mods again (MNG Launcher's Mods page), which keeps their heap sizes");}
  overlay_same_file_fail(overlays[k].name,overlays[k-1].path,overlays[k].path);}
 start_notice_off();
}
void runtime_fs_init(void) {
 if(image_fd>=0)return;
 romfs_image_size=runtime_game_number("romfs-config.txt","ROMFS_IMAGE_SIZE");romfs_image_sha256=runtime_game_sha256("romfs-config.txt","ROMFS_IMAGE_SHA256");
 romfs_index_sha256=runtime_game_sha256("romfs-config.txt","ROMFS_INDEX_SHA256");
 const char *dir=getenv("TOTK_ROMFS");if(!dir)dir="extracted/" TOTK_GAME_DIR "/romfs";char path[4096];
 need(snprintf(path,sizeof(path),"%s/runtime-index.bin",dir)<(int)sizeof(path),"RomFS path");int fd=open(path,O_RDONLY);need(fd>=0,"RomFS index missing");
 struct stat st;need(fstat(fd,&st)==0&&st.st_size>=24&&st.st_size<128*1024*1024,"RomFS index size");runtime_boot_progress(TOTK_UI("读取资源索引","Reading the data index"),0,0);sha_fd(fd,ROMFS_INDEX_SHA256,0,NULL);
 index_size=(size_t)st.st_size;index_bytes=mmap(NULL,index_size,PROT_READ,MAP_PRIVATE,fd,0);close(fd);need(index_bytes!=MAP_FAILED,"map RomFS index");
 need(!memcmp(index_bytes,"TOTKRFS1",8),"RomFS index format");memcpy(&file_count,index_bytes+8,8);memcpy(&strings_offset,index_bytes+16,8);
 need(file_count<1000000&&strings_offset==24+file_count*24&&strings_offset<index_size,"RomFS index layout");
 const char *previous=NULL;
 for(uint64_t i=0;i<file_count;i++){Entry e=entry(i);need(e.offset<=ROMFS_IMAGE_SIZE&&e.size<=ROMFS_IMAGE_SIZE-e.offset,"RomFS file bounds");need(e.name<index_size-strings_offset&&e.len>1&&e.len<=index_size-strings_offset-e.name,"RomFS name bounds");const char *name=entry_name(e);need(name[e.len-1]==0&&strlen(name)==e.len-1&&(!previous||strcmp(previous,name)<0),"RomFS sorted paths");previous=name;}
 /* TOTK_ROMFS_DATA: the folder of the image (romfs.bin or its parts) when it is not the index's: the phone keeps the 17 GB in
    Documents/GameData (ios/Sources/main.m), so a new build of the app carries only the index and installs in minutes. */
 const char *data=getenv("TOTK_ROMFS_DATA");if(!data||!*data)data=dir;
 need(snprintf(path,sizeof(path),"%s/romfs.bin",data)<(int)sizeof(path),"RomFS image path");image_fd=open(path,O_RDONLY);
 if(image_fd<0)open_chunks(data);
 else need(fstat(image_fd,&st)==0&&(uint64_t)st.st_size==ROMFS_IMAGE_SIZE,"RomFS image size");
 verify_image(image_fd,dir);
 if(!nchunks&&getenv("TOTK_ROMFS_MMAP")&&strcmp(getenv("TOTK_ROMFS_MMAP"),"0")){
  void *mapped=mmap(NULL,(size_t)ROMFS_IMAGE_SIZE,PROT_READ,MAP_PRIVATE,image_fd,0);
  if(mapped!=MAP_FAILED){image_map=mapped;fprintf(stderr,"[totk] RomFS mmap read path enabled\n");}
  else fprintf(stderr,"[totk] RomFS mmap failed (%s); using pread\n",strerror(errno));
 }
 runtime_boot_status(TOTK_UI("准备游戏资源","Preparing game data"),TOTK_UI("检查分辨率补丁并挂载只读游戏资源","Checking the resolution patch and mounting the read-only game data"));
 overlay_init();
 fprintf(stderr,"[totk] native read-only RomFS ready: %llu files\n",(unsigned long long)file_count);
}
static int path_ok(const char *p) {return romfs_path_valid_relative(p);}
static const char *rom_path(const char *path) {
 pthread_rwlock_rdlock(&rom_mounts_lock);const char *p=romfs_mounts_relative(&rom_mounts,path);pthread_rwlock_unlock(&rom_mounts_lock);
 return p;
}
static uint64_t lower(const char *name) {uint64_t lo=0,hi=file_count;while(lo<hi){uint64_t m=lo+(hi-lo)/2;if(strcmp(entry_name(entry(m)),name)<0)lo=m+1;else hi=m;}return lo;}
/* folder: the only folder of the RomFS this name shows, NULL for all of it (romfs_mounts.h). */
static unsigned mount_folder(const char *name,const char *folder) {
 runtime_fs_init();if(!name||!path_ok(name)||strlen(name)>=ROMFS_MOUNT_NAME_SIZE||strchr(name,'/')||strchr(name,':'))return INVALID;
 pthread_rwlock_wrlock(&rom_mounts_lock);int added=romfs_mounts_add_folder(&rom_mounts,name,folder),names=romfs_mounts_count(&rom_mounts);pthread_rwlock_unlock(&rom_mounts_lock);
 if(added<0){fprintf(stderr,"[totk] fs mount %s: the RomFS is already mounted under %d names\n",name,names);runtime_fail("too many RomFS mount names");}
 if(added)fprintf(stderr,"[totk] fs mount %s: -> the application's RomFS%s%s (%d name%s)\n",name,folder?", its folder ":"",folder?folder:"",names,names>1?"s":"");
 return 0;
}
static unsigned mount_rom(const char *name,void *cache,uint64_t size) {
 (void)cache;(void)size;
#ifdef GAME_ROMFS_OWN_FOLDER   /* Breath of the Wild NS2: its own program's RomFS is that folder; the rest is program index 0's (mount_rom_index) */
 return mount_folder(name,GAME_ROMFS_OWN_FOLDER);
#else
 return mount_folder(name,NULL);
#endif
}
static unsigned cache_size(uint64_t *out) {if(!out)return INVALID;*out=0;return 0;}
/* SDK 20's forms (Pokemon Pokopia): MountRom without a cache, and with a program index (0: the application's own RomFS). */
static unsigned mount_rom_nocache(const char *name) {return mount_rom(name,NULL,0);}
static unsigned mount_rom_index(const char *name,int index,void *cache,uint64_t size) {if(index)runtime_fail("MountRom of another program index not implemented");(void)cache;(void)size;return mount_folder(name,NULL);}
static unsigned cache_size_index(uint64_t *out,int index) {(void)index;return cache_size(out);}
/* TOTK_FS_LOG=1: log every RomFS open with the time since start (shows how far the game gets without a picture). */
static void fs_log(const char *what,const char *path){static int on=-1;static uint64_t t0;if(on<0){on=getenv("TOTK_FS_LOG")!=NULL;t0=runtime_now_ns();}if(on)fprintf(stderr,"[totk-fs] %8.3f %s %s\n",(runtime_now_ns()-t0)/1e9,what,path);}
void runtime_fs_log(const char *what,const char *path){fs_log(what,path);}
unsigned runtime_romfs_open(uint64_t *out,const char *path,int mode) {
 fs_log("rom",path?path:"(null)");
 if(!out||mode!=1)return UNSUPPORTED;const char *p=rom_path(path);if(!p)return NOT_FOUND;uint64_t i=file_index(p);if(i==UINT64_MAX)return NOT_FOUND;
 uint32_t ov=overlay_slot(i);int fd=-1;
 if(ov){const Overlay *o=&overlays[ov-1];fd=open(o->path,O_RDONLY|O_CLOEXEC);struct stat st;
  fs_log("overlay",o->path);
  if(fd<0||fstat(fd,&st)!=0||(uint64_t)st.st_size!=o->size||st.st_dev!=o->dev||st.st_ino!=o->ino||st.st_mtimespec.tv_sec!=o->mtime.tv_sec||st.st_mtimespec.tv_nsec!=o->mtime.tv_nsec){
   fprintf(stderr,"[totk] RomFS overlay: %s is missing or changed since the start check\n",o->path);runtime_fail("RomFS overlay file changed while the game ran (restart the game)");}}
 pthread_mutex_lock(&lock);for(unsigned j=1;j<NH;j++)if(!handles[j]){handles[j]=i+1;handle_ovl[j]=ov;handle_fd[j]=fd;*out=0x100000000ULL+j;pthread_mutex_unlock(&lock);return 0;}pthread_mutex_unlock(&lock);runtime_fail("file handle table full");return INVALID;
}
static int handle_entry(uint64_t h,Entry *e) {if(h<=0x100000000ULL||h>=0x100000000ULL+NH)return 0;pthread_mutex_lock(&lock);uint64_t i=handles[h-0x100000000ULL];pthread_mutex_unlock(&lock);if(!i)return 0;*e=i-1<file_count?entry(i-1):(Entry){0};return 1;}   /* an added file's bytes are all in its overlay */
/* Where an open handle's bytes come from: the overlay file, or the original's range of the image. */
static void handle_source(uint64_t h,const Entry *e,int *fd,uint64_t *base,uint64_t *size) {
 pthread_mutex_lock(&lock);uint32_t ov=handle_ovl[h-0x100000000ULL];int ofd=handle_fd[h-0x100000000ULL];pthread_mutex_unlock(&lock);
 if(ov){*fd=ofd;*base=0;*size=overlays[ov-1].size;}else{*fd=image_fd;*base=e->offset;*size=e->size;}
}
unsigned runtime_romfs_read(uint64_t *out,uint64_t h,int64_t offset,void *buffer,uint64_t size) {
 Entry e;if(!out||offset<0||!handle_entry(h,&e))return INVALID;int fd;uint64_t base,fsize;handle_source(h,&e,&fd,&base,&fsize);if((uint64_t)offset>fsize||(!buffer&&size))return INVALID;
 uint64_t n=size;if(n>fsize-(uint64_t)offset)n=fsize-(uint64_t)offset;uint64_t done=0;
 static _Atomic int profile_mode=-1;int profile=atomic_load(&profile_mode);if(profile<0){profile=getenv("TOTK_FS_TIMING")!=NULL;atomic_store(&profile_mode,profile);}uint64_t prep_start=profile?runtime_now_ns():0;
 dm_guest_write_prepare(buffer,(size_t)n);
 uint64_t t0=profile?runtime_now_ns():0;
 if(fd==image_fd&&image_map){memcpy(buffer,image_map+base+(uint64_t)offset,(size_t)n);done=n;}
 else while(done<n){size_t chunk=(size_t)(n-done);if(chunk>8<<20)chunk=8<<20;ssize_t r=src_pread(fd,(uint8_t *)buffer+done,chunk,(off_t)(base+(uint64_t)offset+done));if(r<=0)runtime_fail("RomFS read failure");done+=(uint64_t)r;}
 if(profile){uint64_t now=runtime_now_ns();atomic_fetch_add(&read_calls,1);atomic_fetch_add(&read_bytes,done);atomic_fetch_add(&read_ns,now-t0);atomic_fetch_add(&read_prepare_ns,t0-prep_start);
  uint64_t last=atomic_load(&read_report_ns);
  if(now-last>1000000000ULL&&atomic_compare_exchange_strong(&read_report_ns,&last,now))
   fprintf(stderr,"[totk-fs] read window t=%.3f calls=%llu bytes=%llu wall_ms=%.3f prepare_ms=%.3f\n",now/1e9,
    (unsigned long long)atomic_exchange(&read_calls,0),(unsigned long long)atomic_exchange(&read_bytes,0),atomic_exchange(&read_ns,0)/1e6,atomic_exchange(&read_prepare_ns,0)/1e6);}
 *out=done;return 0;
}
unsigned runtime_romfs_size(int64_t *out,uint64_t h) {Entry e;if(!out||!handle_entry(h,&e))return INVALID;int fd;uint64_t base,size;handle_source(h,&e,&fd,&base,&size);*out=(int64_t)size;return 0;}
void runtime_romfs_close(uint64_t h) {   /* the check and the release under one lock (PR #2564, handle_close.h) */
 if(h<=0x100000000ULL||h>=0x100000000ULL+NH)handle_close_fail("close invalid file handle",h,NULL,0);
 uint64_t j=h-0x100000000ULL;pthread_mutex_lock(&lock);uint64_t i=handles[j];
 if(!i){uint64_t last=handle_last[j],closer=handle_closer[j];pthread_mutex_unlock(&lock);
  handle_close_fail("close invalid file handle",h,!last?"":last-1<file_count?entry_name(entry(last-1)):"a file a mod added",closer);}
 int fd=handle_ovl[j]?handle_fd[j]:-1;handles[j]=0;handle_ovl[j]=0;handle_fd[j]=-1;handle_last[j]=i;handle_closer[j]=handle_thread();
 pthread_mutex_unlock(&lock);if(fd>=0)close(fd);}
unsigned runtime_romfs_entry_type(int *out,const char *path) {
 if(!out)return INVALID;const char *p=rom_path(path);if(!p)return NOT_FOUND;if(file_index(p)!=UINT64_MAX){*out=1;return 0;}
 char dir[4096];if(snprintf(dir,sizeof(dir),"%s%s",p,p[strlen(p)-1]=='/'?"":"/")>=(int)sizeof(dir))return INVALID;if(folder_exists(dir)){*out=0;return 0;}return NOT_FOUND;
}
int runtime_romfs_owns(const char *path) {pthread_rwlock_rdlock(&rom_mounts_lock);int own=romfs_mounts_owns(&rom_mounts,path);pthread_rwlock_unlock(&rom_mounts_lock);return own;}
/* nn::fs::Unmount of a name the RomFS is mounted under (fs_host.c): that name goes, the others stay; open files stay open. */
int runtime_romfs_unmount(const char *name) {
 pthread_rwlock_wrlock(&rom_mounts_lock);int gone=romfs_mounts_remove(&rom_mounts,name),names=romfs_mounts_count(&rom_mounts);pthread_rwlock_unlock(&rom_mounts_lock);
 if(gone)fprintf(stderr,"[totk] fs unmount %s: the RomFS stays under %d other name%s\n",name,names,names==1?"":"s");
 return gone;
}
int runtime_romfs_handle(uint64_t h) {return h>0x100000000ULL&&h<0x100000000ULL+NH;}
unsigned runtime_romfs_read_options(uint64_t *out,uint64_t h,int64_t off,void *buf,uint64_t size) {return runtime_romfs_read(out,h,off,buf,size);}
void *runtime_fs_override(const char *name) {
 static const struct{const char *name;void *fn;} map[]={
 {"_ZN2nn2fs8MountRomEPKcPvm",mount_rom},{"_ZN2nn2fs22QueryMountRomCacheSizeEPm",cache_size},
 {"_ZN2nn2fs8MountRomEPKc",mount_rom_nocache},{"_ZN2nn2fs8MountRomEPKciPvm",mount_rom_index},{"_ZN2nn2fs22QueryMountRomCacheSizeEPmi",cache_size_index}};
 for(size_t i=0;i<sizeof(map)/sizeof(map[0]);i++)if(!strcmp(name,map[i].name))return map[i].fn;return runtime_fs_host_override(name);
}
void runtime_fs_probe(void) {
 runtime_fs_init();need(mount_folder("rom",NULL)==0,"mount RomFS");unsigned count=0;uint8_t buffer[257];uint64_t sum=0;
 /* Audio stream paths include an extra slash after the mount root. Verify
    actual resource lookup and bytes, while still rejecting path traversal. */
 {
  const char *name="Sound/Resource/Stream/Dm_OP_0001.bwav";
  char path[256];uint8_t expected[257],actual[257];uint64_t h,n;
  snprintf(path,sizeof path,"rom:/%s",name);
  need(!runtime_romfs_open(&h,path,1),"open normal audio path");
  need(!runtime_romfs_read(&n,h,0,expected,sizeof expected)&&n==sizeof expected,"read normal audio path");runtime_romfs_close(h);
  for(int slashes=2;slashes<=3;slashes++){
   snprintf(path,sizeof path,slashes==2?"rom://%s":"rom:///%s",name);
   int type=-1;need(!runtime_romfs_entry_type(&type,path)&&type==1,"normalized audio entry type");
   need(!runtime_romfs_open(&h,path,1),"open normalized audio stream path");
   need(!runtime_romfs_read(&n,h,0,actual,sizeof actual)&&n==sizeof actual&&!memcmp(actual,expected,sizeof actual),"normalized audio stream bytes");runtime_romfs_close(h);
  }
  need(runtime_romfs_open(&h,"rom://../Sound/Resource/Stream/Dm_OP_0001.bwav",1)!=0,"reject traversal after repeated root separator");
 }
 for(uint64_t i=0;i<file_count;i+=file_count/64){Entry e=entry(i);char p[4096];need(snprintf(p,sizeof(p),"rom:/%s",entry_name(e))<(int)sizeof(p),"probe path");uint64_t h=0,n=0;int64_t size;uint32_t ov=overlay_slot(i);uint64_t expected_size=ov?overlays[ov-1].size:e.size;need(!runtime_romfs_open(&h,p,1)&&!runtime_romfs_size(&size,h)&&(uint64_t)size==expected_size,"probe open/size");need(!runtime_romfs_read(&n,h,0,buffer,sizeof(buffer)),"probe partial read");for(uint64_t j=0;j<n;j++)sum=sum*131+buffer[j];need(!runtime_romfs_read(&n,h,size,buffer,1)&&n==0,"probe EOF");runtime_romfs_close(h);count++;}
 for(size_t k=0;k<noverlay;k++){char p[4096];need(snprintf(p,sizeof(p),"rom:/%s",overlays[k].name)<(int)sizeof(p),"probe overlay path");
  if(overlays[k].index>=file_count){int type=-1;char *slash=strchr(overlays[k].name,'/')?strrchr(p,'/'):NULL;
   if(slash){*slash=0;need(!runtime_romfs_entry_type(&type,p)&&type==0,"probe added file's folder");*slash='/';}
   need(!runtime_romfs_entry_type(&type,p)&&type==1,"probe added file type");}uint64_t oh=0,n=0;int64_t size=0;uint8_t a[64],b[64];
  need(!runtime_romfs_open(&oh,p,1)&&!runtime_romfs_size(&size,oh)&&(uint64_t)size==overlays[k].size,"probe overlay size");uint64_t tail=overlays[k].size<64?overlays[k].size:64;int fd=open(overlays[k].path,O_RDONLY|O_CLOEXEC);
  need(fd>=0&&!runtime_romfs_read(&n,oh,size-(int64_t)tail,a,tail)&&n==tail&&pread(fd,b,tail,(off_t)(size-(int64_t)tail))==(ssize_t)tail&&!memcmp(a,b,tail),"probe overlay bytes");close(fd);runtime_romfs_close(oh);}
 uint64_t h=0;need(runtime_romfs_open(&h,"rom:/../main",1)==NOT_FOUND,"reject traversal");need(runtime_romfs_open(&h,"rom:/absent",2)==UNSUPPORTED,"reject write open");
 printf("{\"status\":\"pass\",\"files\":%llu,\"sampled_files\":%u,\"overlays\":%zu,\"added\":%zu,\"read_digest\":\"%016llx\",\"scope\":\"read-only mount/open/size/read/EOF, verified overlays and added files; no game startup\"}\n",(unsigned long long)file_count,count,noverlay,nadded,(unsigned long long)sum);
}
