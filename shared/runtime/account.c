#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
/* Offline local user identity. Handles are validated; profile survives restarts. */
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
/* Offline local user identity. Handles are validated; profile survives restarts. */
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
/* Offline local user identity. Handles are validated; profile survives restarts. */
#else
#if defined(GAME_KIRBY)
/* Offline local user identity. Handles are validated; profile survives restarts. */
#else
/* Offline local users, one save area each (fs_host.c names the save directory after the user's id). Handles are
   validated; the users survive restarts in <TOTK_PROFILE_DIR>/users.txt. The user in force is the preselected
   one, as on a console: chosen before the game starts (settings_panel.h's User page, from the next launch), and a
   running game keeps the user it opened with even when another one is chosen afterwards.
   shared/runtime/account.c: Tears of the Kingdom (and Breath of the Wild, Bananza, Pokopia), Ocarina of Time, Super
   Mario Odyssey and Animal Crossing link it (runtime/account.c in each); a profile from before the users keeps its
   account.uid identity as the user "Local", so its save area stays the one in use. */
#endif
#endif
#endif
#endif
#include "runtime.h"
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_KIRBY)
#else
#include "game_version.h"   /* GAME_ODYSSEY / GAME_ACNH: the game this link builds (game_version.h is per game) */
void hle_signal_system_event(void *event);
#include "users.h"
#endif
#endif
#endif
#endif
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <unistd.h>
#include <errno.h>
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_KIRBY)
#else
#include <dirent.h>
#endif
#endif
#endif
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#if defined(GAME_MVDK) || defined(GAME_WONDER) || defined(GAME_JAMBOREE)
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#endif
typedef struct{uint64_t lo,hi;} Uid;
typedef struct{Uid uid;uint64_t token;} UserHandle;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
static Uid local;
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
static Uid local;
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
static Uid local;
#else
#if defined(GAME_KIRBY)
static Uid local;
#else
static Uid local;   /* the user this run opened with; runtime_users_choose never touches it */
static RuntimeUser users[RUNTIME_USERS_MAX];
static int usersCount,usersActive,externalSaveMode;   /* usersActive: the user the next launch opens with */
static char usersDir[4096];
#define EXTERNAL_SAVE_UID_LO 0x78626c0000000001ULL   /* matches nxnative player 1 UID: 53574e415449564578626c0000000001 */
#define EXTERNAL_SAVE_UID_HI 0x53574e4154495645ULL
/* nn::account::Nickname is 33 bytes in Animal Crossing's SDK (its account.c zeroed 33), 32 in the other games'. */
#if defined(GAME_ACNH)
#define ACCOUNT_NICKNAME_BYTES 33
#else
#define ACCOUNT_NICKNAME_BYTES 32
#endif
#endif
#endif
#endif
#endif
/* Canaries around the lock: an intermittent hang showed this mutex's internal words changed while nobody held it. */
#define GUARD 0x6163636f756e7447ULL
static struct{uint64_t pre[8];pthread_mutex_t m;uint64_t post[8];} guarded={{GUARD,GUARD,GUARD,GUARD,GUARD,GUARD,GUARD,GUARD},PTHREAD_MUTEX_INITIALIZER,{GUARD,GUARD,GUARD,GUARD,GUARD,GUARD,GUARD,GUARD}};
#define lock_ guarded.m
static _Atomic(uint64_t) lock_owner;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
static void check_guard(void){for(unsigned i=0;i<8;i++)if(guarded.pre[i]!=GUARD||guarded.post[i]!=GUARD){fprintf(stderr,"[totk] account lock guard %s[%u] overwritten: %#llx\n",guarded.pre[i]!=GUARD?"pre":"post",i,(unsigned long long)(guarded.pre[i]!=GUARD?guarded.pre[i]:guarded.post[i]));runtime_fail("host memory near the account lock was overwritten");}}
#else
#if defined(GAME_PSV)
static void check_guard(void){for(unsigned i=0;i<8;i++)if(guarded.pre[i]!=GUARD||guarded.post[i]!=GUARD){fprintf(stderr,"[psv] account lock guard %s[%u] overwritten: %#llx\n",guarded.pre[i]!=GUARD?"pre":"post",i,(unsigned long long)(guarded.pre[i]!=GUARD?guarded.pre[i]:guarded.post[i]));runtime_fail("host memory near the account lock was overwritten");}}
#else
static void check_guard(void){for(unsigned i=0;i<8;i++)if(guarded.pre[i]!=GUARD||guarded.post[i]!=GUARD){fprintf(stderr,"[totk] account lock guard %s[%u] overwritten: %#llx\n",guarded.pre[i]!=GUARD?"pre":"post",i,(unsigned long long)(guarded.pre[i]!=GUARD?guarded.pre[i]:guarded.post[i]));runtime_fail("host memory near the account lock was overwritten");}}
#endif
#endif
static void lock_acquire(void){check_guard();pthread_mutex_lock(&lock_);uint64_t t;pthread_threadid_np(NULL,&t);lock_owner=t;}
static void lock_release(void){lock_owner=0;pthread_mutex_unlock(&lock_);check_guard();}
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
uint64_t runtime_account_lock_owner(void){const uint32_t *w=(const uint32_t *)(const void *)&guarded;fprintf(stderr,"[totk-dump] account lock with guards @%p:",(void *)&guarded);for(unsigned i=0;i<sizeof(guarded)/4;i++)fprintf(stderr," %08x",w[i]);fputc('\n',stderr);return lock_owner;}
#else
#if defined(GAME_PSV)
uint64_t runtime_account_lock_owner(void){const uint32_t *w=(const uint32_t *)(const void *)&guarded;fprintf(stderr,"[psv-dump] account lock with guards @%p:",(void *)&guarded);for(unsigned i=0;i<sizeof(guarded)/4;i++)fprintf(stderr," %08x",w[i]);fputc('\n',stderr);return lock_owner;}
#else
uint64_t runtime_account_lock_owner(void){const uint32_t *w=(const uint32_t *)(const void *)&guarded;fprintf(stderr,"[totk-dump] account lock with guards @%p:",(void *)&guarded);for(unsigned i=0;i<sizeof(guarded)/4;i++)fprintf(stderr," %08x",w[i]);fputc('\n',stderr);return lock_owner;}
#endif
#endif
static uint64_t tokens[64],nextToken=1;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_KIRBY)
#else

static const RuntimeUser *user_of(const Uid *uid){for(int i=0;i<usersCount;i++)if(users[i].lo==uid->lo&&users[i].hi==uid->hi)return &users[i];return NULL;}
static void hex32(char out[33],const RuntimeUser *u){snprintf(out,33,"%016llx%016llx",(unsigned long long)u->hi,(unsigned long long)u->lo);}
/* 32 hex digits, high half first, the way hex32 (and the save directory's name, fs_host.c) write them. strtoull
   would take the whole digit run for one half, so each half is cut out and read on its own. */
static int parse32(const char *s,Uid *uid){
 if(strlen(s)!=32)return 0;char half[17];half[16]=0;char *end;Uid u;
 memcpy(half,s,16);u.hi=strtoull(half,&end,16);if(end!=half+16)return 0;
 memcpy(half,s+16,16);u.lo=strtoull(half,&end,16);if(end!=half+16)return 0;
 *uid=u;return 1;
}
/* The name as the store keeps it: control characters (tab and newline included) dropped, trimmed, at most 31 bytes
   of UTF-8 cut at a character boundary, and never empty. */
static size_t clean_name(char *out,const char *name){
 size_t o=0;const unsigned char *p=(const unsigned char *)name;
 while(*p==' '||*p=='\t')p++;
 while(*p&&o<31){if(*p>=0x20&&*p!=0x7f){unsigned k=*p<0x80?1:*p<0xe0?2:*p<0xf0?3:4;int good=1;for(unsigned i=1;i<k&&good;i++)good=(p[i]&0xc0)==0x80;if(!good)k=1;if(o+k>31)break;memcpy(out+o,p,k);o+=k;p+=k;continue;}p++;}
 out[o]=0;while(o&&(out[o-1]==' '||out[o-1]=='\t'))out[--o]=0;return o;
}
/* users.txt, written whole so a half-written store never survives: an optional '*' first marks the user the next
   launch opens with, then 32 hex digits of id, a tab, and the name to the end of the line. */
static void users_file_save(void){
 char path[4200],tmp[4200];if(snprintf(path,sizeof path,"%s/users.txt",usersDir)>=(int)sizeof path)return;
 snprintf(tmp,sizeof tmp,"%s.tmp-%d",path,getpid());
 FILE *f=fopen(tmp,"w");if(!f){fprintf(stderr,"[totk] users: cannot write %s\n",tmp);return;}
 for(int i=0;i<usersCount;i++){char hex[33];hex32(hex,&users[i]);fprintf(f,"%s%s\t%s\n",i==usersActive?"*":"",hex,users[i].name);}
 /* on the disk before it replaces the old store, and the rename itself too: a power loss leaves the old or the new one */
 if(fflush(f)||fsync(fileno(f))){fprintf(stderr,"[totk] users: cannot write %s\n",tmp);fclose(f);unlink(tmp);return;}
 if(fclose(f)){fprintf(stderr,"[totk] users: cannot write %s\n",tmp);unlink(tmp);return;}
 if(rename(tmp,path)){fprintf(stderr,"[totk] users: cannot replace %s\n",path);unlink(tmp);return;}
 int d=open(usersDir,O_RDONLY|O_DIRECTORY);if(d<0||fsync(d))fprintf(stderr,"[totk] users: cannot sync %s\n",usersDir);if(d>=0)close(d);
}
/* Users whose save areas are there (<dir>/save/<32 hex digits>, fs_host.c names them so) but whom no store names: a
   users.txt that was lost or damaged loses no saves, its users come back from their folders. */
static void users_from_saves(void){
 char path[4200];if(snprintf(path,sizeof path,"%s/save",usersDir)>=(int)sizeof path)return;
 DIR *d=opendir(path);if(!d)return;
 struct dirent *e;
 while((e=readdir(d))&&usersCount<RUNTIME_USERS_MAX){
  Uid uid;if(e->d_type!=DT_DIR||!parse32(e->d_name,&uid)||(!uid.lo&&!uid.hi)||user_of(&uid))continue;
  RuntimeUser *u=&users[usersCount];u->lo=uid.lo;u->hi=uid.hi;
  if(usersCount)snprintf(u->name,sizeof u->name,"User %d",usersCount+1);else strcpy(u->name,"Local");
  fprintf(stderr,"[totk] users: \"%s\" taken back from its save area %s\n",u->name,e->d_name);
  usersCount++;
 }
 closedir(d);
}
/* Reads users.txt into users[]; returns the marked user's index, or -1 when none is marked. */
static int users_file_load(void){
 char path[4200];if(snprintf(path,sizeof path,"%s/users.txt",usersDir)>=(int)sizeof path)return -1;
 FILE *f=fopen(path,"r");if(!f)return -1;
 char line[512];int marked=-1;
 while(fgets(line,sizeof line,f)&&usersCount<RUNTIME_USERS_MAX){
  char *s=line;size_t n=strlen(s);while(n&&(s[n-1]=='\n'||s[n-1]=='\r'))s[--n]=0;
  int star=*s=='*';if(star)s++;
  char *tab=strchr(s,'\t');if(!tab)continue;*tab=0;
  Uid uid;if(!parse32(s,&uid))continue;if(user_of(&uid))continue;
  RuntimeUser *u=&users[usersCount];u->lo=uid.lo;u->hi=uid.hi;clean_name(u->name,tab+1);if(!u->name[0])strcpy(u->name,"Local");
  if(star&&marked<0)marked=usersCount;
  usersCount++;
 }
 fclose(f);return marked;
}
#endif
#endif
#endif
#endif
static void initialize(void){
 lock_acquire();if(local.lo||local.hi){lock_release();return;}
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
 const char *dir=getenv("TOTK_PROFILE_DIR");if(!dir)dir="user-data";
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
 const char *dir=getenv("TOTK_PROFILE_DIR");if(!dir)dir="user-data";
#elif defined(GAME_PSV)
 const char *dir=getenv("PSV_PROFILE_DIR");if(!dir)dir="user-data";
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_KIRBY)
#else
#ifdef RUNTIME_EXTERNAL_SAVE   /* runtime.h: only where fs_host.c mounts DM_SAVE; elsewhere the saves stay under their own user */
 const char *dmSave=getenv("DM_SAVE");
 if(dmSave&&*dmSave){
  externalSaveMode=1;
  users[0].lo=EXTERNAL_SAVE_UID_LO;users[0].hi=EXTERNAL_SAVE_UID_HI;strcpy(users[0].name,"Local");
  usersCount=1;usersActive=0;
  local.lo=users[0].lo;local.hi=users[0].hi;
  lock_release();
  fprintf(stderr,"[totk] external DM_SAVE mode: fixed UID 53574e415449564578626c0000000001\n");
  return;
 }
#endif
 externalSaveMode=0;
#endif
#endif
 const char *dir=getenv("TOTK_PROFILE_DIR");if(!dir)dir="user-data";
#endif
#endif
 if(mkdir(dir,0700)&&errno!=EEXIST)runtime_fail("create local account directory");
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
 char path[4096];if(snprintf(path,sizeof(path),"%s/account.uid",dir)>=(int)sizeof(path))runtime_fail("local account path length");
 int fd=open(path,O_RDWR|O_CREAT|O_NOFOLLOW,0600);if(fd<0||flock(fd,LOCK_EX))runtime_fail("open local account identity");
 struct stat st;if(fstat(fd,&st)||!S_ISREG(st.st_mode))runtime_fail("invalid local account identity file");
 if(st.st_size==0){do{arc4random_buf(&local,sizeof(local));}while(!local.lo&&!local.hi);if(write(fd,&local,sizeof(local))!=sizeof(local)||fsync(fd))runtime_fail("persist local account identity");}
 else if(st.st_size!=sizeof(local)||pread(fd,&local,sizeof(local),0)!=sizeof(local)||(!local.lo&&!local.hi))runtime_fail("corrupt local account identity");
 close(fd);lock_release();fprintf(stderr,"[totk] persistent local account initialized\n");
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
 char path[4096];if(snprintf(path,sizeof(path),"%s/account.uid",dir)>=(int)sizeof(path))runtime_fail("local account path length");
 int fd=open(path,O_RDWR|O_CREAT|O_NOFOLLOW,0600);if(fd<0||flock(fd,LOCK_EX))runtime_fail("open local account identity");
 struct stat st;if(fstat(fd,&st)||!S_ISREG(st.st_mode))runtime_fail("invalid local account identity file");
 if(st.st_size==0){do{arc4random_buf(&local,sizeof(local));}while(!local.lo&&!local.hi);if(write(fd,&local,sizeof(local))!=sizeof(local)||fsync(fd))runtime_fail("persist local account identity");}
 else if(st.st_size!=sizeof(local)||pread(fd,&local,sizeof(local),0)!=sizeof(local)||(!local.lo&&!local.hi))runtime_fail("corrupt local account identity");
 close(fd);lock_release();fprintf(stderr,"[totk] persistent local account initialized\n");
#elif defined(GAME_PSV)
 char path[4096];if(snprintf(path,sizeof(path),"%s/account.uid",dir)>=(int)sizeof(path))runtime_fail("local account path length");
 int fd=open(path,O_RDWR|O_CREAT|O_NOFOLLOW,0600);if(fd<0||flock(fd,LOCK_EX))runtime_fail("open local account identity");
 struct stat st;if(fstat(fd,&st)||!S_ISREG(st.st_mode))runtime_fail("invalid local account identity file");
 if(st.st_size==0){do{arc4random_buf(&local,sizeof(local));}while(!local.lo&&!local.hi);if(write(fd,&local,sizeof(local))!=sizeof(local)||fsync(fd))runtime_fail("persist local account identity");}
 else if(st.st_size!=sizeof(local)||pread(fd,&local,sizeof(local),0)!=sizeof(local)||(!local.lo&&!local.hi))runtime_fail("corrupt local account identity");
 close(fd);lock_release();fprintf(stderr,"[psv] persistent local account initialized\n");
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
 char path[4096];if(snprintf(path,sizeof(path),"%s/account.uid",dir)>=(int)sizeof(path))runtime_fail("local account path length");
 int fd=open(path,O_RDWR|O_CREAT|O_NOFOLLOW,0600);if(fd<0||flock(fd,LOCK_EX))runtime_fail("open local account identity");
 struct stat st;if(fstat(fd,&st)||!S_ISREG(st.st_mode))runtime_fail("invalid local account identity file");
 if(st.st_size==0){do{arc4random_buf(&local,sizeof(local));}while(!local.lo&&!local.hi);if(write(fd,&local,sizeof(local))!=sizeof(local)||fsync(fd))runtime_fail("persist local account identity");}
 else if(st.st_size!=sizeof(local)||pread(fd,&local,sizeof(local),0)!=sizeof(local)||(!local.lo&&!local.hi))runtime_fail("corrupt local account identity");
 close(fd);lock_release();fprintf(stderr,"[totk] persistent local account initialized\n");
#else
#if defined(GAME_KIRBY)
 char path[4096];if(snprintf(path,sizeof(path),"%s/account.uid",dir)>=(int)sizeof(path))runtime_fail("local account path length");
 int fd=open(path,O_RDWR|O_CREAT|O_NOFOLLOW,0600);if(fd<0||flock(fd,LOCK_EX))runtime_fail("open local account identity");
 struct stat st;if(fstat(fd,&st)||!S_ISREG(st.st_mode))runtime_fail("invalid local account identity file");
 if(st.st_size==0){do{arc4random_buf(&local,sizeof(local));}while(!local.lo&&!local.hi);if(write(fd,&local,sizeof(local))!=sizeof(local)||fsync(fd))runtime_fail("persist local account identity");}
 else if(st.st_size!=sizeof(local)||pread(fd,&local,sizeof(local),0)!=sizeof(local)||(!local.lo&&!local.hi))runtime_fail("corrupt local account identity");
 close(fd);lock_release();fprintf(stderr,"[totk] persistent local account initialized\n");
#else
 if(snprintf(usersDir,sizeof usersDir,"%s",dir)>=(int)sizeof usersDir)runtime_fail("local account path length");
 int marked=users_file_load();
 if(!usersCount){
  /* A profile from before the users: its one identity (account.uid) becomes the user "Local". A profile with
     neither file is new: it takes a fresh identity, and account.uid, a thing of the single-user past, is not
     written any more. */
  Uid legacy={0,0};
  char path[4200];snprintf(path,sizeof path,"%s/account.uid",usersDir);
  int fd=open(path,O_RDWR|O_NOFOLLOW,0600);
  if(fd<0&&errno!=ENOENT)runtime_fail("open local account identity");
  if(fd<0)users_from_saves();   /* no identity file: users whose save areas are there come first */
  if(fd<0&&usersCount){marked=0;users_file_save();goto loaded;}
  if(fd<0){arc4random_buf(&legacy,sizeof legacy);while(!legacy.lo&&!legacy.hi)arc4random_buf(&legacy,sizeof legacy);}
  else{
   if(flock(fd,LOCK_EX))runtime_fail("lock local account identity");
   struct stat st;if(fstat(fd,&st)||!S_ISREG(st.st_mode))runtime_fail("invalid local account identity file");
   if(st.st_size==0){do{arc4random_buf(&legacy,sizeof legacy);}while(!legacy.lo&&!legacy.hi);if(write(fd,&legacy,sizeof(legacy))!=sizeof(legacy)||fsync(fd))runtime_fail("persist local account identity");}
   else if(st.st_size!=sizeof(legacy)||pread(fd,&legacy,sizeof(legacy),0)!=sizeof(legacy)||(!legacy.lo&&!legacy.hi))runtime_fail("corrupt local account identity");
   close(fd);
  }
  users[0].lo=legacy.lo;users[0].hi=legacy.hi;strcpy(users[0].name,"Local");usersCount=1;marked=0;
  users_from_saves();   /* a damaged store: the other users' save areas are still there */
  users_file_save();
 }
loaded:
 usersActive=marked>=0?marked:0;
 local.lo=users[usersActive].lo;local.hi=users[usersActive].hi;
 lock_release();
 fprintf(stderr,"[totk] %d local user(s), \"%s\" in force\n",usersCount,users[usersActive].name);
#endif
#endif
#endif
#endif
}
static bool same(const Uid *uid){return uid&&uid->lo==local.lo&&uid->hi==local.hi;}
static bool valid(const UserHandle *handle){if(!handle||!same(&handle->uid))return false;for(unsigned i=0;i<64;i++)if(tokens[i]&&tokens[i]==handle->token)return true;return false;}
static unsigned preselected(UserHandle *out){if(!out)runtime_fail("account null user handle");initialize();lock_acquire();for(unsigned i=0;i<64;i++)if(!tokens[i]){tokens[i]=nextToken++;*out=(UserHandle){local,tokens[i]};lock_release();return 1;}lock_release();return 0;}
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#elif defined(GAME_PLA)
/* PLA: the game opens the preselected user through the non-Try variant as well (E3); nn::Result 0 = success. */
static uint32_t open_preselected(UserHandle *out){return preselected(out)?0:0x7c67;}
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#elif defined(GAME_ALC)
/* OpenPreselectedUser returns an nn::Result instead of TryOpenPreselectedUser's bool; the game asserts on
 * the failure, and the sdk-native path reads its own (empty) preselected cache, so answer from the same
 * persistent local identity. */
static uint32_t open_preselected(UserHandle *out){return preselected(out)?0:0x7c67;}
#else
#if defined(GAME_KIRBY)
/* Odyssey calls the Result-returning variant after Initialize. The SDK variant
   expects Switch account state that the native local-account host does not use. */
static uint32_t open_preselected(UserHandle *out){return preselected(out)?0:0x7c67;}
#endif
#endif
#endif
#endif
static uint32_t user_id(Uid *out,const UserHandle *handle){lock_acquire();bool ok=out&&valid(handle);if(ok)*out=local;lock_release();return ok?0:0x7c67;}
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_KIRBY)
static uint32_t last_opened_user(Uid *out){if(!out)return 0x7c67;initialize();*out=local;return 0;}
#endif
#endif
#endif
#endif
static void close_user(const UserHandle *handle){lock_acquire();if(!valid(handle))runtime_fail("invalid local account handle close");for(unsigned i=0;i<64;i++)if(tokens[i]==handle->token){tokens[i]=0;break;}lock_release();}
#if defined(GAME_MVDK) || defined(GAME_WONDER)
static uint32_t existence(unsigned char *out,const Uid *uid){if(!out||!uid)return 0x7c67;initialize();*out=same(uid);return 0;}
static uint32_t nickname(char *out,const Uid *uid){initialize();if(!out||!same(uid))return 0x7c67;memset(out,0,33);memcpy(out,"Local",5);return 0;}
/* The one local user is the only qualified user, the selector picks it, and it has no network service account. */
#define NSA_UNAVAILABLE (124u|(280u<<9))
static uint32_t qualified_users(int *count,Uid *out,int max){if(!count)return 0x7c67;initialize();*count=max>0&&out?1:0;if(*count)out[0]=local;return 0;}
static uint32_t user_count(int *out){if(!out)return 0x7c67;initialize();*out=1;return 0;}
static uint32_t open_user(UserHandle *out,const Uid *uid){if(!out)runtime_fail("account null user handle");initialize();if(!same(uid))return 0x7c67;lock_acquire();for(unsigned i=0;i<64;i++)if(!tokens[i]){tokens[i]=nextToken++;*out=(UserHandle){local,tokens[i]};lock_release();return 0;}lock_release();return 0x7c67;}
#endif
#if defined(GAME_MVDK) || defined(GAME_WONDER) || defined(GAME_JAMBOREE)
static uint32_t select_user(Uid *out,const void *settings){(void)settings;if(!out)return 0x7c67;initialize();*out=local;return 0;}
static uint32_t nsa_available(unsigned char *out,const UserHandle *handle){if(!out)return 0x7c67;lock_acquire();bool ok=valid(handle);lock_release();*out=0;return ok?0:0x7c67;}
#if !defined(GAME_JAMBOREE)
static uint32_t nsa_unavailable(void){return NSA_UNAVAILABLE;}
#endif
/* The console's profile image is a 256x256 JPEG; the local user's is a plain one, made once (under the account lock). */
static CFMutableDataRef jpeg;
static CFMutableDataRef make_profile_jpeg(void){
 CGColorSpaceRef cs=CGColorSpaceCreateDeviceRGB();CGContextRef c=CGBitmapContextCreate(NULL,256,256,8,0,cs,kCGImageAlphaNoneSkipLast);
 CGContextSetRGBFillColor(c,0.85,0.15,0.15,1);CGContextFillRect(c,CGRectMake(0,0,256,256));CGImageRef img=CGBitmapContextCreateImage(c);
 CFMutableDataRef d=CFDataCreateMutable(NULL,0);CGImageDestinationRef dst=CGImageDestinationCreateWithData(d,CFSTR("public.jpeg"),1,NULL);
 bool ok=img&&dst;if(ok){CGImageDestinationAddImage(dst,img,NULL);ok=CGImageDestinationFinalize(dst);}
 if(dst)CFRelease(dst);if(img)CGImageRelease(img);CGContextRelease(c);CGColorSpaceRelease(cs);if(!ok){CFRelease(d);d=NULL;}
 return d;
}
static uint32_t profile_image(uint64_t *size,void *out,uint64_t capacity,const Uid *uid){
 initialize();if(!size||!same(uid))return 0x7c67;lock_acquire();if(!jpeg)jpeg=make_profile_jpeg();lock_release();if(!jpeg)runtime_fail("local profile image");
 uint64_t n=(uint64_t)CFDataGetLength(jpeg);*size=n;if(out)memcpy(out,CFDataGetBytePtr(jpeg),n<capacity?n:capacity);return 0;
}
#endif
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
static uint32_t existence(unsigned char *out,const Uid *uid){if(!out||!uid)return 0x7c67;initialize();*out=same(uid);return 0;}
static uint32_t nickname(char *out,const Uid *uid){initialize();if(!out||!same(uid))return 0x7c67;memset(out,0,33);memcpy(out,"Local",5);return 0;}
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT)
static uint32_t existence(unsigned char *out,const Uid *uid){if(!out||!uid)return 0x7c67;initialize();*out=same(uid);return 0;}
static uint32_t nickname(char *out,const Uid *uid){initialize();if(!out||!same(uid))return 0x7c67;memset(out,0,33);memcpy(out,"Local",5);return 0;}
#elif defined(GAME_PSV) || defined(GAME_XC3)
static uint32_t existence(unsigned char *out,const Uid *uid){if(!out||!uid)return 0x7c67;initialize();*out=same(uid);return 0;}
static uint32_t nickname(char *out,const Uid *uid){initialize();if(!out||!same(uid))return 0x7c67;memset(out,0,33);memcpy(out,"Local",5);return 0;}
/* ListAllUsers (Xenoblade Chronicles 3): the one local account. */
static uint32_t list_all_users(int *count,Uid *out,int max){if(!count||(max>0&&!out))return 0x7c67;initialize();*count=max>0;if(max>0)out[0]=local;return 0;}
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
static uint32_t existence(unsigned char *out,const Uid *uid){if(!out||!uid)return 0x7c67;initialize();*out=same(uid);return 0;}
static uint32_t nickname(char *out,const Uid *uid){initialize();if(!out||!same(uid))return 0x7c67;memset(out,0,33);memcpy(out,"Local",5);return 0;}
#else
#if defined(GAME_KIRBY)
static uint32_t existence(unsigned char *out,const Uid *uid){if(!out||!uid)return 0x7c67;initialize();*out=same(uid);return 0;}
static uint32_t nickname(char *out,const Uid *uid){initialize();if(!out||!same(uid))return 0x7c67;memset(out,0,33);memcpy(out,"Local",5);return 0;}
static int query_play_stats_uid(void *out, const void *uid, const uint64_t *app_id, int count) {
    (void)uid; (void)app_id;
    if (out && count > 0) memset(out, 0, (size_t)count * 16);
    return count > 0 ? count : 0;
}
static int query_play_stats(void *out, const uint64_t *app_id, int count) {
    (void)app_id;
    if (out && count > 0) memset(out, 0, (size_t)count * 16);
    return count > 0 ? count : 0;
}
#else
static uint32_t existence(unsigned char *out,const Uid *uid){if(!out||!uid)return 0x7c67;initialize();lock_acquire();*out=user_of(uid)!=NULL;lock_release();return 0;}
static uint32_t nickname(char *out,const Uid *uid){initialize();if(!out||!uid)return 0x7c67;lock_acquire();const RuntimeUser *u=user_of(uid);if(u){memset(out,0,ACCOUNT_NICKNAME_BYTES);memcpy(out,u->name,strlen(u->name));}lock_release();return u?0:0x7c67;}
#endif
#endif
#endif
#endif
void runtime_account_uid(uint64_t out[2]){initialize();out[0]=local.lo;out[1]=local.hi;}
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#if defined(GAME_BOTW) || defined(WONDER_V121)
/* SDK 7 (Breath of the Wild 1.6.0, botw.md) opens the preselected user with the aborting variant and lists the users. */
static void open_preselected(UserHandle *out){if(!preselected(out))runtime_fail("open preselected user");}
static uint32_t list_users(int *count,Uid *out,int max){initialize();if(!count||(max>0&&!out))return 0x7c67;*count=0;if(max>0){out[0]=local;*count=1;}return 0;}
/* SDK 20.5 (1.9.0) and Super Mario Bros. Wonder 1.2.1 take the users the system opened at launch instead: the one local user. */
static uint32_t pop_open_users(int *count,UserHandle *out,int max){if(!count||(max>0&&!out))return 0x7c67;*count=0;if(max>0){open_preselected(&out[0]);*count=1;}return 0;}
#endif
#elif defined(GAME_LM3) || defined(GAME_ORI)
/* SDK 7.3.2 user enumeration and selection: one local user, selected without the applet. */
static uint32_t user_count(int *out){if(!out)return 0x7c67;initialize();*out=1;return 0;}
static uint32_t list_users(int *count,Uid *out,int max){if(!count||(max>0&&!out))return 0x7c67;initialize();*count=max>0;if(max>0)out[0]=local;return 0;}
static uint32_t last_opened(Uid *out){if(!out)return 0x7c67;initialize();*out=local;return 0;}
static uint32_t open_user(UserHandle *out,const Uid *uid){if(!out||!same(uid))return 0x7c67;return preselected(out)?0:0x7c67;}
static uint32_t select_user(Uid *out,const void *settings){(void)settings;return last_opened(out);}
#elif defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_XC3)
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
/* SDK 7 (Breath of the Wild 1.6.0, botw.md) opens the preselected user with the aborting variant and lists the users. */
static void open_preselected(UserHandle *out){if(!preselected(out))runtime_fail("open preselected user");}
static uint32_t list_users(int *count,Uid *out,int max){initialize();if(!count||(max>0&&!out))return 0x7c67;*count=0;if(max>0){out[0]=local;*count=1;}return 0;}
/* Super Mario Odyssey 1.4.1 asks for the last opened user right after nnMain's start (main+0x74c0e4); the SDK's own
   version reads the account service object the host never creates. The one local user is always the last opened. */
static uint32_t last_opened(Uid *out){initialize();if(!out)return 0x7c67;*out=local;return 0;}
/* SDK 20.5 (1.9.0) takes the users the system opened at launch instead: the one local user. */
static uint32_t pop_open_users(int *count,UserHandle *out,int max){if(!count||(max>0&&!out))return 0x7c67;*count=0;if(max>0){open_preselected(&out[0]);*count=1;}return 0;}
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_KIRBY)
#else

/* ---------- the settings panel's User page (runtime/users.h) ---------- */
int runtime_users_get(RuntimeUser *out,int max){
 initialize();if(!out||max<0)return 0;
 lock_acquire();int n=0;for(int i=0;i<usersCount&&n<max;i++)out[n++]=users[i];lock_release();return n;
}
int runtime_users_active(RuntimeUser *out){   /* the user this run opened with (local), not the next launch's */
 initialize();if(!out)return -1;
 lock_acquire();const RuntimeUser *u=user_of(&local);if(u)*out=*u;lock_release();return u?0:-1;
}
int runtime_users_next(RuntimeUser *out){
 initialize();if(!out)return -1;
 lock_acquire();*out=users[usersActive];lock_release();return 0;
}
int runtime_users_add(const char *name){
 initialize();if(!name)return -1;
 lock_acquire();
 if(externalSaveMode){lock_release();return -1;}
 RuntimeUser *u=&users[usersCount];
 if(usersCount>=RUNTIME_USERS_MAX||!clean_name(u->name,name)){lock_release();return -1;}
 Uid uid;do{arc4random_buf(&uid,sizeof uid);}while((!uid.lo&&!uid.hi)||user_of(&uid));
 u->lo=uid.lo;u->hi=uid.hi;usersCount++;
 users_file_save();
 lock_release();
 fprintf(stderr,"[totk] local user \"%s\" added (%d of %d)\n",u->name,usersCount,RUNTIME_USERS_MAX);
 return usersCount-1;
}
int runtime_users_choose(int index){
 initialize();
 lock_acquire();
 if(externalSaveMode||index<0||index>=usersCount){lock_release();return -1;}
 if(index!=usersActive){usersActive=index;users_file_save();}
 lock_release();
 return 0;
}

#if defined(GAME_MK8DX) || defined(GAME_W3) || defined(GAME_ACNH) || defined(GAME_JAMBOREE) || defined(GAME_CP77)
/* Mario Kart 8 Deluxe (SDK 4.4), The Witcher 3 and Animal Crossing open a user by its id (OpenUser): only the user the
   game plays as can be opened. */
static uint32_t open_user(UserHandle *out,const Uid *uid){if(!out||!uid)return 0x7c67;initialize();lock_acquire();int mine=uid->lo==local.lo&&uid->hi==local.hi;lock_release();return mine&&preselected(out)?0:0x7c67;}
#endif
#if defined(GAME_CP77)
static uint32_t show_user_selector(Uid *out,const void *settings){(void)settings;if(!out)return 0x7c67;initialize();lock_acquire();*out=local;lock_release();fprintf(stderr,"[totk] account: ShowUserSelector -> local user %016llx%016llx\n",(unsigned long long)out->hi,(unsigned long long)out->lo);return 0;}
static uint32_t show_user_selector_default(Uid *out){return show_user_selector(out,NULL);}
static uint32_t cp77_user_count(int *out){if(!out)return 0x7c67;initialize();lock_acquire();*out=usersCount?usersCount:1;lock_release();return 0;}
static uint32_t cp77_list_all_users(int *count,Uid *out,int capacity){if(!count||capacity<0||(capacity>0&&!out))return 0x7c67;initialize();lock_acquire();*count=0;if(capacity>0){out[0]=local;*count=1;}lock_release();return 0;}
#endif
#if defined(GAME_BOTW) || defined(GAME_BOTW2) || defined(GAME_MK8DX) || defined(GAME_JAMBOREE)
/* SDK 7 (Breath of the Wild 1.6.0, botw.md) opens the preselected user with the aborting variant and lists the users.
   A launched game plays as the one preselected user, so the list answers with that one, however many users the Mac has.
   SDK 4.4 (Mario Kart 8 Deluxe, games/mk8dx) does the same, and opens a listed user by its id (OpenUser): only the user
   the game plays as can be opened. */
static void open_preselected(UserHandle *out){if(!preselected(out))runtime_fail("open preselected user");}
static uint32_t list_users(int *count,Uid *out,int max){initialize();if(!count||(max>0&&!out))return 0x7c67;*count=0;if(max>0){out[0]=local;*count=1;}return 0;}
/* SDK 20.5 (1.9.0) takes the users the system opened at launch instead: the one preselected user. */
static uint32_t pop_open_users(int *count,UserHandle *out,int max){if(!count||(max>0&&!out))return 0x7c67;*count=0;if(max>0){open_preselected(&out[0]);*count=1;}return 0;}
#endif
/* The last opened user: the local user (Donkey Kong Bananza; Super Mario Odyssey in seedds/nxnative hle_account.c, MIT). No
   Nintendo Account is linked and no network service account exists on the host: those fail, and the game takes its offline
   path. */
static uint32_t last_opened(Uid *out){if(!out)return 0x7c67;initialize();lock_acquire();*out=local;lock_release();return 0;}
static uint32_t no_nintendo_account(void){return 0x7c67;}
#ifdef GAME_ARK
/* The SDK body loads a service pointer out of the user handle and faults when that pointer is null
   (ARK main menu, sdk+0x1a7a44, fault address 1). There is no network service account. */
static uint32_t nsa_available(bool *out, const void *handle){(void)handle; if(out)*out=false; return 0;}
#endif
/* The users open since launch: the local user (SDK 20, Pokemon Pokopia). The network service account and its license: none,
   so the async calls fail at once (their event is signalled) and the game stays offline. */
static uint32_t list_open_users(int *count,Uid *out,int n){if(!count)return 0x7c67;initialize();lock_acquire();*count=0;if(n>0&&out){out[0]=local;*count=1;}lock_release();return 0;}
static void async_noop(void *self){(void)self;}
static uint32_t async_event(void *self,void *event){(void)self;if(!event)return 0x7c67;hle_bind_system_event(event,0);hle_signal_system_event(event);return 0;}
static uint32_t license_kind(void *self){(void)self;return 0;}
#if defined(GAME_ACNH)
/* Animal Crossing 3.0.1 also opens the user by its Uid, lists the users who may play online, asks about play
   statistics and the online licence (reported in play, PR #1305: unhandled calls went to the account service, which
   this host does not run). The user this run opened with is the one it opens; the User page chooses the next
   launch's. Its profile picture: runtime/system_applets.c. */
static uint32_t user_count(int *out){if(!out)return 0x7c67;initialize();lock_acquire();*out=usersCount;lock_release();return 0;}
static uint32_t list_all_users(int *count,Uid *out,int capacity){
 if(!count||capacity<0||(capacity>0&&!out))return 0x7c67;
 initialize();lock_acquire();int n=0;while(n<capacity&&n<usersCount){out[n].lo=users[n].lo;out[n].hi=users[n].hi;n++;}*count=n;lock_release();return 0;
}
static uint32_t promote_qualification(const Uid *uid){initialize();return same(uid)?0:0x7c67;}
/* The "Nintendo Switch Online is required" dialog: there is no online service here; as if the player closed it. */
static uint32_t show_license_requirements(const UserHandle *handle){(void)handle;fprintf(stderr,"[totk] account: online licence dialog requested; there is no online service here\n");return 0;}
static int query_play_stats_uid(void *out,const void *uid,const uint64_t *app_id,int count){
 (void)uid;(void)app_id;if(out&&count>0)memset(out,0,(size_t)count*16);return count>0?count:0;
}
static int query_play_stats(void *out,const uint64_t *app_id,int count){
 (void)app_id;if(out&&count>0)memset(out,0,(size_t)count*16);return count>0?count:0;
}
#endif
#if defined(GAME_ODYSSEY) || defined(GAME_ACNH) || defined(GAME_HWDEX)
/* Super Mario Odyssey and Animal Crossing open the preselected user with the Result-returning variant after
   Initialize; the SDK's own variant expects Switch account state this host does not keep.
   Hyrule Warriors: Definitive Edition (SDK 3.5.1, games/hwdex) is the same case, and its own code says why: its
   nn::account::OpenPreselectedUser (sdk+0xabed8, 184 bytes) reads the preselected Uid out of its account-state block
   at 0x933530/0x933538 and, finding both halves zero -- nothing fills them without the account service this host does
   not run -- branches to +0xabf78 and aborts (that abort's return address, 0xabf90, is the first byte of CloseUser,
   which is why a frame walk blames CloseUser for it). Its success path returns a Result in w0 and stores the Uid at
   the handle's +0 and +8 with an account object pointer at +0x10, so the Result-returning variant is the right one.
   Nothing in this game dereferences that +0x10: main imports exactly three account symbols -- Initialize,
   OpenPreselectedUser and GetUserId -- and the last is answered here too, so the handle only ever travels between
   this file's own functions, where it is {Uid, token}. */
static uint32_t open_preselected_result(UserHandle *out){return preselected(out)?0:0x7c67;}
#endif
#endif
#endif
#endif
#endif
#ifdef GAME_SPLR
/* SDK 21 (Splatoon Raiders): asks whether the user has a Nintendo network account before opening any session. The host is
   offline: no. Unlike the token calls above this one writes its answer and returns a Result; the SDK's own reads account
   state the host never made and faulted (sdk+0x1add68) before this override. */
static uint32_t network_account_available(uint8_t *out,const UserHandle *h){(void)h;if(out)*out=0;return 0;}
#endif
void *runtime_account_override(const char *name){
#if defined(GAME_MVDK) || defined(GAME_WONDER)
 static const struct{const char *name;void *fn;} entries[]={
 {"_ZN2nn7account10InitializeEv",initialize},{"_ZN2nn7account22TryOpenPreselectedUserEPNS0_10UserHandleE",preselected},
 {"_ZN2nn7account9CloseUserERKNS0_10UserHandleE",close_user},{"_ZN2nn7account9GetUserIdEPNS0_3UidERKNS0_10UserHandleE",user_id},
 {"_ZN2nn7account16GetUserExistenceEPbRKNS0_3UidE",existence},{"_ZN2nn7account11GetNicknameEPNS0_8NicknameERKNS0_3UidE",nickname},
 {"_ZN2nn7account18ListQualifiedUsersEPiPNS0_3UidEi",qualified_users},{"_ZN2nn7account12GetUserCountEPi",user_count},
 {"_ZN2nn7account8OpenUserEPNS0_10UserHandleERKNS0_3UidE",open_user},{"_ZN2nn7account16ShowUserSelectorEPNS0_3UidERKNS0_21UserSelectionSettingsE",select_user},
 {"_ZN2nn7account32IsNetworkServiceAccountAvailableEPbRKNS0_10UserHandleE",nsa_available},
 {"_ZN2nn7account16LoadProfileImageEPmPvmRKNS0_3UidE",profile_image},
 {"_ZN2nn7account36EnsureNetworkServiceAccountAvailableERKNS0_10UserHandleE",nsa_unavailable},
 {"_ZN2nn7account26GetNetworkServiceAccountIdEPNS0_23NetworkServiceAccountIdERKNS0_10UserHandleE",nsa_unavailable},
 {"_ZN2nn7account44EnsureNetworkServiceAccountIdTokenCacheAsyncEPNS0_12AsyncContextERKNS0_10UserHandleE",nsa_unavailable},
 {"_ZN2nn7account37LoadNetworkServiceAccountIdTokenCacheEPmPcmRKNS0_10UserHandleE",nsa_unavailable}
#if defined(GAME_BOTW) || defined(WONDER_V121)
 ,{"_ZN2nn7account19OpenPreselectedUserEPNS0_10UserHandleE",open_preselected},{"_ZN2nn7account12ListAllUsersEPiPNS0_3UidEi",list_users}
 ,{"_ZN2nn7account12PopOpenUsersEPiPNS0_10UserHandleEi",pop_open_users}
#endif
 };
#elif defined(GAME_LM3) || defined(GAME_ORI)
 static const struct{const char *name;void *fn;} entries[]={
 {"_ZN2nn7account10InitializeEv",initialize},{"_ZN2nn7account22TryOpenPreselectedUserEPNS0_10UserHandleE",preselected},
 {"_ZN2nn7account9CloseUserERKNS0_10UserHandleE",close_user},{"_ZN2nn7account9GetUserIdEPNS0_3UidERKNS0_10UserHandleE",user_id},
 {"_ZN2nn7account16GetUserExistenceEPbRKNS0_3UidE",existence},{"_ZN2nn7account11GetNicknameEPNS0_8NicknameERKNS0_3UidE",nickname},
 {"_ZN2nn7account12GetUserCountEPi",user_count},{"_ZN2nn7account12ListAllUsersEPiPNS0_3UidEi",list_users},
 {"_ZN2nn7account17GetLastOpenedUserEPNS0_3UidE",last_opened},{"_ZN2nn7account8OpenUserEPNS0_10UserHandleERKNS0_3UidE",open_user},
 {"_ZN2nn7account16ShowUserSelectorEPNS0_3UidERKNS0_21UserSelectionSettingsE",select_user}};
#elif defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
 static const struct{const char *name;void *fn;} entries[]={
 {"_ZN2nn7account10InitializeEv",initialize},{"_ZN2nn7account22TryOpenPreselectedUserEPNS0_10UserHandleE",preselected},
 {"_ZN2nn7account9CloseUserERKNS0_10UserHandleE",close_user},{"_ZN2nn7account9GetUserIdEPNS0_3UidERKNS0_10UserHandleE",user_id},
 {"_ZN2nn7account16GetUserExistenceEPbRKNS0_3UidE",existence},{"_ZN2nn7account11GetNicknameEPNS0_8NicknameERKNS0_3UidE",nickname}};
#else
#if defined(GAME_OT0)
 static const struct{const char *name;void *fn;} entries[]={
 {"_ZN2nn7account10InitializeEv",initialize},{"_ZN2nn7account22TryOpenPreselectedUserEPNS0_10UserHandleE",preselected},
 {"_ZN2nn7account9CloseUserERKNS0_10UserHandleE",close_user},{"_ZN2nn7account9GetUserIdEPNS0_3UidERKNS0_10UserHandleE",user_id},
 {"_ZN2nn7account16GetUserExistenceEPbRKNS0_3UidE",existence},{"_ZN2nn7account11GetNicknameEPNS0_8NicknameERKNS0_3UidE",nickname}};
#elif defined(GAME_PSV) || defined(GAME_XC3)
 static const struct{const char *name;void *fn;} entries[]={
 {"_ZN2nn7account10InitializeEv",initialize},{"_ZN2nn7account22TryOpenPreselectedUserEPNS0_10UserHandleE",preselected},
 {"_ZN2nn7account9CloseUserERKNS0_10UserHandleE",close_user},{"_ZN2nn7account9GetUserIdEPNS0_3UidERKNS0_10UserHandleE",user_id},
 {"_ZN2nn7account16GetUserExistenceEPbRKNS0_3UidE",existence},{"_ZN2nn7account11GetNicknameEPNS0_8NicknameERKNS0_3UidE",nickname},
 {"_ZN2nn7account12ListAllUsersEPiPNS0_3UidEi",list_all_users}};
#elif defined(GAME_PLA)
 static const struct{const char *name;void *fn;} entries[]={
 {"_ZN2nn7account10InitializeEv",initialize},{"_ZN2nn7account22TryOpenPreselectedUserEPNS0_10UserHandleE",preselected},
 {"_ZN2nn7account19OpenPreselectedUserEPNS0_10UserHandleE",open_preselected}, {"_ZN2nn7account9CloseUserERKNS0_10UserHandleE",close_user},{"_ZN2nn7account9GetUserIdEPNS0_3UidERKNS0_10UserHandleE",user_id},
 {"_ZN2nn7account16GetUserExistenceEPbRKNS0_3UidE",existence},{"_ZN2nn7account11GetNicknameEPNS0_8NicknameERKNS0_3UidE",nickname}};
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
 static const struct{const char *name;void *fn;} entries[]={
 {"_ZN2nn7account10InitializeEv",initialize},{"_ZN2nn7account22TryOpenPreselectedUserEPNS0_10UserHandleE",preselected},
 {"_ZN2nn7account9CloseUserERKNS0_10UserHandleE",close_user},{"_ZN2nn7account9GetUserIdEPNS0_3UidERKNS0_10UserHandleE",user_id},
 {"_ZN2nn7account16GetUserExistenceEPbRKNS0_3UidE",existence},{"_ZN2nn7account11GetNicknameEPNS0_8NicknameERKNS0_3UidE",nickname}
 ,{"_ZN2nn7account19OpenPreselectedUserEPNS0_10UserHandleE",open_preselected},{"_ZN2nn7account12ListAllUsersEPiPNS0_3UidEi",list_users}
 ,{"_ZN2nn7account17GetLastOpenedUserEPNS0_3UidE",last_opened}
 ,{"_ZN2nn7account12PopOpenUsersEPiPNS0_10UserHandleEi",pop_open_users}
 };
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
 static const struct{const char *name;void *fn;} entries[]={
 {"_ZN2nn7account10InitializeEv",initialize},{"_ZN2nn7account22TryOpenPreselectedUserEPNS0_10UserHandleE",preselected},
 {"_ZN2nn7account9CloseUserERKNS0_10UserHandleE",close_user},{"_ZN2nn7account9GetUserIdEPNS0_3UidERKNS0_10UserHandleE",user_id},
 {"_ZN2nn7account16GetUserExistenceEPbRKNS0_3UidE",existence},{"_ZN2nn7account11GetNicknameEPNS0_8NicknameERKNS0_3UidE",nickname}};
#elif defined(GAME_ALC)
 static const struct{const char *name;void *fn;} entries[]={
 {"_ZN2nn7account10InitializeEv",initialize},{"_ZN2nn7account22TryOpenPreselectedUserEPNS0_10UserHandleE",preselected},
 {"_ZN2nn7account19OpenPreselectedUserEPNS0_10UserHandleE",open_preselected},
 {"_ZN2nn7account9CloseUserERKNS0_10UserHandleE",close_user},{"_ZN2nn7account9GetUserIdEPNS0_3UidERKNS0_10UserHandleE",user_id},
 {"_ZN2nn7account16GetUserExistenceEPbRKNS0_3UidE",existence},{"_ZN2nn7account11GetNicknameEPNS0_8NicknameERKNS0_3UidE",nickname}};
#else
#if defined(GAME_KIRBY)
 static const struct{const char *name;void *fn;} entries[]={
 {"_ZN2nn7account10InitializeEv",initialize},{"_ZN2nn7account22TryOpenPreselectedUserEPNS0_10UserHandleE",preselected},
 {"_ZN2nn7account19OpenPreselectedUserEPNS0_10UserHandleE",open_preselected},
 {"_ZN2nn7account17GetLastOpenedUserEPNS0_3UidE",last_opened_user},
 {"_ZN2nn7account9CloseUserERKNS0_10UserHandleE",close_user},{"_ZN2nn7account9GetUserIdEPNS0_3UidERKNS0_10UserHandleE",user_id},
 {"_ZN2nn7account16GetUserExistenceEPbRKNS0_3UidE",existence},{"_ZN2nn7account11GetNicknameEPNS0_8NicknameERKNS0_3UidE",nickname},
 {"_ZN2nn3pdm30QueryApplicationPlayStatisticsEPNS0_25ApplicationPlayStatisticsERKNS_7account3UidEPKNS_13ApplicationIdEi",query_play_stats_uid},
 {"_ZN2nn3pdm30QueryApplicationPlayStatisticsEPNS0_25ApplicationPlayStatisticsEPKNS_13ApplicationIdEi",query_play_stats}};
#else
#ifdef GAME_ODYSSEY
/* Super Mario Odyssey (games/odyssey, linked here since 2026-11-17) keeps the entries its single-user account.c had: its SDK
   is statically linked, so every entry below replaces game code, and the network-service and AsyncContext ones the other
   games need were never tried in it. */
 static const struct{const char *name;void *fn;} entries[]={
 {"_ZN2nn7account10InitializeEv",initialize},{"_ZN2nn7account22TryOpenPreselectedUserEPNS0_10UserHandleE",preselected},
 {"_ZN2nn7account19OpenPreselectedUserEPNS0_10UserHandleE",open_preselected_result},
 {"_ZN2nn7account17GetLastOpenedUserEPNS0_3UidE",last_opened},
 {"_ZN2nn7account9CloseUserERKNS0_10UserHandleE",close_user},{"_ZN2nn7account9GetUserIdEPNS0_3UidERKNS0_10UserHandleE",user_id},
 {"_ZN2nn7account16GetUserExistenceEPbRKNS0_3UidE",existence},{"_ZN2nn7account11GetNicknameEPNS0_8NicknameERKNS0_3UidE",nickname}};
 (void)list_open_users;(void)no_nintendo_account;(void)async_noop;(void)async_event;(void)license_kind;
#else
 static const struct{const char *name;void *fn;} entries[]={
#if defined(GAME_JAMBOREE)
 {"_ZN2nn7account18ListQualifiedUsersEPiPNS0_3UidEi",list_users},
 {"_ZN2nn7account16ShowUserSelectorEPNS0_3UidERKNS0_21UserSelectionSettingsE",select_user},
 {"_ZN2nn7account32IsNetworkServiceAccountAvailableEPbRKNS0_10UserHandleE",nsa_available},
 {"_ZN2nn7account16LoadProfileImageEPmPvmRKNS0_3UidE",profile_image},
#endif
 {"_ZN2nn7account10InitializeEv",initialize},{"_ZN2nn7account22TryOpenPreselectedUserEPNS0_10UserHandleE",preselected},
 {"_ZN2nn7account9CloseUserERKNS0_10UserHandleE",close_user},{"_ZN2nn7account9GetUserIdEPNS0_3UidERKNS0_10UserHandleE",user_id},
 {"_ZN2nn7account16GetUserExistenceEPbRKNS0_3UidE",existence},{"_ZN2nn7account17GetLastOpenedUserEPNS0_3UidE",last_opened},{"_ZN2nn7account13ListOpenUsersEPiPNS0_3UidEi",list_open_users},
 {"_ZN2nn7account26GetNetworkServiceAccountIdEPNS0_23NetworkServiceAccountIdERKNS0_10UserHandleE",no_nintendo_account},
 {"_ZN2nn7account37LoadNetworkServiceAccountIdTokenCacheEPmPcmRKNS0_10UserHandleE",no_nintendo_account},
#if defined(GAME_ACNH)
 {"_ZN2nn7account40ShowLicenseRequirementsForNetworkServiceERKNS0_10UserHandleE",show_license_requirements},
#else
 {"_ZN2nn7account40ShowLicenseRequirementsForNetworkServiceERKNS0_10UserHandleE",no_nintendo_account},
#endif
 {"_ZN2nn7account44EnsureNetworkServiceAccountIdTokenCacheAsyncEPNS0_12AsyncContextERKNS0_10UserHandleE",no_nintendo_account},
 {"_ZN2nn7account34LoadNetworkServiceLicenseInfoAsyncEPNS0_37AsyncNetworkServiceLicenseInfoContextERKNS0_10UserHandleE",no_nintendo_account},
 {"_ZN2nn7account12AsyncContextC1Ev",async_noop},{"_ZN2nn7account12AsyncContextD1Ev",async_noop},{"_ZN2nn7account12AsyncContextD2Ev",async_noop},
 {"_ZN2nn7account12AsyncContext14GetSystemEventEPNS_2os11SystemEventE",async_event},{"_ZN2nn7account12AsyncContext9GetResultEv",no_nintendo_account},
 {"_ZN2nn7account37AsyncNetworkServiceLicenseInfoContextC1Ev",async_noop},
 {"_ZN2nn7account37AsyncNetworkServiceLicenseInfoContext28GetNetworkServiceLicenseKindEv",license_kind},
 {"_ZN2nn7account29LoadCachedNintendoAccountInfoEPNS0_25CachedNintendoAccountInfoERKNS0_10UserHandleEPvm",no_nintendo_account},
#ifdef GAME_ARK
 {"_ZN2nn7account32IsNetworkServiceAccountAvailableEPbRKNS0_10UserHandleE",nsa_available},
#endif
#ifdef GAME_SPLR
 {"_ZN2nn7account32IsNetworkServiceAccountAvailableEPbRKNS0_10UserHandleE",network_account_available},
#endif
 {"_ZN2nn7account36EnsureNetworkServiceAccountAvailableERKNS0_10UserHandleE",no_nintendo_account},{"_ZN2nn7account11GetNicknameEPNS0_8NicknameERKNS0_3UidE",nickname}
#if defined(GAME_BOTW) || defined(GAME_BOTW2) || defined(GAME_MK8DX) || defined(GAME_JAMBOREE)
 ,{"_ZN2nn7account19OpenPreselectedUserEPNS0_10UserHandleE",open_preselected},{"_ZN2nn7account12ListAllUsersEPiPNS0_3UidEi",list_users}
 ,{"_ZN2nn7account12PopOpenUsersEPiPNS0_10UserHandleEi",pop_open_users}
#endif
#if defined(GAME_MK8DX) || defined(GAME_W3) || defined(GAME_ACNH) || defined(GAME_JAMBOREE) || defined(GAME_CP77)   /* The Witcher 3 opens the user it was given (main+0x1619ac) */
 ,{"_ZN2nn7account8OpenUserEPNS0_10UserHandleERKNS0_3UidE",open_user}
#endif
#if defined(GAME_CP77)
 ,{"_ZN2nn7account16ShowUserSelectorEPNS0_3UidERKNS0_21UserSelectionSettingsE",show_user_selector}
 ,{"_ZN2nn7account16ShowUserSelectorEPNS0_3UidE",show_user_selector_default}
 ,{"_ZN2nn7account12GetUserCountEPi",cp77_user_count}
 ,{"_ZN2nn7account12ListAllUsersEPiPNS0_3UidEi",cp77_list_all_users}
 ,{"_ZN2nn7account18ListQualifiedUsersEPiPNS0_3UidEi",cp77_list_all_users}
#endif
#if defined(GAME_HWDEX)   /* SDK 3.5.1 (games/hwdex): the Result-returning variant, for the reason above */
 ,{"_ZN2nn7account19OpenPreselectedUserEPNS0_10UserHandleE",open_preselected_result}
#endif
#if defined(GAME_ACNH)
 ,{"_ZN2nn7account12GetUserCountEPi",user_count},{"_ZN2nn7account12ListAllUsersEPiPNS0_3UidEi",list_all_users}
 ,{"_ZN2nn7account18ListQualifiedUsersEPiPNS0_3UidEi",list_all_users}
 ,{"_ZN2nn7account20PromoteQualificationERKNS0_3UidE",promote_qualification}
 ,{"_ZN2nn7account19OpenPreselectedUserEPNS0_10UserHandleE",open_preselected_result}
 ,{"_ZN2nn3pdm30QueryApplicationPlayStatisticsEPNS0_25ApplicationPlayStatisticsERKNS_7account3UidEPKNS_13ApplicationIdEi",query_play_stats_uid}
 ,{"_ZN2nn3pdm30QueryApplicationPlayStatisticsEPNS0_25ApplicationPlayStatisticsEPKNS_13ApplicationIdEi",query_play_stats}
#endif
 };
#endif
#endif
#endif
#endif
#endif
 for(unsigned i=0;i<sizeof(entries)/sizeof(*entries);i++)if(!strcmp(name,entries[i].name))return entries[i].fn;return NULL;
}
