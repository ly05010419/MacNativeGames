#if defined(GAME_MVDK)
/* nn::pl shared fonts: the verified system BFTTF files laid out back to back as in the pl shared memory.
   GetSharedFontAddress points at each file's BFTTF header: games hand it to nn::fontll::ScalableFontEngineHelper::Decode,
   which checks the header's magic, decrypts the body in place and returns the font 8 bytes further on (Super Mario Bros.
   Wonder's button icons come from the Nintendo Extension font this way). The size is the decoded font size. */
#include "runtime.h"
#include "shared_fonts_config.h"
#include <CommonCrypto/CommonDigest.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct{const char *path;uint64_t file_bytes,font_bytes;const char *sha256;} FontRow;
static const FontRow rows[SHARED_FONT_COUNT]={SHARED_FONT_ROWS};
static uint8_t *region;static uint64_t offsets[SHARED_FONT_COUNT];
static pthread_once_t once=PTHREAD_ONCE_INIT;
static void need(int c,const char *m){if(!c)runtime_fail(m);}
static void load(void){
 uint64_t total=0;for(int i=0;i<SHARED_FONT_COUNT;i++)total+=rows[i].file_bytes;
 region=malloc(total);need(region!=NULL,"shared font memory");
 uint64_t at=0;
 for(int i=0;i<SHARED_FONT_COUNT;i++){
  /* TOTK_SHARED_FONTS=<dir>: the same verified files in another directory (iOS: copied into the app's Documents). */
  char path[4096];const char *dir=getenv("TOTK_SHARED_FONTS"),*base=strrchr(rows[i].path,'/');
  if(dir)need(snprintf(path,sizeof path,"%s/%s",dir,base?base+1:rows[i].path)<(int)sizeof path,"shared font path");
  FILE *f=fopen(dir?path:rows[i].path,"rb");need(f!=NULL,"open shared font");
  need(fread(region+at,1,rows[i].file_bytes,f)==rows[i].file_bytes&&fgetc(f)==EOF,"shared font size");fclose(f);
  uint8_t d[32];char hex[65];CC_SHA256(region+at,(CC_LONG)rows[i].file_bytes,d);for(int k=0;k<32;k++)snprintf(hex+k*2,3,"%02x",d[k]);
  need(!strcmp(hex,rows[i].sha256),"shared font integrity mismatch");
  offsets[i]=at;at+=rows[i].file_bytes;
 }
 fprintf(stderr,"[totk] shared fonts loaded: %d fonts, %llu bytes\n",SHARED_FONT_COUNT,(unsigned long long)total);
}
static int valid(int type){if(type<0||type>=SHARED_FONT_COUNT)runtime_fail("invalid shared font type");pthread_once(&once,load);return type;}
static int load_state(int type){valid(type);return 1;}   /* SharedFontLoadState_Loaded */
static const void *address(int type){return region+offsets[valid(type)];}
static size_t size(int type){return (size_t)rows[valid(type)].font_bytes;}
#ifdef GAME_BOTW
/* SDK 7 (Breath of the Wild 1.6.0, botw.md): it asks for each font to be loaded before reading it; the fonts are loaded at
   startup. 1.6.0 also asks whether Labo VR mode is on: never on a Mac. */
static void request_load(int type){(void)type;}
static unsigned char vr_mode(void){return 0;}
static void vr_mode_change(void){fprintf(stderr,"[botw] Labo VR mode is not available\n");}
/* 1.9.0 asks whether it runs on a Switch 2 ("Ounce"): no, it gets the original Switch's paths. */
static unsigned char running_on_ounce(void){return 0;}
#endif
void *runtime_font_override(const char *name){
 static const struct{const char *name;void *fn;} entries[]={
  {"_ZN2nn2pl22GetSharedFontLoadStateENS0_14SharedFontTypeE",load_state},
  {"_ZN2nn2pl20GetSharedFontAddressENS0_14SharedFontTypeE",address},
  {"_ZN2nn2pl17GetSharedFontSizeENS0_14SharedFontTypeE",size}
#ifdef GAME_BOTW
  ,{"_ZN2nn2pl21RequestSharedFontLoadENS0_14SharedFontTypeE",request_load},{"_ZN2nn2pl8IsVrModeEv",vr_mode},
  {"_ZN2nn2pl11BeginVrModeEv",vr_mode_change},{"_ZN2nn2pl9EndVrModeEv",vr_mode_change},
  {"_ZN2nn2pl16IsRunningOnOunceEv",running_on_ounce}
#endif
  };
 for(unsigned i=0;i<sizeof(entries)/sizeof(*entries);i++)if(!strcmp(name,entries[i].name))return entries[i].fn;return NULL;
}
#elif defined(GAME_LM3) || defined(GAME_ORI)
/* nn::pl shared fonts: the verified system BFTTF files laid out back to back as in the pl shared memory.
   GetSharedFontAddress points 8 bytes past each file start (after the BFTTF header), as the SDK adds the
   service-provided offset to the shared memory base; the size is the decoded font size. */
#include "runtime.h"
#include "shared_fonts_config.h"
#include <CommonCrypto/CommonDigest.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct{const char *path;uint64_t file_bytes,font_bytes;const char *sha256;} FontRow;
static const FontRow rows[SHARED_FONT_COUNT]={SHARED_FONT_ROWS};
static uint8_t *region;static uint64_t offsets[SHARED_FONT_COUNT];
static pthread_once_t once=PTHREAD_ONCE_INIT;
static void need(int c,const char *m){if(!c)runtime_fail(m);}
static void load(void){
 uint64_t total=0;for(int i=0;i<SHARED_FONT_COUNT;i++)total+=rows[i].file_bytes;
 region=malloc(total);need(region!=NULL,"shared font memory");
 uint64_t at=0;
 for(int i=0;i<SHARED_FONT_COUNT;i++){
  /* TOTK_SHARED_FONTS=<dir>: the same verified files in another directory (iOS: copied into the app's Documents). */
  char path[4096];const char *dir=getenv("TOTK_SHARED_FONTS"),*base=strrchr(rows[i].path,'/');
  if(dir)need(snprintf(path,sizeof path,"%s/%s",dir,base?base+1:rows[i].path)<(int)sizeof path,"shared font path");
  FILE *f=fopen(dir?path:rows[i].path,"rb");need(f!=NULL,"open shared font");
  need(fread(region+at,1,rows[i].file_bytes,f)==rows[i].file_bytes&&fgetc(f)==EOF,"shared font size");fclose(f);
  uint8_t d[32];char hex[65];CC_SHA256(region+at,(CC_LONG)rows[i].file_bytes,d);for(int k=0;k<32;k++)snprintf(hex+k*2,3,"%02x",d[k]);
  need(!strcmp(hex,rows[i].sha256),"shared font integrity mismatch");
  offsets[i]=at+8;at+=rows[i].file_bytes;
 }
 fprintf(stderr,"[totk] shared fonts loaded: %d fonts, %llu bytes\n",SHARED_FONT_COUNT,(unsigned long long)total);
}
static int valid(int type){if(type<0||type>=SHARED_FONT_COUNT)runtime_fail("invalid shared font type");pthread_once(&once,load);return type;}
static int load_state(int type){valid(type);return 1;}   /* SharedFontLoadState_Loaded */
static const void *address(int type){return region+offsets[valid(type)];}
static size_t size(int type){return (size_t)rows[valid(type)].font_bytes;}
void *runtime_font_override(const char *name){
 static const struct{const char *name;void *fn;} entries[]={
  {"_ZN2nn2pl22GetSharedFontLoadStateENS0_14SharedFontTypeE",load_state},
  {"_ZN2nn2pl20GetSharedFontAddressENS0_14SharedFontTypeE",address},
  {"_ZN2nn2pl17GetSharedFontSizeENS0_14SharedFontTypeE",size}};
 for(unsigned i=0;i<sizeof(entries)/sizeof(*entries);i++)if(!strcmp(name,entries[i].name))return entries[i].fn;return NULL;
}
#elif defined(GAME_TOMODACHI)
/* nn::pl shared fonts: the verified system BFTTF files laid out back to back as in the pl shared memory.
   GetSharedFontAddress points 8 bytes past each file start (after the BFTTF header), as the SDK adds the
   service-provided offset to the shared memory base; the size is the decoded font size. */
#include "runtime.h"
#include "shared_fonts_config.h"
#include <CommonCrypto/CommonDigest.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct{const char *path;uint64_t file_bytes,font_bytes;const char *sha256;} FontRow;
static const FontRow rows[SHARED_FONT_COUNT]={SHARED_FONT_ROWS};
static uint8_t *region;static uint64_t offsets[SHARED_FONT_COUNT];
static pthread_once_t once=PTHREAD_ONCE_INIT;
static void need(int c,const char *m){if(!c)runtime_fail(m);}
static void load(void){
 uint64_t total=0;for(int i=0;i<SHARED_FONT_COUNT;i++)total+=rows[i].file_bytes;
 region=malloc(total);need(region!=NULL,"shared font memory");
 uint64_t at=0;
 for(int i=0;i<SHARED_FONT_COUNT;i++){
  /* TOTK_SHARED_FONTS=<dir>: the same verified files in another directory (iOS: copied into the app's Documents). */
  char path[4096];const char *dir=getenv("TOTK_SHARED_FONTS"),*base=strrchr(rows[i].path,'/');
  if(dir)need(snprintf(path,sizeof path,"%s/%s",dir,base?base+1:rows[i].path)<(int)sizeof path,"shared font path");
  FILE *f=fopen(dir?path:rows[i].path,"rb");need(f!=NULL,"open shared font");
  need(fread(region+at,1,rows[i].file_bytes,f)==rows[i].file_bytes&&fgetc(f)==EOF,"shared font size");fclose(f);
  uint8_t d[32];char hex[65];CC_SHA256(region+at,(CC_LONG)rows[i].file_bytes,d);for(int k=0;k<32;k++)snprintf(hex+k*2,3,"%02x",d[k]);
  need(!strcmp(hex,rows[i].sha256),"shared font integrity mismatch");
  /* BFTTF stores each big-endian payload word XORed with the key encoded in
     its first word. The Switch pl service exposes decoded sfnt bytes. */
  uint8_t *font=region+at+8,*header=region+at;
  uint32_t encoded=((uint32_t)header[0]<<24)|((uint32_t)header[1]<<16)|((uint32_t)header[2]<<8)|header[3];
  uint32_t key=encoded^0x7f9a0218u;
  need(rows[i].font_bytes+8==rows[i].file_bytes,"shared font BFTTF length");
  for(uint64_t j=0;j<rows[i].font_bytes;j++)font[j]^=(uint8_t)(key>>(24-8*(j&3)));
  need((font[0]==0&&font[1]==1&&font[2]==0&&font[3]==0)||
       (font[0]=='O'&&font[1]=='T'&&font[2]=='T'&&font[3]=='O'),"shared font decoded sfnt header");
  offsets[i]=at+8;at+=rows[i].file_bytes;
 }
 fprintf(stderr,"[totk] shared fonts loaded: %d fonts, %llu bytes\n",SHARED_FONT_COUNT,(unsigned long long)total);
}
static int valid(int type){if(type<0||type>=SHARED_FONT_COUNT)runtime_fail("invalid shared font type");pthread_once(&once,load);return type;}
static int load_state(int type){valid(type);return 1;}   /* SharedFontLoadState_Loaded */
static const void *address(int type){int index=valid(type);return region+offsets[index];}
static size_t size(int type){return (size_t)rows[valid(type)].font_bytes;}
void *runtime_font_override(const char *name){
 static const struct{const char *name;void *fn;} entries[]={
  {"_ZN2nn2pl22GetSharedFontLoadStateENS0_14SharedFontTypeE",load_state},
  {"_ZN2nn2pl20GetSharedFontAddressENS0_14SharedFontTypeE",address},
  {"_ZN2nn2pl17GetSharedFontSizeENS0_14SharedFontTypeE",size}};
 for(unsigned i=0;i<sizeof(entries)/sizeof(*entries);i++)if(!strcmp(name,entries[i].name))return entries[i].fn;return NULL;
}
#elif defined(GAME_UNICORN)
/* nn::pl shared fonts: the verified system BFTTF files laid out back to back as in the pl shared memory.
   GetSharedFontAddress points 8 bytes past each file start (after the BFTTF header), as the SDK adds the
   service-provided offset to the shared memory base; the size is the decoded font size. */
#include "runtime.h"
#include "shared_fonts_config.h"
#include <CommonCrypto/CommonDigest.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct{const char *path;uint64_t file_bytes,font_bytes;const char *sha256;} FontRow;
static const FontRow rows[SHARED_FONT_COUNT]={SHARED_FONT_ROWS};
static uint8_t *region;static uint64_t offsets[SHARED_FONT_COUNT];
static pthread_once_t once=PTHREAD_ONCE_INIT;
static void need(int c,const char *m){if(!c)runtime_fail(m);}
static void load(void){
 /* Bayonetta 3: the NSPs do not carry the system fonts; scripts/prepare_runtime.py leaves the rows empty without them. */
 if(!rows[0].path[0])runtime_fail("the game asked for the system shared fonts: extract them from your own Switch firmware to UNICORN_build-1.05/extracted/firmware/shared-fonts (scripts/extract_shared_fonts.py) and run scripts/prepare_runtime.py again");
 uint64_t total=0;for(int i=0;i<SHARED_FONT_COUNT;i++)total+=rows[i].file_bytes;
 region=malloc(total);need(region!=NULL,"shared font memory");
 uint64_t at=0;
 for(int i=0;i<SHARED_FONT_COUNT;i++){
  /* TOTK_SHARED_FONTS=<dir>: the same verified files in another directory (iOS: copied into the app's Documents). */
  char path[4096];const char *dir=getenv("TOTK_SHARED_FONTS"),*base=strrchr(rows[i].path,'/');
  if(dir)need(snprintf(path,sizeof path,"%s/%s",dir,base?base+1:rows[i].path)<(int)sizeof path,"shared font path");
  FILE *f=fopen(dir?path:rows[i].path,"rb");need(f!=NULL,"open shared font");
  need(fread(region+at,1,rows[i].file_bytes,f)==rows[i].file_bytes&&fgetc(f)==EOF,"shared font size");fclose(f);
  uint8_t d[32];char hex[65];CC_SHA256(region+at,(CC_LONG)rows[i].file_bytes,d);for(int k=0;k<32;k++)snprintf(hex+k*2,3,"%02x",d[k]);
  need(!strcmp(hex,rows[i].sha256),"shared font integrity mismatch");
  offsets[i]=at+8;at+=rows[i].file_bytes;
 }
 fprintf(stderr,"[totk] shared fonts loaded: %d fonts, %llu bytes\n",SHARED_FONT_COUNT,(unsigned long long)total);
}
static int valid(int type){if(type<0||type>=SHARED_FONT_COUNT)runtime_fail("invalid shared font type");pthread_once(&once,load);return type;}
static int load_state(int type){valid(type);return 1;}   /* SharedFontLoadState_Loaded */
static const void *address(int type){return region+offsets[valid(type)];}
static size_t size(int type){return (size_t)rows[valid(type)].font_bytes;}
void *runtime_font_override(const char *name){
 static const struct{const char *name;void *fn;} entries[]={
  {"_ZN2nn2pl22GetSharedFontLoadStateENS0_14SharedFontTypeE",load_state},
  {"_ZN2nn2pl20GetSharedFontAddressENS0_14SharedFontTypeE",address},
  {"_ZN2nn2pl17GetSharedFontSizeENS0_14SharedFontTypeE",size}};
 for(unsigned i=0;i<sizeof(entries)/sizeof(*entries);i++)if(!strcmp(name,entries[i].name))return entries[i].fn;return NULL;
}
#elif defined(GAME_WONDER)
/* nn::pl shared fonts: the verified system BFTTF files laid out back to back as in the pl shared memory.
   GetSharedFontAddress points at each file's BFTTF header: games hand it to nn::fontll::ScalableFontEngineHelper::Decode,
   which checks the header's magic, decrypts the body in place and returns the font 8 bytes further on (Super Mario Bros.
   Wonder's button icons come from the Nintendo Extension font this way). The size is the decoded font size. */
#include "runtime.h"
#include "game_data.h"
#include <CommonCrypto/CommonDigest.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* The six verified files: name, size, decoded font size and SHA-256 from shared-fonts.txt in the game data folder
   (game_data.h, scripts/prepare_shared_fonts.py), read with the fonts. */
#define SHARED_FONT_COUNT 6
typedef struct{const char *path;uint64_t file_bytes,font_bytes;const char *sha256;} FontRow;
static FontRow rows[SHARED_FONT_COUNT];
static uint8_t *region;static uint64_t offsets[SHARED_FONT_COUNT];
static pthread_once_t once=PTHREAD_ONCE_INIT;
static void need(int c,const char *m){if(!c)runtime_fail(m);}
static void load(void){
 uint64_t total=0;
 for(int i=0;i<SHARED_FONT_COUNT;i++){char key[32];
  snprintf(key,sizeof key,"FONT%d_FILE",i);rows[i].path=runtime_game_text("shared-fonts.txt",key);need(!strchr(rows[i].path,'/'),"shared font file name");
  snprintf(key,sizeof key,"FONT%d_FILE_BYTES",i);rows[i].file_bytes=runtime_game_number("shared-fonts.txt",key);
  snprintf(key,sizeof key,"FONT%d_FONT_BYTES",i);rows[i].font_bytes=runtime_game_number("shared-fonts.txt",key);
  snprintf(key,sizeof key,"FONT%d_SHA256",i);rows[i].sha256=runtime_game_sha256("shared-fonts.txt",key);
  need(rows[i].file_bytes==rows[i].font_bytes+8&&rows[i].file_bytes<(64u<<20),"shared font sizes");total+=rows[i].file_bytes;}
 region=malloc(total);need(region!=NULL,"shared font memory");
 uint64_t at=0;
 for(int i=0;i<SHARED_FONT_COUNT;i++){
  /* TOTK_SHARED_FONTS=<dir>: the same verified files in another directory (iOS: copied into the app's Documents). */
  char path[4096];const char *dir=getenv("TOTK_SHARED_FONTS");if(!dir||!*dir)dir="extracted/firmware/shared-fonts";
  need(snprintf(path,sizeof path,"%s/%s",dir,rows[i].path)<(int)sizeof path,"shared font path");
  FILE *f=fopen(path,"rb");need(f!=NULL,"open shared font");
  need(fread(region+at,1,rows[i].file_bytes,f)==rows[i].file_bytes&&fgetc(f)==EOF,"shared font size");fclose(f);
  uint8_t d[32];char hex[65];CC_SHA256(region+at,(CC_LONG)rows[i].file_bytes,d);for(int k=0;k<32;k++)snprintf(hex+k*2,3,"%02x",d[k]);
  need(!strcmp(hex,rows[i].sha256),"shared font integrity mismatch");
  offsets[i]=at;at+=rows[i].file_bytes;
 }
 fprintf(stderr,"[totk] shared fonts loaded: %d fonts, %llu bytes\n",SHARED_FONT_COUNT,(unsigned long long)total);
}
static int valid(int type){if(type<0||type>=SHARED_FONT_COUNT)runtime_fail("invalid shared font type");pthread_once(&once,load);return type;}
static int load_state(int type){valid(type);return 1;}   /* SharedFontLoadState_Loaded */
static const void *address(int type){return region+offsets[valid(type)];}
static size_t size(int type){return (size_t)rows[valid(type)].font_bytes;}
#ifdef GAME_BOTW
/* SDK 7 (Breath of the Wild 1.6.0, botw.md): it asks for each font to be loaded before reading it; the fonts are loaded at
   startup. 1.6.0 also asks whether Labo VR mode is on: never on a Mac. */
static void request_load(int type){(void)type;}
static unsigned char vr_mode(void){return 0;}
static void vr_mode_change(void){fprintf(stderr,"[botw] Labo VR mode is not available\n");}
/* The options' VR mode first asks nn::pctl::CheckStereoVisionPermission(false) (1.6.0 main+0xf8bb4c, +0x11a109c). The
   SDK's own one calls into a parental-control session the host never opened and crashed. It is a bool, true = permitted
   (as in games/ssbu): not permitted, there are no VR goggles on a Mac, so the game clears its VR flag and stays 2D. */
static unsigned char stereo_vision_permitted(unsigned char show_error){(void)show_error;fprintf(stderr,"[botw] Labo VR mode: not permitted on a Mac\n");return 0;}
/* 1.9.0 asks whether it runs on a Switch 2 ("Ounce"): no, it gets the original Switch's paths. */
static unsigned char running_on_ounce(void){return 0;}
#endif
void *runtime_font_override(const char *name){
 static const struct{const char *name;void *fn;} entries[]={
  {"_ZN2nn2pl22GetSharedFontLoadStateENS0_14SharedFontTypeE",load_state},
  {"_ZN2nn2pl20GetSharedFontAddressENS0_14SharedFontTypeE",address},
  {"_ZN2nn2pl17GetSharedFontSizeENS0_14SharedFontTypeE",size}
#ifdef GAME_BOTW
  ,{"_ZN2nn2pl21RequestSharedFontLoadENS0_14SharedFontTypeE",request_load},{"_ZN2nn2pl8IsVrModeEv",vr_mode},
  {"_ZN2nn2pl11BeginVrModeEv",vr_mode_change},{"_ZN2nn2pl9EndVrModeEv",vr_mode_change},
  {"_ZN2nn4pctl27CheckStereoVisionPermissionEb",stereo_vision_permitted},
  {"_ZN2nn2pl16IsRunningOnOunceEv",running_on_ounce}
#endif
  };
 for(unsigned i=0;i<sizeof(entries)/sizeof(*entries);i++)if(!strcmp(name,entries[i].name))return entries[i].fn;return NULL;
}
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
/* nn::pl shared fonts: the verified system BFTTF files laid out back to back as in the pl shared memory.
   GetSharedFontAddress points 8 bytes past each file start (after the BFTTF header), as the SDK adds the
   service-provided offset to the shared memory base; the size is the decoded font size. */
#include "runtime.h"
#include "shared_fonts_config.h"
#include <CommonCrypto/CommonDigest.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct{const char *path;uint64_t file_bytes,font_bytes;const char *sha256;} FontRow;
static const FontRow rows[SHARED_FONT_COUNT]={SHARED_FONT_ROWS};
static uint8_t *region;static uint64_t offsets[SHARED_FONT_COUNT];
static pthread_once_t once=PTHREAD_ONCE_INIT;
static void need(int c,const char *m){if(!c)runtime_fail(m);}
static void load(void){
 /* Bayonetta 3: the NSPs do not carry the system fonts; scripts/prepare_runtime.py leaves the rows empty without them. */
 if(!rows[0].path[0])runtime_fail("the game asked for the system shared fonts: extract them from your own Switch firmware to <work>/extracted/firmware/shared-fonts (games/totk/scripts/extract_shared_fonts.py) and run scripts/prepare_runtime.py again");
 uint64_t total=0;for(int i=0;i<SHARED_FONT_COUNT;i++)total+=rows[i].file_bytes;
 region=malloc(total);need(region!=NULL,"shared font memory");
 uint64_t at=0;
 for(int i=0;i<SHARED_FONT_COUNT;i++){
  /* TOTK_SHARED_FONTS=<dir>: the same verified files in another directory (iOS: copied into the app's Documents). */
  char path[4096];const char *dir=getenv("TOTK_SHARED_FONTS"),*base=strrchr(rows[i].path,'/');
  if(dir)need(snprintf(path,sizeof path,"%s/%s",dir,base?base+1:rows[i].path)<(int)sizeof path,"shared font path");
  FILE *f=fopen(dir?path:rows[i].path,"rb");need(f!=NULL,"open shared font");
  need(fread(region+at,1,rows[i].file_bytes,f)==rows[i].file_bytes&&fgetc(f)==EOF,"shared font size");fclose(f);
  uint8_t d[32];char hex[65];CC_SHA256(region+at,(CC_LONG)rows[i].file_bytes,d);for(int k=0;k<32;k++)snprintf(hex+k*2,3,"%02x",d[k]);
  need(!strcmp(hex,rows[i].sha256),"shared font integrity mismatch");
  /* BFTTF stores each big-endian payload word XORed with the key encoded in
     its first word. The Switch pl service exposes decoded sfnt bytes. */
  uint8_t *font=region+at+8,*header=region+at;
  uint32_t encoded=((uint32_t)header[0]<<24)|((uint32_t)header[1]<<16)|((uint32_t)header[2]<<8)|header[3];
  uint32_t key=encoded^0x7f9a0218u;
  need(rows[i].font_bytes+8==rows[i].file_bytes,"shared font BFTTF length");
  for(uint64_t j=0;j<rows[i].font_bytes;j++)font[j]^=(uint8_t)(key>>(24-8*(j&3)));
  need((font[0]==0&&font[1]==1&&font[2]==0&&font[3]==0)||
       (font[0]=='O'&&font[1]=='T'&&font[2]=='T'&&font[3]=='O'),"shared font decoded sfnt header");
  offsets[i]=at+8;at+=rows[i].file_bytes;
 }
 fprintf(stderr,"[totk] shared fonts loaded: %d fonts, %llu bytes\n",SHARED_FONT_COUNT,(unsigned long long)total);
}
static int valid(int type){if(type<0||type>=SHARED_FONT_COUNT)runtime_fail("invalid shared font type");pthread_once(&once,load);return type;}
static void request_load(int type){valid(type);}
static int load_state(int type){valid(type);return 1;}   /* SharedFontLoadState_Loaded */
static const void *address(int type){return region+offsets[valid(type)];}
static size_t size(int type){return (size_t)rows[valid(type)].font_bytes;}

typedef struct {
    int32_t type;
    int32_t pad;
    const void *address;
    size_t size;
} SharedFontData;

static unsigned char get_shared_font(int *loaded_count, SharedFontData *out, int max_count, uint64_t language_code) {
    (void)language_code;
    if (!loaded_count || !out || max_count <= 0) return 0;
    int count = max_count < SHARED_FONT_COUNT ? max_count : SHARED_FONT_COUNT;
    for (int i = 0; i < count; i++) {
        out[i].type = valid(i);
        out[i].pad = 0;
        out[i].address = address(i);
        out[i].size = size(i);
    }
    *loaded_count = count;
    return 1;
}

static unsigned char get_shared_font_priority(int *loaded_count, int *types, const void **addresses, size_t *sizes, int max_count, uint64_t language_code) {
    (void)language_code;
    if (!loaded_count || max_count <= 0) return 0;
    int count = max_count < SHARED_FONT_COUNT ? max_count : SHARED_FONT_COUNT;
    for (int i = 0; i < count; i++) {
        if (types) types[i] = valid(i);
        if (addresses) addresses[i] = address(i);
        if (sizes) sizes[i] = size(i);
    }
    *loaded_count = count;
    return 1;
}

static unsigned char is_vr_mode(void) { return 0; }
static void vr_nop(void) {}
static unsigned char is_ounce(void) { return 0; }

void *runtime_font_override(const char *name){
 static const struct{const char *name;void *fn;} entries[]={
  {"_ZN2nn2pl21RequestSharedFontLoadENS0_14SharedFontTypeE",request_load},
  {"_ZN2nn2pl22GetSharedFontLoadStateENS0_14SharedFontTypeE",load_state},
  {"_ZN2nn2pl20GetSharedFontAddressENS0_14SharedFontTypeE",address},
  {"_ZN2nn2pl17GetSharedFontSizeENS0_14SharedFontTypeE",size},
  {"_ZN2nn2pl13GetSharedFontEPiPNS0_14SharedFontDataEiNS_8settings12LanguageCodeE",get_shared_font},
  {"_ZN2nn2pl30GetSharedFontInOrderOfPriorityEPiPNS0_14SharedFontTypeEPPKvPmiNS_8settings12LanguageCodeE",get_shared_font_priority},
  {"_ZN2nn2pl39GetSharedFontInOrderOfPriorityForSystemEPiPNS0_23SharedFontTypeForSystemEPPKvPmiNS_8settings12LanguageCodeE",get_shared_font_priority},
  {"_ZN2nn2pl8IsVrModeEv",is_vr_mode},
  {"_ZN2nn2pl11BeginVrModeEv",vr_nop},
  {"_ZN2nn2pl9EndVrModeEv",vr_nop},
  {"_ZN2nn2pl16IsRunningOnOunceEv",is_ounce}};
 for(unsigned i=0;i<sizeof(entries)/sizeof(*entries);i++)if(!strcmp(name,entries[i].name))return entries[i].fn;return NULL;
}
#else
#if defined(GAME_OT0)
/* nn::pl shared fonts: the verified system BFTTF files laid out back to back as in the pl shared memory.
   GetSharedFontAddress points 8 bytes past each file start (after the BFTTF header), as the SDK adds the
   service-provided offset to the shared memory base; the size is the decoded font size. */
#include "runtime.h"
#include "shared_fonts_config.h"
#include <CommonCrypto/CommonDigest.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct{const char *path;uint64_t file_bytes,font_bytes;const char *sha256;} FontRow;
static const FontRow rows[SHARED_FONT_COUNT]={SHARED_FONT_ROWS};
static uint8_t *region;static uint64_t offsets[SHARED_FONT_COUNT];
static pthread_once_t once=PTHREAD_ONCE_INIT;
static void need(int c,const char *m){if(!c)runtime_fail(m);}
static void load(void){
 /* Bayonetta 3: the NSPs do not carry the system fonts; scripts/prepare_runtime.py leaves the rows empty without them. */
 if(!rows[0].path[0])runtime_fail("the game asked for the system shared fonts: extract them from your own Switch firmware to OT0_build/extracted/firmware/shared-fonts (scripts/extract_shared_fonts.py) and run scripts/prepare_runtime.py again");
 uint64_t total=0;for(int i=0;i<SHARED_FONT_COUNT;i++)total+=rows[i].file_bytes;
 region=malloc(total);need(region!=NULL,"shared font memory");
 uint64_t at=0;
 for(int i=0;i<SHARED_FONT_COUNT;i++){
  /* TOTK_SHARED_FONTS=<dir>: the same verified files in another directory (iOS: copied into the app's Documents). */
  char path[4096];const char *dir=getenv("TOTK_SHARED_FONTS"),*base=strrchr(rows[i].path,'/');
  if(dir)need(snprintf(path,sizeof path,"%s/%s",dir,base?base+1:rows[i].path)<(int)sizeof path,"shared font path");
  FILE *f=fopen(dir?path:rows[i].path,"rb");need(f!=NULL,"open shared font");
  need(fread(region+at,1,rows[i].file_bytes,f)==rows[i].file_bytes&&fgetc(f)==EOF,"shared font size");fclose(f);
  uint8_t d[32];char hex[65];CC_SHA256(region+at,(CC_LONG)rows[i].file_bytes,d);for(int k=0;k<32;k++)snprintf(hex+k*2,3,"%02x",d[k]);
  need(!strcmp(hex,rows[i].sha256),"shared font integrity mismatch");
  offsets[i]=at+8;at+=rows[i].file_bytes;
 }
 fprintf(stderr,"[totk] shared fonts loaded: %d fonts, %llu bytes\n",SHARED_FONT_COUNT,(unsigned long long)total);
}
static int valid(int type){if(type<0||type>=SHARED_FONT_COUNT)runtime_fail("invalid shared font type");pthread_once(&once,load);return type;}
static int load_state(int type){valid(type);return 1;}   /* SharedFontLoadState_Loaded */
static const void *address(int type){return region+offsets[valid(type)];}
static size_t size(int type){return (size_t)rows[valid(type)].font_bytes;}
void *runtime_font_override(const char *name){
 static const struct{const char *name;void *fn;} entries[]={
  {"_ZN2nn2pl22GetSharedFontLoadStateENS0_14SharedFontTypeE",load_state},
  {"_ZN2nn2pl20GetSharedFontAddressENS0_14SharedFontTypeE",address},
  {"_ZN2nn2pl17GetSharedFontSizeENS0_14SharedFontTypeE",size}};
 for(unsigned i=0;i<sizeof(entries)/sizeof(*entries);i++)if(!strcmp(name,entries[i].name))return entries[i].fn;return NULL;
}
#elif defined(GAME_XC3)
/* nn::pl shared fonts: the verified system BFTTF files laid out back to back as in the pl shared memory.
   GetSharedFontAddress points 8 bytes past each file start (after the BFTTF header), as the SDK adds the
   service-provided offset to the shared memory base; the size is the decoded font size. */
#include "runtime.h"
#include "shared_fonts_config.h"
#include <CommonCrypto/CommonDigest.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct{const char *path;uint64_t file_bytes,font_bytes;const char *sha256;} FontRow;
static const FontRow rows[SHARED_FONT_COUNT]={SHARED_FONT_ROWS};
static uint8_t *region;static uint64_t offsets[SHARED_FONT_COUNT];
static pthread_once_t once=PTHREAD_ONCE_INIT;
static void need(int c,const char *m){if(!c)runtime_fail(m);}
static void load(void){
 /* Bayonetta 3: the NSPs do not carry the system fonts; scripts/prepare_runtime.py leaves the rows empty without them. */
 if(!rows[0].path[0])runtime_fail("the game asked for the system shared fonts: extract them from your own Switch firmware to XC3_build/extracted/firmware/shared-fonts (scripts/extract_shared_fonts.py) and run scripts/prepare_runtime.py again");
 uint64_t total=0;for(int i=0;i<SHARED_FONT_COUNT;i++)total+=rows[i].file_bytes;
 region=malloc(total);need(region!=NULL,"shared font memory");
 uint64_t at=0;
 for(int i=0;i<SHARED_FONT_COUNT;i++){
  /* TOTK_SHARED_FONTS=<dir>: the same verified files in another directory (iOS: copied into the app's Documents). */
  char path[4096];const char *dir=getenv("TOTK_SHARED_FONTS"),*base=strrchr(rows[i].path,'/');
  if(dir)need(snprintf(path,sizeof path,"%s/%s",dir,base?base+1:rows[i].path)<(int)sizeof path,"shared font path");
  FILE *f=fopen(dir?path:rows[i].path,"rb");need(f!=NULL,"open shared font");
  need(fread(region+at,1,rows[i].file_bytes,f)==rows[i].file_bytes&&fgetc(f)==EOF,"shared font size");fclose(f);
  uint8_t d[32];char hex[65];CC_SHA256(region+at,(CC_LONG)rows[i].file_bytes,d);for(int k=0;k<32;k++)snprintf(hex+k*2,3,"%02x",d[k]);
  need(!strcmp(hex,rows[i].sha256),"shared font integrity mismatch");
  offsets[i]=at+8;at+=rows[i].file_bytes;
 }
 fprintf(stderr,"[totk] shared fonts loaded: %d fonts, %llu bytes\n",SHARED_FONT_COUNT,(unsigned long long)total);
}
static int valid(int type){if(type<0||type>=SHARED_FONT_COUNT)runtime_fail("invalid shared font type");pthread_once(&once,load);return type;}
static int load_state(int type){valid(type);return 1;}   /* SharedFontLoadState_Loaded */
static const void *address(int type){return region+offsets[valid(type)];}
static size_t size(int type){return (size_t)rows[valid(type)].font_bytes;}
void *runtime_font_override(const char *name){
 static const struct{const char *name;void *fn;} entries[]={
  {"_ZN2nn2pl22GetSharedFontLoadStateENS0_14SharedFontTypeE",load_state},
  {"_ZN2nn2pl20GetSharedFontAddressENS0_14SharedFontTypeE",address},
  {"_ZN2nn2pl17GetSharedFontSizeENS0_14SharedFontTypeE",size}};
 for(unsigned i=0;i<sizeof(entries)/sizeof(*entries);i++)if(!strcmp(name,entries[i].name))return entries[i].fn;return NULL;
}
#elif defined(GAME_PSV)
/* nn::pl shared fonts: the verified system BFTTF files laid out back to back as in the pl shared memory.
   GetSharedFontAddress points 8 bytes past each file start (after the BFTTF header), as the SDK adds the
   service-provided offset to the shared memory base; the size is the decoded font size.
   In the pl shared memory only the 8-byte header stays obfuscated; the font after it is plain TrueType. The files keep
   the system archive's form, every big-endian word XORed with key = word0 ^ 0x7f9a0218, so the payload is decoded here
   after the hash check (copied from games/eow, see third_party/COPIES.md). Pokémon Violet hands GetSharedFontAddress
   straight to nn::fontll::ScalableFontEngine::LoadFont; with the obfuscated payload LoadFont failed with 403, the "?"
   glyph was missing from every font set that uses a system font, and main+0x2151bc0 crashed on a null glyph entry. */
#include "runtime.h"
#include "shared_fonts_config.h"
#include <CommonCrypto/CommonDigest.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct{const char *path;uint64_t file_bytes,font_bytes;const char *sha256;} FontRow;
static const FontRow rows[SHARED_FONT_COUNT]={SHARED_FONT_ROWS};
static uint8_t *region;static uint64_t offsets[SHARED_FONT_COUNT];
static pthread_once_t once=PTHREAD_ONCE_INIT;
static void need(int c,const char *m){if(!c)runtime_fail(m);}
static void load(void){
 /* Bayonetta 3: the NSPs do not carry the system fonts; scripts/prepare_runtime.py leaves the rows empty without them. */
 if(!rows[0].path[0])runtime_fail("the game asked for the system shared fonts: extract them from your own Switch firmware to PSV_build/extracted/firmware/shared-fonts (scripts/extract_shared_fonts.py) and run scripts/prepare_runtime.py again");
 uint64_t total=0;for(int i=0;i<SHARED_FONT_COUNT;i++)total+=rows[i].file_bytes;
 region=malloc(total);need(region!=NULL,"shared font memory");
 uint64_t at=0;
 for(int i=0;i<SHARED_FONT_COUNT;i++){
  /* PSV_SHARED_FONTS=<dir>: the same verified files in another directory (iOS: copied into the app's Documents). */
  char path[4096];const char *dir=getenv("PSV_SHARED_FONTS"),*base=strrchr(rows[i].path,'/');
  if(dir)need(snprintf(path,sizeof path,"%s/%s",dir,base?base+1:rows[i].path)<(int)sizeof path,"shared font path");
  FILE *f=fopen(dir?path:rows[i].path,"rb");need(f!=NULL,"open shared font");
  need(fread(region+at,1,rows[i].file_bytes,f)==rows[i].file_bytes&&fgetc(f)==EOF,"shared font size");fclose(f);
  uint8_t d[32];char hex[65];CC_SHA256(region+at,(CC_LONG)rows[i].file_bytes,d);for(int k=0;k<32;k++)snprintf(hex+k*2,3,"%02x",d[k]);
  need(!strcmp(hex,rows[i].sha256),"shared font integrity mismatch");
  uint8_t *file=region+at;uint32_t key=((uint32_t)file[0]<<24|(uint32_t)file[1]<<16|(uint32_t)file[2]<<8|file[3])^0x7f9a0218u;
  uint32_t size=((uint32_t)file[4]<<24|(uint32_t)file[5]<<16|(uint32_t)file[6]<<8|file[7])^key;
  need(size==rows[i].font_bytes&&rows[i].font_bytes%4==0,"shared font header");
  for(uint64_t k=8;k<rows[i].file_bytes;k+=4)for(int b=0;b<4;b++)file[k+b]^=(uint8_t)(key>>(24-8*b));
  need(file[8]==0&&file[9]==1&&file[10]==0&&file[11]==0,"shared font is not TrueType after decoding");
  offsets[i]=at+8;at+=rows[i].file_bytes;
 }
 fprintf(stderr,"[psv] shared fonts loaded: %d fonts, %llu bytes\n",SHARED_FONT_COUNT,(unsigned long long)total);
}
static int valid(int type){if(type<0||type>=SHARED_FONT_COUNT)runtime_fail("invalid shared font type");pthread_once(&once,load);return type;}
static int load_state(int type){valid(type);return 1;}   /* SharedFontLoadState_Loaded */
/* RequestSharedFontLoad (Pokémon Violet): the fonts are loaded when first asked for, so the request only checks the type. */
static void request_load(int type){if(type<0||type>=SHARED_FONT_COUNT)runtime_fail("invalid shared font type");}
static const void *address(int type){return region+offsets[valid(type)];}
static size_t size(int type){return (size_t)rows[valid(type)].font_bytes;}
void *runtime_font_override(const char *name){
 static const struct{const char *name;void *fn;} entries[]={
  {"_ZN2nn2pl22GetSharedFontLoadStateENS0_14SharedFontTypeE",load_state},
  {"_ZN2nn2pl20GetSharedFontAddressENS0_14SharedFontTypeE",address},
  {"_ZN2nn2pl17GetSharedFontSizeENS0_14SharedFontTypeE",size},
  {"_ZN2nn2pl21RequestSharedFontLoadENS0_14SharedFontTypeE",request_load}};
 for(unsigned i=0;i<sizeof(entries)/sizeof(*entries);i++)if(!strcmp(name,entries[i].name))return entries[i].fn;return NULL;
}
#elif defined(GAME_PLA)
/* nn::pl shared fonts: the verified system BFTTF files laid out back to back as in the pl shared memory.
   GetSharedFontAddress points 8 bytes past each file start (after the BFTTF header), as the SDK adds the
   service-provided offset to the shared memory base; the size is the decoded font size. */
#include "runtime.h"
#include "shared_fonts_config.h"
#include <CommonCrypto/CommonDigest.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <mach/mach.h>
#include "mach_vm_compat.h"   /* mach_vm_* on the Mac and on iOS (whose SDK refuses <mach/mach_vm.h>), as loader.c */
#include <errno.h>
typedef struct{const char *path;uint64_t file_bytes,font_bytes;const char *sha256;} FontRow;
static const FontRow rows[SHARED_FONT_COUNT]={SHARED_FONT_ROWS};
static uint8_t *region;static uint64_t offsets[SHARED_FONT_COUNT];
static pthread_once_t once=PTHREAD_ONCE_INIT;
static void need(int c,const char *m){if(!c)runtime_fail(m);}
static size_t stand_in_bytes;   /* non-zero: one plain TTF served for every type, BFTTF marker header + TTF */
static void load(void){
 /* Stand-in shared font (the nxnative route): one plain TrueType font behind the decoded BFTTF marker, used for
    every type. The game's CJK glyph lookups return NULL with the firmware fonts even after decoding them; the
    reference build of this game renders all dynamic text with macOS Arial Unicode here, so use the same. */
 { const char *p = getenv("PLA_SHARED_FONT_TTF"); if (!p || !*p) p = "/System/Library/Fonts/Supplemental/Arial Unicode.ttf";
   FILE *f = fopen(p, "rb");
   if (f) {
     fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
     if (n > 0 && n < (200L << 20)) {
       region = malloc((size_t)n + 8); need(region != NULL, "shared font stand-in memory");
       need(fread(region + 8, 1, (size_t)n, f) == (size_t)n, "shared font stand-in read"); fclose(f);
       region[0] = 0x7f; region[1] = 0x9a; region[2] = 0x02; region[3] = 0x18;
       uint32_t l = (uint32_t)n ^ 0x49621806u;
       region[4] = (uint8_t)(l >> 24); region[5] = (uint8_t)(l >> 16); region[6] = (uint8_t)(l >> 8); region[7] = (uint8_t)l;
       for (int i = 0; i < SHARED_FONT_COUNT; i++) offsets[i] = 8;
       stand_in_bytes = (size_t)n + 8;
       fprintf(stderr, "[totk] shared font stand-in: %s (%ld byte TTF behind the BFTTF marker)\n", p, n);
       return;
     }
     fclose(f);
   }
   fprintf(stderr, "[totk] no stand-in shared font at %s; using the firmware BFTTF files\n", p);
 }
 /* Astral Chain: the NSPs do not carry the system fonts; scripts/prepare_runtime.py leaves the rows empty without them. */
 if(!rows[0].path[0])runtime_fail("the game asked for the system shared fonts: extract them from your own Switch firmware to AC_build/extracted/firmware/shared-fonts (scripts/extract_shared_fonts.py) and run scripts/prepare_runtime.py again");
 uint64_t total=0;for(int i=0;i<SHARED_FONT_COUNT;i++)total+=rows[i].file_bytes;
 /* The GetSharedFont override hands out 64-bit pointers (a u32-offset pl:u model cannot reach anything:
    macOS arm64 refuses every user mapping below 4 GB), so the region lives wherever the kernel puts it. */
 region=malloc(total);need(region!=NULL,"shared font memory");
 uint64_t at=0;
 for(int i=0;i<SHARED_FONT_COUNT;i++){
  /* TOTK_SHARED_FONTS=<dir>: the same verified files in another directory (iOS: copied into the app's Documents). */
  char path[4096];const char *dir=getenv("TOTK_SHARED_FONTS"),*base=strrchr(rows[i].path,'/');
  if(dir)need(snprintf(path,sizeof path,"%s/%s",dir,base?base+1:rows[i].path)<(int)sizeof path,"shared font path");
  FILE *f=fopen(dir?path:rows[i].path,"rb");need(f!=NULL,"open shared font");
  need(fread(region+at,1,rows[i].file_bytes,f)==rows[i].file_bytes&&fgetc(f)==EOF,"shared font size");fclose(f);
  uint8_t d[32];char hex[65];CC_SHA256(region+at,(CC_LONG)rows[i].file_bytes,d);for(int k=0;k<32;k++)snprintf(hex+k*2,3,"%02x",d[k]);
  need(!strcmp(hex,rows[i].sha256),"shared font integrity mismatch");
  /* Decode the archive BFTTF now. The file is big-endian words XORed with key = word0 ^ 0x7f9a0218; the decoded
     form is the marker 0x7f9a0218, the length, and the plain TrueType/OpenType font. The pl service decodes the
     font on hardware; leaving it obfuscated only works if the game calls ScalableFontEngineHelper::Decode on this
     address, and PLA's shared-font consumer does not (its own BFOTF files are decoded, these were not): the font
     stayed ciphertext and every dynamic glyph fell back to the ellipsis. nxnative sidesteps the same issue with a
     plain TTF + the marker; decoding keeps the original Nintendo font and its metrics. */
  { uint8_t *p=region+at; uint32_t w0=((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
    if(w0!=0x7f9a0218u){ uint32_t w1=((uint32_t)p[4]<<24)|((uint32_t)p[5]<<16)|((uint32_t)p[6]<<8)|p[7];
      uint32_t key=w0^0x7f9a0218u; p[0]=0x7f;p[1]=0x9a;p[2]=0x02;p[3]=0x18;
      uint32_t l=w1^key; p[4]=l>>24;p[5]=l>>16;p[6]=l>>8;p[7]=l;
      for(uint64_t o=8;o+4<=rows[i].file_bytes;o+=4){ uint32_t v=((uint32_t)p[o]<<24)|((uint32_t)p[o+1]<<16)|((uint32_t)p[o+2]<<8)|p[o+3]; v^=key; p[o]=v>>24;p[o+1]=v>>16;p[o+2]=v>>8;p[o+3]=v; }
      fprintf(stderr,"[totk] shared font %d decoded: BFTTF key %#x, %lu byte font\n",i,key,(unsigned long)(rows[i].file_bytes-8)); } }
  offsets[i]=at+8;at+=rows[i].file_bytes;
 }
 fprintf(stderr,"[totk] shared fonts loaded: %d fonts, %llu bytes\n",SHARED_FONT_COUNT,(unsigned long long)total);
}
static int valid(int type){if(type<0||type>=SHARED_FONT_COUNT)runtime_fail("invalid shared font type");pthread_once(&once,load);return type;}
static int load_state(int type){valid(type);
    /* PLA: the game gates its staged asset loading on GetLoadState. Return Loaded only after the game has
       done its initial file reads (shader/font/probe loading), so the boot movie data gets loaded too. */
    extern unsigned runtime_fs_read_count(void);
    unsigned reads = runtime_fs_read_count();
    static int nlog; if (nlog < 12) { nlog++; fprintf(stderr, "[totk] GetLoadState type=%d fs_reads=%u -> %s\n", type, reads, reads > 100 ? "Loaded" : "NotLoaded"); }
    return reads > 100 ? 1 : 0;}
/* PLA's main imports nn::fontll::ScalableFontEngineHelper::Decode, so the address handed to the game must be
   the **BFTTF header** (the 8-byte decoded marker + obfuscated length) followed by the TTF that Decode
   deobfuscates, and the size must include the header. Serving the TTF past the header (the old default) made
   Decode treat the font data as ciphertext and XOR it again: LoadFont then failed and every dynamic glyph fell
   back to the ellipsis (the language warning, the name banner and all dialogue text were blank). A game that
   does not import Decode takes the TTF itself; PLA_FONT_HEADER_SKIP=8 selects that form. */
static int header_form(void) {
    static int v = -1;
    if (v < 0) {
        const char *e = getenv("PLA_FONT_HEADER_SKIP");
        v = e ? (atoi(e) >= 16) : 1;
        fprintf(stderr, "[totk] shared font form: %s\n", v ? "BFTTF header + data (Decode)" : "TTF past the header");
    }
    return v;
}
static size_t size(int type){valid(type);if(stand_in_bytes)return header_form()?stand_in_bytes:stand_in_bytes-8;return (size_t)(header_form()?rows[type].file_bytes:rows[type].font_bytes);}
static const void *address(int type){
    valid(type);
    { extern void runtime_font_hook_set_region(const void *); runtime_font_hook_set_region(region); }
    const void *p = region + offsets[valid(type)] - (header_form() ? 8 : 0);
    {static int n;if(n++<10)fprintf(stderr,"[totk] GetSharedFontAddress(%d) -> %p (%s, %lu bytes)\n",type,p,header_form()?"header+data":"TTF",(unsigned long)size(type));}
    return p;}
/* For the pl:u IPC service: the region base (32-bit reachable) and the per-font offsets/sizes. */
uint32_t runtime_shared_font_base(void){valid(0);return (uint32_t)(uintptr_t)region;}
uint32_t runtime_shared_font_offset(int type){valid(type);return (uint32_t)offsets[type];}
const void *runtime_shared_font_address(int type){return address(type);}
size_t runtime_shared_font_size(int type){return size(type);}
unsigned runtime_shared_font_count(void){return SHARED_FONT_COUNT;}
const void *runtime_shared_font_region(void){valid(0);return region;}
/* GetSharedFont(int* count, SharedFontData* out, int max, LanguageCode): the sdk's own implementation
   does the whole pl:u IPC dance internally (RequestLoad, the priority list with 32-bit offsets into a
   shared memory macOS will not let us map below 4 GB, then command 6), so this override replaces it
   wholesale and hands out the region's real 64-bit pointers. SharedFontData is 16 bytes:
   {void* memory_address; uint32_t size; SharedFontType type;}. */
struct SharedFontData{void *address;uint32_t size;uint32_t type;};
static uint32_t get_shared_font(int32_t *count_out,struct SharedFontData *out,int32_t max,uint64_t lang){
 (void)lang;if(!count_out||!out)runtime_fail("pl:u null shared font out");valid(0);
 unsigned n=runtime_shared_font_count();if(n>(unsigned)max)n=(unsigned)max;
 for(unsigned i=0;i<n;i++){out[i].address=(void*)address((int)i);out[i].size=(uint32_t)size((int)i);out[i].type=i;}
 *count_out=(int32_t)n;return 0;}
/* PLA_FONT_ENGINE=1: the SDK scalable-font entry points, wrapped for the font probe (see runtime_font_override). */
typedef uint32_t (*font_load_fn)(void *, char *, const void *, unsigned, unsigned);
typedef uint32_t (*font_set_fn)(void *, char *);
typedef uint32_t (*font_err_fn)(void *);
static uint32_t font_engine_error(void *self){
 static font_err_fn f;if(!f)f=(font_err_fn)runtime_symbol("_ZN2nn6fontll18ScalableFontEngine8GetErrorEv");
 return f?f(self):0xffffffffu;}
static uint32_t h_font_load(void *self, char *name, const void *data, unsigned index, unsigned cap){
 static font_load_fn f;if(!f)f=(font_load_fn)runtime_symbol("_ZN2nn6fontll18ScalableFontEngine8LoadFontEPcPKvjj");
 /* The shared font is served as the decoded BFTTF marker + TTF. A caller that hands that header address to
    LoadFont must get the TTF payload; this wrapper runs on the host stack, so the adjust costs the guest thread
    nothing (the hooked-sdk-text route hung the font init on small stacks). */
 int shared = data && region && data == (const void *)region;
 if (shared) data = region + 8;
 uint32_t r=f?f(self,name,data,index,cap):0xffffffffu;
 if (shared) fprintf(stderr,"[font] LoadFont: shared font header -> TTF payload %p\n", data);
 fprintf(stderr,"[font] LoadFont self=%p name=%s data=%p index=%u cap=%u -> %#x error=%#x\n",self,name?name:"-",data,index,cap,r,font_engine_error(self));
 return r;}
typedef unsigned (*font_check_fn)(void *, unsigned);
typedef void *(*font_acq_fn)(void *, unsigned, unsigned);
static unsigned h_font_check(void *self, unsigned ch){
 static font_check_fn f;if(!f)f=(font_check_fn)runtime_symbol("_ZN2nn6fontll18ScalableFontEngine15CheckGlyphExistEj");
 unsigned r=f?f(self,ch):0;
 static unsigned n;if(n++<300)fprintf(stderr,"[font] CheckGlyphExist self=%p ch=%#x -> %u\n",self,ch,r);
 return r;}
static void *h_font_acq(void *self, unsigned ch, unsigned sz){
 static font_acq_fn f;if(!f)f=(font_acq_fn)runtime_symbol("_ZN2nn6fontll18ScalableFontEngine15AcquireGlyphmapEjt");
 void *p=f?f(self,ch,sz):NULL;
 static unsigned n;if(n++<60){fprintf(stderr,"[font] AcquireGlyphmap self=%p ch=%#x sz=%u -> %p",self,ch,sz,p);
  if(p){uint8_t d[0x40];mach_vm_size_t got=0;if(mach_vm_read_overwrite(mach_task_self(),(uintptr_t)p,sizeof d,(uintptr_t)d,&got)==KERN_SUCCESS&&got==sizeof d){fprintf(stderr,":");for(int i=0;i<0x40;i+=8){uint64_t v;memcpy(&v,d+i,8);fprintf(stderr," %llx",(unsigned long long)v);}}}
  fprintf(stderr,"\n");}
 return p;}
typedef const void *(*font_decode_fn)(const void *, unsigned);
static const void *h_font_decode(const void *addr, unsigned size){
 static font_decode_fn f;if(!f)f=(font_decode_fn)runtime_symbol("_ZN2nn6fontll24ScalableFontEngineHelper6DecodeEPKvj");
 const void *r=f?f(addr,size):addr;
 fprintf(stderr,"[font] Decode addr=%p size=%u -> %p%s\n",addr,size,r,(const uint8_t*)addr==region?" (shared font)":"");
 return r;}
static uint32_t h_font_set(void *self, char *name){
 static font_set_fn f;if(!f)f=(font_set_fn)runtime_symbol("_ZN2nn6fontll18ScalableFontEngine7SetFontEPc");
 uint32_t r=f?f(self,name):0xffffffffu;
 fprintf(stderr,"[font] SetFont self=%p name=%s -> %#x error=%#x\n",self,name?name:"-",r,font_engine_error(self));
 return r;}
void *runtime_font_override(const char *name){
 static const struct{const char *name;void *fn;} entries[]={
  {"_ZN2nn2pl22GetSharedFontLoadStateENS0_14SharedFontTypeE",load_state},
  {"_ZN2nn2pl13GetSharedFontEPiPNS0_14SharedFontDataEiNS_8settings12LanguageCodeE",get_shared_font},
  {"_ZN2nn2pl20GetSharedFontAddressENS0_14SharedFontTypeE",address},
  {"_ZN2nn2pl17GetSharedFontSizeENS0_14SharedFontTypeE",size}};
 for(unsigned i=0;i<sizeof(entries)/sizeof(*entries);i++)if(!strcmp(name,entries[i].name))return entries[i].fn;
 /* PLA_FONT_ENGINE=1: wrap the SDK's scalable-font entry points to log their arguments, return codes and the
    engine's error state. The game's own BFOTF fonts are decoded to valid OTF in memory yet every dynamic glyph
    falls back to the ellipsis, so this separates "the engine rejects the font" from "it loads it and the glyph
    build fails". The wrappers call the SDK's real functions (runtime_symbol) and change no behaviour. */
 if(getenv("PLA_FONT_ENGINE")){
  if(!strcmp(name,"_ZN2nn6fontll18ScalableFontEngine8LoadFontEPcPKvjj"))return h_font_load;
  if(!strcmp(name,"_ZN2nn6fontll18ScalableFontEngine7SetFontEPc"))return h_font_set;
  if(!strcmp(name,"_ZN2nn6fontll24ScalableFontEngineHelper6DecodeEPKvj"))return h_font_decode;
  if(!strcmp(name,"_ZN2nn6fontll18ScalableFontEngine15CheckGlyphExistEj"))return h_font_check;
  if(!strcmp(name,"_ZN2nn6fontll18ScalableFontEngine15AcquireGlyphmapEjt"))return h_font_acq;
 }
 return NULL;
}
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
/* nn::pl shared fonts: the verified system BFTTF files laid out back to back as in the pl shared memory.
   GetSharedFontAddress points 8 bytes past each file start (after the BFTTF header), as the SDK adds the
   service-provided offset to the shared memory base; the size is the decoded font size. */
#include "runtime.h"
#include "shared_fonts_config.h"
#include <CommonCrypto/CommonDigest.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct{const char *path;uint64_t file_bytes,font_bytes;const char *sha256;} FontRow;
static const FontRow rows[SHARED_FONT_COUNT]={SHARED_FONT_ROWS};
static uint8_t *region;static uint64_t offsets[SHARED_FONT_COUNT];
static pthread_once_t once=PTHREAD_ONCE_INIT;
static void need(int c,const char *m){if(!c)runtime_fail(m);}
/* Super Mario Odyssey 1.4.1 (SDK 7.3.2) hands GetSharedFontAddress straight to nn::fontll::ScalableFontEngine::LoadFont and
   never calls its Decode: with the XOR-encoded BFTTF payload every LoadFont returned 403 and the font texture cache stayed
   empty (SMO_TRACE_FONT=1). After the file is verified, its payload is decoded in place and the header rewritten with key
   0 (magic 0x7f9a0218, the plain size), so the data is plain TrueType and a Decode of it would change nothing. */
static uint32_t be32(const uint8_t *p){return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];}
static void put_be32(uint8_t *p,uint32_t v){p[0]=(uint8_t)(v>>24);p[1]=(uint8_t)(v>>16);p[2]=(uint8_t)(v>>8);p[3]=(uint8_t)v;}
static void decode_bfttf(uint8_t *p,uint64_t n){
 uint32_t key=be32(p)^0x7f9a0218u;need(n>=8&&(n-8)%4==0&&(be32(p+4)^key)==n-8,"shared font BFTTF header");
 for(uint64_t i=8;i<n;i+=4)put_be32(p+i,be32(p+i)^key);
 put_be32(p,0x7f9a0218u);put_be32(p+4,(uint32_t)(n-8));
 need(be32(p+8)==0x00010000u||be32(p+8)==0x4f54544fu,"shared font is not TrueType/OpenType after decoding");
}
static void load(void){
 uint64_t total=0;for(int i=0;i<SHARED_FONT_COUNT;i++)total+=rows[i].file_bytes;
 region=malloc(total);need(region!=NULL,"shared font memory");
 uint64_t at=0;
 for(int i=0;i<SHARED_FONT_COUNT;i++){
  /* TOTK_SHARED_FONTS=<dir>: the same verified files in another directory (iOS: copied into the app's Documents). */
  char path[4096];const char *dir=getenv("TOTK_SHARED_FONTS"),*base=strrchr(rows[i].path,'/');
  if(dir)need(snprintf(path,sizeof path,"%s/%s",dir,base?base+1:rows[i].path)<(int)sizeof path,"shared font path");
  FILE *f=fopen(dir?path:rows[i].path,"rb");need(f!=NULL,"open shared font");
  need(fread(region+at,1,rows[i].file_bytes,f)==rows[i].file_bytes&&fgetc(f)==EOF,"shared font size");fclose(f);
  uint8_t d[32];char hex[65];CC_SHA256(region+at,(CC_LONG)rows[i].file_bytes,d);for(int k=0;k<32;k++)snprintf(hex+k*2,3,"%02x",d[k]);
  need(!strcmp(hex,rows[i].sha256),"shared font integrity mismatch");
  decode_bfttf(region+at,rows[i].file_bytes);
  offsets[i]=at+8;at+=rows[i].file_bytes;
 }
 fprintf(stderr,"[totk] shared fonts loaded: %d fonts, %llu bytes\n",SHARED_FONT_COUNT,(unsigned long long)total);
}
static int valid(int type){if(type<0||type>=SHARED_FONT_COUNT)runtime_fail("invalid shared font type");pthread_once(&once,load);return type;}
static int load_state(int type){valid(type);return 1;}   /* SharedFontLoadState_Loaded */
static const void *address(int type){return region+offsets[valid(type)];}
static size_t size(int type){return (size_t)rows[valid(type)].font_bytes;}
/* SDK 7 (Breath of the Wild 1.6.0, botw.md): it asks for each font to be loaded before reading it; the fonts are loaded at
   startup. 1.6.0 also asks whether Labo VR mode is on: never on a Mac. */
static void request_load(int type){(void)type;}
static unsigned char vr_mode(void){return 0;}
/* BeginVrMode returns an nn::Result: it first asks CheckStereoVisionPermission(false) and answers 0xd08e (pctl
   module 142) when that says no (Smash 13.0.2 sdk+0x341e90). The host said nothing, so the game read whatever w0 held
   (Q71, 2026-10-24: main+0x1873650 tests it with cbz). It now answers that same "not permitted", matching the host's
   CheckStereoVisionPermission (system_services.c). EndVrMode returns only on success, so it stays void. */
static uint32_t vr_mode_begin(void){fprintf(stderr,"[botw] Labo VR mode is not available\n");return 0xd08e;}
static void vr_mode_end(void){}
/* Super Mario Odyssey 1.4.1 asks for all fonts at once, in the order of priority for a language (switchbrew pl:u
   GetSharedFontInOrderOfPriority): the language's own font first (Chinese, Korean), then Standard and the Nintendo
   extension, then the rest. SharedFontData is {int32 type, const void *address, size_t size}. */
typedef struct{int32_t type;const void *address;size_t size;} SharedFontData;
static int font_order(uint64_t language,int32_t out[SHARED_FONT_COUNT]){
 char code[9]={0};memcpy(code,&language,8);
 int32_t first=!strncmp(code,"zh-CN",5)||!strncmp(code,"zh-Hans",7)?1:!strncmp(code,"zh-TW",5)||!strncmp(code,"zh-Hant",7)?3:!strcmp(code,"ko")?4:0;
 int32_t pick[]={first,0,5,1,2,3,4};int n=0;
 for(unsigned i=0;i<sizeof pick/sizeof *pick;i++){int seen=0;for(int k=0;k<n;k++)seen|=out[k]==pick[i];if(!seen&&pick[i]<SHARED_FONT_COUNT)out[n++]=pick[i];}
 return n;
}
static uint32_t fonts_in_priority(int32_t *count,int32_t *types,const void **addresses,size_t *sizes,int max,uint64_t language){
 if(!count||(max>0&&(!types||!addresses||!sizes)))runtime_fail("pl font priority output pointers");
 int32_t order[SHARED_FONT_COUNT];int n=font_order(language,order);if(n>max)n=max<0?0:max;
 for(int i=0;i<n;i++){types[i]=order[i];addresses[i]=address(order[i]);sizes[i]=size(order[i]);}
 static int once;if(!once++)fprintf(stderr,"[totk] shared fonts in priority order: %d of max %d, first type %d\n",n,max,n?order[0]:-1);
 *count=n;return 0;
}
static uint32_t shared_fonts(int32_t *count,SharedFontData *out,int max,uint64_t language){
 if(!count||(max>0&&!out))runtime_fail("pl shared font output pointers");
 int32_t order[SHARED_FONT_COUNT];int n=font_order(language,order);if(n>max)n=max<0?0:max;
 for(int i=0;i<n;i++)out[i]=(SharedFontData){order[i],address(order[i]),size(order[i])};
 static int once;if(!once++)fprintf(stderr,"[totk] shared font data: %d of max %d, first type %d\n",n,max,n?order[0]:-1);
 *count=n;return 0;
}
/* 1.9.0 asks whether it runs on a Switch 2 ("Ounce"): no, it gets the original Switch's paths. */
static unsigned char running_on_ounce(void){return 0;}
void *runtime_font_override(const char *name){
 static const struct{const char *name;void *fn;} entries[]={
  {"_ZN2nn2pl22GetSharedFontLoadStateENS0_14SharedFontTypeE",load_state},
  {"_ZN2nn2pl20GetSharedFontAddressENS0_14SharedFontTypeE",address},
  {"_ZN2nn2pl17GetSharedFontSizeENS0_14SharedFontTypeE",size}
  ,{"_ZN2nn2pl21RequestSharedFontLoadENS0_14SharedFontTypeE",request_load},{"_ZN2nn2pl8IsVrModeEv",vr_mode},
  {"_ZN2nn2pl11BeginVrModeEv",vr_mode_begin},{"_ZN2nn2pl9EndVrModeEv",vr_mode_end},
  {"_ZN2nn2pl30GetSharedFontInOrderOfPriorityEPiPNS0_14SharedFontTypeEPPKvPmiNS_8settings12LanguageCodeE",fonts_in_priority},
  {"_ZN2nn2pl13GetSharedFontEPiPNS0_14SharedFontDataEiNS_8settings12LanguageCodeE",shared_fonts},
  {"_ZN2nn2pl16IsRunningOnOunceEv",running_on_ounce}
  };
 for(unsigned i=0;i<sizeof(entries)/sizeof(*entries);i++)if(!strcmp(name,entries[i].name))return entries[i].fn;return NULL;
}
#else
#if defined(GAME_BY3) || defined(GAME_XCX)
/* nn::pl shared fonts: the verified system BFTTF files laid out back to back as in the pl shared memory.
   GetSharedFontAddress points 8 bytes past each file start (after the BFTTF header), as the SDK adds the
   service-provided offset to the shared memory base; the size is the decoded font size. */
#include "runtime.h"
#include "shared_fonts_config.h"
#include <CommonCrypto/CommonDigest.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct{const char *path;uint64_t file_bytes,font_bytes;const char *sha256;} FontRow;
static const FontRow rows[SHARED_FONT_COUNT]={SHARED_FONT_ROWS};
static uint8_t *region;static uint64_t offsets[SHARED_FONT_COUNT];
static pthread_once_t once=PTHREAD_ONCE_INIT;
static void need(int c,const char *m){if(!c)runtime_fail(m);}
static void load(void){
 /* Bayonetta 3: the NSPs do not carry the system fonts; scripts/prepare_runtime.py leaves the rows empty without them. */
 if(!rows[0].path[0])runtime_fail("the game asked for the system shared fonts: extract them from your own Switch firmware to BY3_build/extracted/firmware/shared-fonts (scripts/extract_shared_fonts.py) and run scripts/prepare_runtime.py again");
 uint64_t total=0;for(int i=0;i<SHARED_FONT_COUNT;i++)total+=rows[i].file_bytes;
 region=malloc(total);need(region!=NULL,"shared font memory");
 uint64_t at=0;
 for(int i=0;i<SHARED_FONT_COUNT;i++){
  /* TOTK_SHARED_FONTS=<dir>: the same verified files in another directory (iOS: copied into the app's Documents). */
  char path[4096];const char *dir=getenv("TOTK_SHARED_FONTS"),*base=strrchr(rows[i].path,'/');
  if(dir)need(snprintf(path,sizeof path,"%s/%s",dir,base?base+1:rows[i].path)<(int)sizeof path,"shared font path");
  FILE *f=fopen(dir?path:rows[i].path,"rb");need(f!=NULL,"open shared font");
  need(fread(region+at,1,rows[i].file_bytes,f)==rows[i].file_bytes&&fgetc(f)==EOF,"shared font size");fclose(f);
  uint8_t d[32];char hex[65];CC_SHA256(region+at,(CC_LONG)rows[i].file_bytes,d);for(int k=0;k<32;k++)snprintf(hex+k*2,3,"%02x",d[k]);
  need(!strcmp(hex,rows[i].sha256),"shared font integrity mismatch");
  offsets[i]=at+8;at+=rows[i].file_bytes;
 }
 fprintf(stderr,"[totk] shared fonts loaded: %d fonts, %llu bytes\n",SHARED_FONT_COUNT,(unsigned long long)total);
}
static int valid(int type){if(type<0||type>=SHARED_FONT_COUNT)runtime_fail("invalid shared font type");pthread_once(&once,load);return type;}
static int load_state(int type){valid(type);return 1;}   /* SharedFontLoadState_Loaded */
static const void *address(int type){return region+offsets[valid(type)];}
static size_t size(int type){return (size_t)rows[valid(type)].font_bytes;}
void *runtime_font_override(const char *name){
 static const struct{const char *name;void *fn;} entries[]={
  {"_ZN2nn2pl22GetSharedFontLoadStateENS0_14SharedFontTypeE",load_state},
  {"_ZN2nn2pl20GetSharedFontAddressENS0_14SharedFontTypeE",address},
  {"_ZN2nn2pl17GetSharedFontSizeENS0_14SharedFontTypeE",size}};
 for(unsigned i=0;i<sizeof(entries)/sizeof(*entries);i++)if(!strcmp(name,entries[i].name))return entries[i].fn;return NULL;
}
#elif defined(GAME_ALC)
/* nn::pl shared fonts: the verified system BFTTF files laid out back to back as in the pl shared memory.
   GetSharedFontAddress points 8 bytes past each file start (after the BFTTF header), as the SDK adds the
   service-provided offset to the shared memory base; the size is the decoded font size. */
#include "runtime.h"
#include "shared_fonts_config.h"
#include <CommonCrypto/CommonDigest.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <errno.h>
typedef struct{const char *path;uint64_t file_bytes,font_bytes;const char *sha256;} FontRow;
static const FontRow rows[SHARED_FONT_COUNT]={SHARED_FONT_ROWS};
static uint8_t *region;static uint64_t offsets[SHARED_FONT_COUNT];
static pthread_once_t once=PTHREAD_ONCE_INIT;
static void need(int c,const char *m){if(!c)runtime_fail(m);}
static void load(void){
 /* Astral Chain: the NSPs do not carry the system fonts; scripts/prepare_runtime.py leaves the rows empty without them. */
 if(!rows[0].path[0])runtime_fail("the game asked for the system shared fonts: extract them from your own Switch firmware to AC_build/extracted/firmware/shared-fonts (scripts/extract_shared_fonts.py) and run scripts/prepare_runtime.py again");
 uint64_t total=0;for(int i=0;i<SHARED_FONT_COUNT;i++)total+=rows[i].file_bytes;
 /* The GetSharedFont override hands out 64-bit pointers (a u32-offset pl:u model cannot reach anything:
    macOS arm64 refuses every user mapping below 4 GB), so the region lives wherever the kernel puts it. */
 region=malloc(total);need(region!=NULL,"shared font memory");
 uint64_t at=0;
 for(int i=0;i<SHARED_FONT_COUNT;i++){
  /* TOTK_SHARED_FONTS=<dir>: the same verified files in another directory (iOS: copied into the app's Documents). */
  char path[4096];const char *dir=getenv("TOTK_SHARED_FONTS"),*base=strrchr(rows[i].path,'/');
  if(dir)need(snprintf(path,sizeof path,"%s/%s",dir,base?base+1:rows[i].path)<(int)sizeof path,"shared font path");
  FILE *f=fopen(dir?path:rows[i].path,"rb");need(f!=NULL,"open shared font");
  need(fread(region+at,1,rows[i].file_bytes,f)==rows[i].file_bytes&&fgetc(f)==EOF,"shared font size");fclose(f);
  uint8_t d[32];char hex[65];CC_SHA256(region+at,(CC_LONG)rows[i].file_bytes,d);for(int k=0;k<32;k++)snprintf(hex+k*2,3,"%02x",d[k]);
  need(!strcmp(hex,rows[i].sha256),"shared font integrity mismatch");
  offsets[i]=at+8;at+=rows[i].file_bytes;
 }
 fprintf(stderr,"[totk] shared fonts loaded: %d fonts, %llu bytes\n",SHARED_FONT_COUNT,(unsigned long long)total);
}
static int valid(int type){if(type<0||type>=SHARED_FONT_COUNT)runtime_fail("invalid shared font type");pthread_once(&once,load);return type;}
static int load_state(int type){valid(type);return 1;}   /* SharedFontLoadState_Loaded */
static const void *address(int type){return region+offsets[valid(type)];}
static size_t size(int type){return (size_t)rows[valid(type)].font_bytes;}
/* For the pl:u IPC service: the region base (32-bit reachable) and the per-font offsets/sizes. */
uint32_t runtime_shared_font_base(void){valid(0);return (uint32_t)(uintptr_t)region;}
uint32_t runtime_shared_font_offset(int type){valid(type);return (uint32_t)offsets[type];}
const void *runtime_shared_font_address(int type){return address(type);}
size_t runtime_shared_font_size(int type){return size(type);}
unsigned runtime_shared_font_count(void){return SHARED_FONT_COUNT;}
/* GetSharedFont(int* count, SharedFontData* out, int max, LanguageCode): the sdk's own implementation
   does the whole pl:u IPC dance internally (RequestLoad, the priority list with 32-bit offsets into a
   shared memory macOS will not let us map below 4 GB, then command 6), so this override replaces it
   wholesale and hands out the region's real 64-bit pointers. SharedFontData is 16 bytes:
   {void* memory_address; uint32_t size; SharedFontType type;}. */
struct SharedFontData{void *address;uint32_t size;uint32_t type;};
static uint32_t get_shared_font(int32_t *count_out,struct SharedFontData *out,int32_t max,uint64_t lang){
 (void)lang;if(!count_out||!out)runtime_fail("pl:u null shared font out");valid(0);
 unsigned n=runtime_shared_font_count();if(n>(unsigned)max)n=(unsigned)max;
 for(unsigned i=0;i<n;i++){out[i].address=(void*)address((int)i);out[i].size=(uint32_t)size((int)i);out[i].type=i;}
 *count_out=(int32_t)n;return 0;}
void *runtime_font_override(const char *name){
 static const struct{const char *name;void *fn;} entries[]={
  {"_ZN2nn2pl22GetSharedFontLoadStateENS0_14SharedFontTypeE",load_state},
  {"_ZN2nn2pl13GetSharedFontEPiPNS0_14SharedFontDataEiNS_8settings12LanguageCodeE",get_shared_font},
  {"_ZN2nn2pl20GetSharedFontAddressENS0_14SharedFontTypeE",address},
  {"_ZN2nn2pl17GetSharedFontSizeENS0_14SharedFontTypeE",size}};
 for(unsigned i=0;i<sizeof(entries)/sizeof(*entries);i++)if(!strcmp(name,entries[i].name))return entries[i].fn;return NULL;
}
#elif defined(GAME_DREAD)
/* nn::pl shared fonts: the verified system BFTTF files laid out back to back as in the pl shared memory.
   GetSharedFontAddress points 8 bytes past each file start (after the BFTTF header), as the SDK adds the
   service-provided offset to the shared memory base; the size is the decoded font size. */
#include "runtime.h"
#include "shared_fonts_config.h"
#include <CommonCrypto/CommonDigest.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct{const char *path;uint64_t file_bytes,font_bytes;const char *sha256;} FontRow;
static const FontRow rows[SHARED_FONT_COUNT]={SHARED_FONT_ROWS};
static uint8_t *region;static uint64_t offsets[SHARED_FONT_COUNT];
static pthread_once_t once=PTHREAD_ONCE_INIT;
static void need(int c,const char *m){if(!c)runtime_fail(m);}
static void load(void){
 /* The Metroid Dread card image does not carry the system fonts; scripts/prepare_runtime.py leaves the rows empty without them. */
 if(!rows[0].path[0])runtime_fail("the game asked for the system shared fonts: extract them from your own Switch firmware to Dread_build/extracted/firmware/shared-fonts (scripts/extract_shared_fonts.py) and run scripts/prepare_runtime.py again");
 uint64_t total=0;for(int i=0;i<SHARED_FONT_COUNT;i++)total+=rows[i].file_bytes;
 region=malloc(total);need(region!=NULL,"shared font memory");
 uint64_t at=0;
 for(int i=0;i<SHARED_FONT_COUNT;i++){
  /* TOTK_SHARED_FONTS=<dir>: the same verified files in another directory (iOS: copied into the app's Documents). */
  char path[4096];const char *dir=getenv("TOTK_SHARED_FONTS"),*base=strrchr(rows[i].path,'/');
  if(dir)need(snprintf(path,sizeof path,"%s/%s",dir,base?base+1:rows[i].path)<(int)sizeof path,"shared font path");
  FILE *f=fopen(dir?path:rows[i].path,"rb");need(f!=NULL,"open shared font");
  need(fread(region+at,1,rows[i].file_bytes,f)==rows[i].file_bytes&&fgetc(f)==EOF,"shared font size");fclose(f);
  uint8_t d[32];char hex[65];CC_SHA256(region+at,(CC_LONG)rows[i].file_bytes,d);for(int k=0;k<32;k++)snprintf(hex+k*2,3,"%02x",d[k]);
  need(!strcmp(hex,rows[i].sha256),"shared font integrity mismatch");
  offsets[i]=at+8;at+=rows[i].file_bytes;
 }
 fprintf(stderr,"[totk] shared fonts loaded: %d fonts, %llu bytes\n",SHARED_FONT_COUNT,(unsigned long long)total);
}
static int valid(int type){if(type<0||type>=SHARED_FONT_COUNT)runtime_fail("invalid shared font type");pthread_once(&once,load);return type;}
static int load_state(int type){valid(type);return 1;}   /* SharedFontLoadState_Loaded */
static const void *address(int type){return region+offsets[valid(type)];}
static size_t size(int type){return (size_t)rows[valid(type)].font_bytes;}
void *runtime_font_override(const char *name){
 static const struct{const char *name;void *fn;} entries[]={
  {"_ZN2nn2pl22GetSharedFontLoadStateENS0_14SharedFontTypeE",load_state},
  {"_ZN2nn2pl20GetSharedFontAddressENS0_14SharedFontTypeE",address},
  {"_ZN2nn2pl17GetSharedFontSizeENS0_14SharedFontTypeE",size}};
 for(unsigned i=0;i<sizeof(entries)/sizeof(*entries);i++)if(!strcmp(name,entries[i].name))return entries[i].fn;return NULL;
}
#elif defined(GAME_EOW)
/* nn::pl shared fonts: the verified system BFTTF files laid out back to back as in the pl shared memory.
   GetSharedFontAddress points 8 bytes past each file start (after the BFTTF header), as the SDK adds the
   service-provided offset to the shared memory base; the size is the decoded font size.
   In the pl shared memory only the 8-byte header stays obfuscated; the font after it is plain TrueType (homebrew hands
   that address straight to FreeType). The files keep the system archive's form, every big-endian word XORed with
   key = word0 ^ 0x7f9a0218, so the payload is decoded here after the hash check. Echoes of Wisdom renders text with
   these fonts (nn::fontll::ScalableFontEngine); with the obfuscated payload every CheckGlyphExist failed. */
#include "runtime.h"
#include "shared_fonts_config.h"
#include <CommonCrypto/CommonDigest.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct{const char *path;uint64_t file_bytes,font_bytes;const char *sha256;} FontRow;
static const FontRow rows[SHARED_FONT_COUNT]={SHARED_FONT_ROWS};
static uint8_t *region;static uint64_t offsets[SHARED_FONT_COUNT];
static pthread_once_t once=PTHREAD_ONCE_INIT;
static void need(int c,const char *m){if(!c)runtime_fail(m);}
static void load(void){
 /* Bayonetta 3: the NSPs do not carry the system fonts; scripts/prepare_runtime.py leaves the rows empty without them. */
 if(!rows[0].path[0])runtime_fail("the game asked for the system shared fonts: extract them from your own Switch firmware to EoW_build/extracted/firmware/shared-fonts (scripts/extract_shared_fonts.py) and run scripts/prepare_runtime.py again");
 uint64_t total=0;for(int i=0;i<SHARED_FONT_COUNT;i++)total+=rows[i].file_bytes;
 region=malloc(total);need(region!=NULL,"shared font memory");
 uint64_t at=0;
 for(int i=0;i<SHARED_FONT_COUNT;i++){
  /* TOTK_SHARED_FONTS=<dir>: the same verified files in another directory (iOS: copied into the app's Documents). */
  char path[4096];const char *dir=getenv("TOTK_SHARED_FONTS"),*base=strrchr(rows[i].path,'/');
  if(dir)need(snprintf(path,sizeof path,"%s/%s",dir,base?base+1:rows[i].path)<(int)sizeof path,"shared font path");
  FILE *f=fopen(dir?path:rows[i].path,"rb");need(f!=NULL,"open shared font");
  need(fread(region+at,1,rows[i].file_bytes,f)==rows[i].file_bytes&&fgetc(f)==EOF,"shared font size");fclose(f);
  uint8_t d[32];char hex[65];CC_SHA256(region+at,(CC_LONG)rows[i].file_bytes,d);for(int k=0;k<32;k++)snprintf(hex+k*2,3,"%02x",d[k]);
  need(!strcmp(hex,rows[i].sha256),"shared font integrity mismatch");
  uint8_t *file=region+at;uint32_t key=((uint32_t)file[0]<<24|(uint32_t)file[1]<<16|(uint32_t)file[2]<<8|file[3])^0x7f9a0218u;
  uint32_t size=((uint32_t)file[4]<<24|(uint32_t)file[5]<<16|(uint32_t)file[6]<<8|file[7])^key;
  need(size==rows[i].font_bytes&&rows[i].font_bytes%4==0,"shared font header");
  for(uint64_t k=8;k<rows[i].file_bytes;k+=4)for(int b=0;b<4;b++)file[k+b]^=(uint8_t)(key>>(24-8*b));
  need(file[8]==0&&file[9]==1&&file[10]==0&&file[11]==0,"shared font is not TrueType after decoding");
  offsets[i]=at+8;at+=rows[i].file_bytes;
 }
 fprintf(stderr,"[totk] shared fonts loaded: %d fonts, %llu bytes\n",SHARED_FONT_COUNT,(unsigned long long)total);
}
static int valid(int type){if(type<0||type>=SHARED_FONT_COUNT)runtime_fail("invalid shared font type");pthread_once(&once,load);return type;}
static int load_state(int type){valid(type);return 1;}   /* SharedFontLoadState_Loaded */
static const void *address(int type){return region+offsets[valid(type)];}
static size_t size(int type){return (size_t)rows[valid(type)].font_bytes;}
void *runtime_font_override(const char *name){
 static const struct{const char *name;void *fn;} entries[]={
  {"_ZN2nn2pl22GetSharedFontLoadStateENS0_14SharedFontTypeE",load_state},
  {"_ZN2nn2pl20GetSharedFontAddressENS0_14SharedFontTypeE",address},
  {"_ZN2nn2pl17GetSharedFontSizeENS0_14SharedFontTypeE",size}};
 for(unsigned i=0;i<sizeof(entries)/sizeof(*entries);i++)if(!strcmp(name,entries[i].name))return entries[i].fn;return NULL;
}
#else
#if defined(GAME_ACNH)
/* nn::pl shared fonts: the verified system BFTTF files laid out back to back as in the pl shared memory.
   GetSharedFontAddress points 8 bytes past each file start (after the BFTTF header), as the SDK adds the
   service-provided offset to the shared memory base; the size is the decoded font size. */
#include "runtime.h"
#include "shared_fonts_config.h"
#include <CommonCrypto/CommonDigest.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct{const char *path;uint64_t file_bytes,font_bytes;const char *sha256;} FontRow;
static const FontRow rows[SHARED_FONT_COUNT]={SHARED_FONT_ROWS};
static uint8_t *region;static uint64_t offsets[SHARED_FONT_COUNT];
static pthread_once_t once=PTHREAD_ONCE_INIT;
static void need(int c,const char *m){if(!c)runtime_fail(m);}
static void load(void){
 /* Bayonetta 3: the NSPs do not carry the system fonts; scripts/prepare_runtime.py leaves the rows empty without them. */
 if(!rows[0].path[0])runtime_fail("the game asked for the system shared fonts: extract them from your own Switch firmware (tools/extract_shared_fonts.py) and run build_host.py again with --shared-fonts");
 uint64_t total=0;for(int i=0;i<SHARED_FONT_COUNT;i++)total+=rows[i].file_bytes;
 region=malloc(total);need(region!=NULL,"shared font memory");
 uint64_t at=0;
 for(int i=0;i<SHARED_FONT_COUNT;i++){
  /* TOTK_SHARED_FONTS=<dir>: the same verified files in another directory (iOS: copied into the app's Documents). */
  char path[4096];const char *dir=getenv("TOTK_SHARED_FONTS"),*base=strrchr(rows[i].path,'/');
  if(dir)need(snprintf(path,sizeof path,"%s/%s",dir,base?base+1:rows[i].path)<(int)sizeof path,"shared font path");
  FILE *f=fopen(dir?path:rows[i].path,"rb");need(f!=NULL,"open shared font");
  need(fread(region+at,1,rows[i].file_bytes,f)==rows[i].file_bytes&&fgetc(f)==EOF,"shared font size");fclose(f);
  uint8_t d[32];char hex[65];CC_SHA256(region+at,(CC_LONG)rows[i].file_bytes,d);for(int k=0;k<32;k++)snprintf(hex+k*2,3,"%02x",d[k]);
  need(!strcmp(hex,rows[i].sha256),"shared font integrity mismatch");
  /* BFTTF stores each big-endian payload word XORed with the key encoded in
     its first word. The Switch pl service exposes decoded sfnt bytes. */
  uint8_t *font=region+at+8,*header=region+at;
  uint32_t encoded=((uint32_t)header[0]<<24)|((uint32_t)header[1]<<16)|((uint32_t)header[2]<<8)|header[3];
  uint32_t key=encoded^0x7f9a0218u;
  need(rows[i].font_bytes+8==rows[i].file_bytes,"shared font BFTTF length");
  for(uint64_t j=0;j<rows[i].font_bytes;j++)font[j]^=(uint8_t)(key>>(24-8*(j&3)));
  need((font[0]==0&&font[1]==1&&font[2]==0&&font[3]==0)||
       (font[0]=='O'&&font[1]=='T'&&font[2]=='T'&&font[3]=='O'),"shared font decoded sfnt header");
  offsets[i]=at+8;at+=rows[i].file_bytes;
 }
 fprintf(stderr,"[totk] shared fonts loaded: %d fonts, %llu bytes\n",SHARED_FONT_COUNT,(unsigned long long)total);
}
static int valid(int type){if(type<0||type>=SHARED_FONT_COUNT)runtime_fail("invalid shared font type");pthread_once(&once,load);return type;}
static void request_load(int type){valid(type);}
static int load_state(int type){valid(type);return 1;}   /* SharedFontLoadState_Loaded */
static const void *address(int type){return region+offsets[valid(type)];}
static size_t size(int type){return (size_t)rows[valid(type)].font_bytes;}

typedef struct {
    int32_t type;
    int32_t pad;
    const void *address;
    size_t size;
} SharedFontData;

static unsigned char get_shared_font(int *loaded_count, SharedFontData *out, int max_count, uint64_t language_code) {
    (void)language_code;
    if (!loaded_count || !out || max_count <= 0) return 0;
    int count = max_count < SHARED_FONT_COUNT ? max_count : SHARED_FONT_COUNT;
    for (int i = 0; i < count; i++) {
        out[i].type = valid(i);
        out[i].pad = 0;
        out[i].address = address(i);
        out[i].size = size(i);
    }
    *loaded_count = count;
    return 1;
}

static unsigned char get_shared_font_priority(int *loaded_count, int *types, const void **addresses, size_t *sizes, int max_count, uint64_t language_code) {
    (void)language_code;
    if (!loaded_count || max_count <= 0) return 0;
    int count = max_count < SHARED_FONT_COUNT ? max_count : SHARED_FONT_COUNT;
    for (int i = 0; i < count; i++) {
        if (types) types[i] = valid(i);
        if (addresses) addresses[i] = address(i);
        if (sizes) sizes[i] = size(i);
    }
    *loaded_count = count;
    return 1;
}

static unsigned char is_vr_mode(void) { return 0; }
static void vr_nop(void) {}
static unsigned char is_ounce(void) { return 0; }

void *runtime_font_override(const char *name){
 static const struct{const char *name;void *fn;} entries[]={
  {"_ZN2nn2pl21RequestSharedFontLoadENS0_14SharedFontTypeE",request_load},
  {"_ZN2nn2pl22GetSharedFontLoadStateENS0_14SharedFontTypeE",load_state},
  {"_ZN2nn2pl20GetSharedFontAddressENS0_14SharedFontTypeE",address},
  {"_ZN2nn2pl17GetSharedFontSizeENS0_14SharedFontTypeE",size},
  {"_ZN2nn2pl13GetSharedFontEPiPNS0_14SharedFontDataEiNS_8settings12LanguageCodeE",get_shared_font},
  {"_ZN2nn2pl30GetSharedFontInOrderOfPriorityEPiPNS0_14SharedFontTypeEPPKvPmiNS_8settings12LanguageCodeE",get_shared_font_priority},
  {"_ZN2nn2pl39GetSharedFontInOrderOfPriorityForSystemEPiPNS0_23SharedFontTypeForSystemEPPKvPmiNS_8settings12LanguageCodeE",get_shared_font_priority},
  {"_ZN2nn2pl8IsVrModeEv",is_vr_mode},
  {"_ZN2nn2pl11BeginVrModeEv",vr_nop},
  {"_ZN2nn2pl9EndVrModeEv",vr_nop},
  {"_ZN2nn2pl16IsRunningOnOunceEv",is_ounce}};
 for(unsigned i=0;i<sizeof(entries)/sizeof(*entries);i++)if(!strcmp(name,entries[i].name))return entries[i].fn;return NULL;
}
#elif defined(GAME_KIRBY)
/* nn::pl shared fonts: the verified system BFTTF files laid out back to back as in the pl shared memory.
   GetSharedFontAddress points 8 bytes past each file start (after the BFTTF header), as the SDK adds the
   service-provided offset to the shared memory base; the size is the decoded font size. */
#include "runtime.h"
#include "shared_fonts_config.h"
#include <CommonCrypto/CommonDigest.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct{const char *path;uint64_t file_bytes,font_bytes;const char *sha256;} FontRow;
static const FontRow rows[SHARED_FONT_COUNT]={SHARED_FONT_ROWS};
static uint8_t *region;static uint64_t offsets[SHARED_FONT_COUNT];
static pthread_once_t once=PTHREAD_ONCE_INIT;
static void need(int c,const char *m){if(!c)runtime_fail(m);}
static void load(void){
 /* Bayonetta 3: the NSPs do not carry the system fonts; scripts/prepare_runtime.py leaves the rows empty without them. */
 if(!rows[0].path[0])runtime_fail("the game asked for the system shared fonts: extract them from your own Switch firmware to Kirby_build/extracted/firmware/shared-fonts (scripts/extract_shared_fonts.py) and run scripts/prepare_runtime.py again");
 uint64_t total=0;for(int i=0;i<SHARED_FONT_COUNT;i++)total+=rows[i].file_bytes;
 region=malloc(total);need(region!=NULL,"shared font memory");
 uint64_t at=0;
 for(int i=0;i<SHARED_FONT_COUNT;i++){
  /* TOTK_SHARED_FONTS=<dir>: the same verified files in another directory (iOS: copied into the app's Documents). */
  char path[4096];const char *dir=getenv("TOTK_SHARED_FONTS"),*base=strrchr(rows[i].path,'/');
  if(dir)need(snprintf(path,sizeof path,"%s/%s",dir,base?base+1:rows[i].path)<(int)sizeof path,"shared font path");
  FILE *f=fopen(dir?path:rows[i].path,"rb");need(f!=NULL,"open shared font");
  need(fread(region+at,1,rows[i].file_bytes,f)==rows[i].file_bytes&&fgetc(f)==EOF,"shared font size");fclose(f);
  uint8_t d[32];char hex[65];CC_SHA256(region+at,(CC_LONG)rows[i].file_bytes,d);for(int k=0;k<32;k++)snprintf(hex+k*2,3,"%02x",d[k]);
  need(!strcmp(hex,rows[i].sha256),"shared font integrity mismatch");
  /* BFTTF stores each big-endian payload word XORed with the key encoded in
     its first word. The Switch pl service exposes decoded sfnt bytes. */
  uint8_t *font=region+at+8,*header=region+at;
  uint32_t encoded=((uint32_t)header[0]<<24)|((uint32_t)header[1]<<16)|((uint32_t)header[2]<<8)|header[3];
  uint32_t key=encoded^0x7f9a0218u;
  need(rows[i].font_bytes+8==rows[i].file_bytes,"shared font BFTTF length");
  for(uint64_t j=0;j<rows[i].font_bytes;j++)font[j]^=(uint8_t)(key>>(24-8*(j&3)));
  need((font[0]==0&&font[1]==1&&font[2]==0&&font[3]==0)||
       (font[0]=='O'&&font[1]=='T'&&font[2]=='T'&&font[3]=='O'),"shared font decoded sfnt header");
  offsets[i]=at+8;at+=rows[i].file_bytes;
 }
 fprintf(stderr,"[totk] shared fonts loaded: %d fonts, %llu bytes\n",SHARED_FONT_COUNT,(unsigned long long)total);
}
static int valid(int type){if(type<0||type>=SHARED_FONT_COUNT)runtime_fail("invalid shared font type");pthread_once(&once,load);return type;}
static int load_state(int type){valid(type);return 1;}   /* SharedFontLoadState_Loaded */
static const void *address(int type){return region+offsets[valid(type)];}
static size_t size(int type){return (size_t)rows[valid(type)].font_bytes;}
void *runtime_font_override(const char *name){
 static const struct{const char *name;void *fn;} entries[]={
  {"_ZN2nn2pl22GetSharedFontLoadStateENS0_14SharedFontTypeE",load_state},
  {"_ZN2nn2pl20GetSharedFontAddressENS0_14SharedFontTypeE",address},
  {"_ZN2nn2pl17GetSharedFontSizeENS0_14SharedFontTypeE",size}};
 for(unsigned i=0;i<sizeof(entries)/sizeof(*entries);i++)if(!strcmp(name,entries[i].name))return entries[i].fn;return NULL;
}
#else
#if defined(GAME_ODYSSEY)
/* nn::pl shared fonts: the verified system BFTTF files laid out back to back as in the pl shared memory.
   GetSharedFontAddress points 8 bytes past each file start (after the BFTTF header), as the SDK adds the
   service-provided offset to the shared memory base; the size is the decoded font size. */
#include "runtime.h"
#include "shared_fonts_config.h"
#include <CommonCrypto/CommonDigest.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct{const char *path;uint64_t file_bytes,font_bytes;const char *sha256;} FontRow;
static const FontRow rows[SHARED_FONT_COUNT]={SHARED_FONT_ROWS};
static uint8_t *region;static uint64_t offsets[SHARED_FONT_COUNT];
static pthread_once_t once=PTHREAD_ONCE_INIT;
static void need(int c,const char *m){if(!c)runtime_fail(m);}
static void load(void){
 /* Bayonetta 3: the NSPs do not carry the system fonts; scripts/prepare_runtime.py leaves the rows empty without them. */
 if(!rows[0].path[0])runtime_fail("the game asked for the system shared fonts: extract them from your own Switch firmware to Odyssey_build/extracted/firmware/shared-fonts (scripts/extract_shared_fonts.py) and run scripts/prepare_runtime.py again");
 uint64_t total=0;for(int i=0;i<SHARED_FONT_COUNT;i++)total+=rows[i].file_bytes;
 region=malloc(total);need(region!=NULL,"shared font memory");
 uint64_t at=0;
 for(int i=0;i<SHARED_FONT_COUNT;i++){
  /* TOTK_SHARED_FONTS=<dir>: the same verified files in another directory (iOS: copied into the app's Documents). */
  char path[4096];const char *dir=getenv("TOTK_SHARED_FONTS"),*base=strrchr(rows[i].path,'/');
  if(dir)need(snprintf(path,sizeof path,"%s/%s",dir,base?base+1:rows[i].path)<(int)sizeof path,"shared font path");
  FILE *f=fopen(dir?path:rows[i].path,"rb");need(f!=NULL,"open shared font");
  need(fread(region+at,1,rows[i].file_bytes,f)==rows[i].file_bytes&&fgetc(f)==EOF,"shared font size");fclose(f);
  uint8_t d[32];char hex[65];CC_SHA256(region+at,(CC_LONG)rows[i].file_bytes,d);for(int k=0;k<32;k++)snprintf(hex+k*2,3,"%02x",d[k]);
  need(!strcmp(hex,rows[i].sha256),"shared font integrity mismatch");
  /* BFTTF stores each big-endian payload word XORed with the key encoded in
     its first word. The Switch pl service exposes decoded sfnt bytes. */
  uint8_t *font=region+at+8,*header=region+at;
  uint32_t encoded=((uint32_t)header[0]<<24)|((uint32_t)header[1]<<16)|((uint32_t)header[2]<<8)|header[3];
  uint32_t key=encoded^0x7f9a0218u;
  need(rows[i].font_bytes+8==rows[i].file_bytes,"shared font BFTTF length");
  for(uint64_t j=0;j<rows[i].font_bytes;j++)font[j]^=(uint8_t)(key>>(24-8*(j&3)));
  need((font[0]==0&&font[1]==1&&font[2]==0&&font[3]==0)||
       (font[0]=='O'&&font[1]=='T'&&font[2]=='T'&&font[3]=='O'),"shared font decoded sfnt header");
  offsets[i]=at+8;at+=rows[i].file_bytes;
 }
 fprintf(stderr,"[totk] shared fonts loaded: %d fonts, %llu bytes\n",SHARED_FONT_COUNT,(unsigned long long)total);
}
static int valid(int type){if(type<0||type>=SHARED_FONT_COUNT)runtime_fail("invalid shared font type");pthread_once(&once,load);return type;}
static int load_state(int type){valid(type);return 1;}   /* SharedFontLoadState_Loaded */
static const void *address(int type){return region+offsets[valid(type)];}
static size_t size(int type){return (size_t)rows[valid(type)].font_bytes;}
void *runtime_font_override(const char *name){
 static const struct{const char *name;void *fn;} entries[]={
  {"_ZN2nn2pl22GetSharedFontLoadStateENS0_14SharedFontTypeE",load_state},
  {"_ZN2nn2pl20GetSharedFontAddressENS0_14SharedFontTypeE",address},
  {"_ZN2nn2pl17GetSharedFontSizeENS0_14SharedFontTypeE",size}};
 for(unsigned i=0;i<sizeof(entries)/sizeof(*entries);i++)if(!strcmp(name,entries[i].name))return entries[i].fn;return NULL;
}
#elif defined(GAME_MK8DX)
/* nn::pl shared fonts: the verified system BFTTF files laid out back to back as in the pl shared memory.
   GetSharedFontAddress points 8 bytes past each file start (after the BFTTF header), as the SDK adds the
   service-provided offset to the shared memory base; the size is the decoded font size. */
#include "runtime.h"
#include "shared_fonts_config.h"
#include <CommonCrypto/CommonDigest.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct{const char *path;uint64_t file_bytes,font_bytes;const char *sha256;} FontRow;
static const FontRow rows[SHARED_FONT_COUNT]={SHARED_FONT_ROWS};
static uint8_t *region;static uint64_t offsets[SHARED_FONT_COUNT];
static pthread_once_t once=PTHREAD_ONCE_INIT;
static void need(int c,const char *m){if(!c)runtime_fail(m);}
static void load(void){
 /* Bayonetta 3: the NSPs do not carry the system fonts; scripts/prepare_runtime.py leaves the rows empty without them. */
 if(!rows[0].path[0])runtime_fail("the game asked for the system shared fonts: extract them from your own Switch firmware to <work>/extracted/firmware/shared-fonts (games/totk/scripts/extract_shared_fonts.py) and run scripts/prepare_runtime.py again");
 uint64_t total=0;for(int i=0;i<SHARED_FONT_COUNT;i++)total+=rows[i].file_bytes;
 region=malloc(total);need(region!=NULL,"shared font memory");
 uint64_t at=0;
 for(int i=0;i<SHARED_FONT_COUNT;i++){
  /* TOTK_SHARED_FONTS=<dir>: the same verified files in another directory (iOS: copied into the app's Documents). */
  char path[4096];const char *dir=getenv("TOTK_SHARED_FONTS"),*base=strrchr(rows[i].path,'/');
  if(dir)need(snprintf(path,sizeof path,"%s/%s",dir,base?base+1:rows[i].path)<(int)sizeof path,"shared font path");
  FILE *f=fopen(dir?path:rows[i].path,"rb");need(f!=NULL,"open shared font");
  need(fread(region+at,1,rows[i].file_bytes,f)==rows[i].file_bytes&&fgetc(f)==EOF,"shared font size");fclose(f);
  uint8_t d[32];char hex[65];CC_SHA256(region+at,(CC_LONG)rows[i].file_bytes,d);for(int k=0;k<32;k++)snprintf(hex+k*2,3,"%02x",d[k]);
  need(!strcmp(hex,rows[i].sha256),"shared font integrity mismatch");
  /* BFTTF stores each big-endian payload word XORed with the key encoded in
     its first word. The Switch pl service exposes decoded sfnt bytes. */
  uint8_t *font=region+at+8,*header=region+at;
  uint32_t encoded=((uint32_t)header[0]<<24)|((uint32_t)header[1]<<16)|((uint32_t)header[2]<<8)|header[3];
  uint32_t key=encoded^0x7f9a0218u;
  need(rows[i].font_bytes+8==rows[i].file_bytes,"shared font BFTTF length");
  for(uint64_t j=0;j<rows[i].font_bytes;j++)font[j]^=(uint8_t)(key>>(24-8*(j&3)));
  need((font[0]==0&&font[1]==1&&font[2]==0&&font[3]==0)||
       (font[0]=='O'&&font[1]=='T'&&font[2]=='T'&&font[3]=='O'),"shared font decoded sfnt header");
  offsets[i]=at+8;at+=rows[i].file_bytes;
 }
 fprintf(stderr,"[totk] shared fonts loaded: %d fonts, %llu bytes\n",SHARED_FONT_COUNT,(unsigned long long)total);
}
static int valid(int type){if(type<0||type>=SHARED_FONT_COUNT)runtime_fail("invalid shared font type");pthread_once(&once,load);return type;}
static void request_load(int type){valid(type);}
static int load_state(int type){valid(type);return 1;}   /* SharedFontLoadState_Loaded */
static const void *address(int type){return region+offsets[valid(type)];}
static size_t size(int type){return (size_t)rows[valid(type)].font_bytes;}

typedef struct {
    int32_t type;
    int32_t pad;
    const void *address;
    size_t size;
} SharedFontData;

static unsigned char get_shared_font(int *loaded_count, SharedFontData *out, int max_count, uint64_t language_code) {
    (void)language_code;
    if (!loaded_count || !out || max_count <= 0) return 0;
    int count = max_count < SHARED_FONT_COUNT ? max_count : SHARED_FONT_COUNT;
    for (int i = 0; i < count; i++) {
        out[i].type = valid(i);
        out[i].pad = 0;
        out[i].address = address(i);
        out[i].size = size(i);
    }
    *loaded_count = count;
    return 1;
}

static unsigned char get_shared_font_priority(int *loaded_count, int *types, const void **addresses, size_t *sizes, int max_count, uint64_t language_code) {
    (void)language_code;
    if (!loaded_count || max_count <= 0) return 0;
    int count = max_count < SHARED_FONT_COUNT ? max_count : SHARED_FONT_COUNT;
    for (int i = 0; i < count; i++) {
        if (types) types[i] = valid(i);
        if (addresses) addresses[i] = address(i);
        if (sizes) sizes[i] = size(i);
    }
    *loaded_count = count;
    return 1;
}

static unsigned char is_vr_mode(void) { return 0; }
static void vr_nop(void) {}
static unsigned char is_ounce(void) { return 0; }

void *runtime_font_override(const char *name){
 static const struct{const char *name;void *fn;} entries[]={
  {"_ZN2nn2pl21RequestSharedFontLoadENS0_14SharedFontTypeE",request_load},
  {"_ZN2nn2pl22GetSharedFontLoadStateENS0_14SharedFontTypeE",load_state},
  {"_ZN2nn2pl20GetSharedFontAddressENS0_14SharedFontTypeE",address},
  {"_ZN2nn2pl17GetSharedFontSizeENS0_14SharedFontTypeE",size},
  {"_ZN2nn2pl13GetSharedFontEPiPNS0_14SharedFontDataEiNS_8settings12LanguageCodeE",get_shared_font},
  {"_ZN2nn2pl30GetSharedFontInOrderOfPriorityEPiPNS0_14SharedFontTypeEPPKvPmiNS_8settings12LanguageCodeE",get_shared_font_priority},
  {"_ZN2nn2pl39GetSharedFontInOrderOfPriorityForSystemEPiPNS0_23SharedFontTypeForSystemEPPKvPmiNS_8settings12LanguageCodeE",get_shared_font_priority},
  {"_ZN2nn2pl8IsVrModeEv",is_vr_mode},
  {"_ZN2nn2pl11BeginVrModeEv",vr_nop},
  {"_ZN2nn2pl9EndVrModeEv",vr_nop},
  {"_ZN2nn2pl16IsRunningOnOunceEv",is_ounce}};
 for(unsigned i=0;i<sizeof(entries)/sizeof(*entries);i++)if(!strcmp(name,entries[i].name))return entries[i].fn;return NULL;
}
#else
/* nn::pl shared fonts: the verified system BFTTF files laid out back to back as in the pl shared memory.
   GetSharedFontAddress points 8 bytes past each file start (after the BFTTF header), as the SDK adds the
   service-provided offset to the shared memory base; the size is the decoded font size.
   Firmware files contain XOR-encoded BFTTF payloads. The pl service exposes plain sfnt data after the
   header, so decode the in-memory payload after verifying the original file's hash (as in games/eow).
   Otherwise TOTK mistakes the ciphertext for an encoded font starting at the payload, Decode returns
   NULL, and LoadFont leaves the face name empty. SetFont then fails with 301 and the previous face's
   glyphs get combined with the failed face's layout metrics (#1398 / PR #2145). */
#include "runtime.h"
#include "game_data.h"
#include "../zeldaVR/gfx/vr_labo.h"
#include <CommonCrypto/CommonDigest.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* The six verified files: name, size, decoded font size and SHA-256 from shared-fonts.txt in the game data folder
   (game_data.h, scripts/prepare_shared_fonts.py), read with the fonts. */
#define SHARED_FONT_COUNT 6
typedef struct{const char *path;uint64_t file_bytes,font_bytes;const char *sha256;} FontRow;
static FontRow rows[SHARED_FONT_COUNT];
static uint8_t *region;static uint64_t offsets[SHARED_FONT_COUNT];
static pthread_once_t once=PTHREAD_ONCE_INIT;
static void need(int c,const char *m){if(!c)runtime_fail(m);}
static void load(void){
 uint64_t total=0;
 for(int i=0;i<SHARED_FONT_COUNT;i++){char key[32];
  snprintf(key,sizeof key,"FONT%d_FILE",i);rows[i].path=runtime_game_text("shared-fonts.txt",key);need(!strchr(rows[i].path,'/'),"shared font file name");
  snprintf(key,sizeof key,"FONT%d_FILE_BYTES",i);rows[i].file_bytes=runtime_game_number("shared-fonts.txt",key);
  snprintf(key,sizeof key,"FONT%d_FONT_BYTES",i);rows[i].font_bytes=runtime_game_number("shared-fonts.txt",key);
  snprintf(key,sizeof key,"FONT%d_SHA256",i);rows[i].sha256=runtime_game_sha256("shared-fonts.txt",key);
  need(rows[i].file_bytes==rows[i].font_bytes+8&&rows[i].file_bytes<(64u<<20),"shared font sizes");total+=rows[i].file_bytes;}
 region=malloc(total);need(region!=NULL,"shared font memory");
 uint64_t at=0;
 for(int i=0;i<SHARED_FONT_COUNT;i++){
  /* TOTK_SHARED_FONTS=<dir>: the same verified files in another directory (iOS: copied into the app's Documents). */
  char path[4096];const char *dir=getenv("TOTK_SHARED_FONTS");if(!dir||!*dir)dir="extracted/firmware/shared-fonts";
  need(snprintf(path,sizeof path,"%s/%s",dir,rows[i].path)<(int)sizeof path,"shared font path");
  FILE *f=fopen(path,"rb");need(f!=NULL,"open shared font");
  need(fread(region+at,1,rows[i].file_bytes,f)==rows[i].file_bytes&&fgetc(f)==EOF,"shared font size");fclose(f);
  uint8_t d[32];char hex[65];CC_SHA256(region+at,(CC_LONG)rows[i].file_bytes,d);for(int k=0;k<32;k++)snprintf(hex+k*2,3,"%02x",d[k]);
  need(!strcmp(hex,rows[i].sha256),"shared font integrity mismatch");
  uint8_t *file=region+at;
  need(rows[i].font_bytes>=12&&rows[i].font_bytes%4==0,"shared font payload size");
  uint32_t key=((uint32_t)file[0]<<24|(uint32_t)file[1]<<16|(uint32_t)file[2]<<8|file[3])^0x7f9a0218u;
  uint32_t decoded=((uint32_t)file[4]<<24|(uint32_t)file[5]<<16|(uint32_t)file[6]<<8|file[7])^key;
  need(decoded==rows[i].font_bytes,"shared font header");
  for(uint64_t k=8;k<rows[i].file_bytes;k+=4)for(int b=0;b<4;b++)file[k+b]^=(uint8_t)(key>>(24-8*b));
  need(!memcmp(file+8,"\0\1\0\0",4)||!memcmp(file+8,"OTTO",4),"shared font is not sfnt after decoding");
  offsets[i]=at+8;at+=rows[i].file_bytes;
 }
 fprintf(stderr,"[totk] shared fonts loaded: %d fonts, %llu bytes\n",SHARED_FONT_COUNT,(unsigned long long)total);
}
static int valid(int type){if(type<0||type>=SHARED_FONT_COUNT)runtime_fail("invalid shared font type");pthread_once(&once,load);return type;}
static int load_state(int type){valid(type);return 1;}   /* SharedFontLoadState_Loaded */
static const void *address(int type){return region+offsets[valid(type)];}
static size_t size(int type){return (size_t)rows[valid(type)].font_bytes;}
#if defined(GAME_SPLR) || defined(GAME_WONDER2)
/* SDK 21's pl, used by Splatoon Raiders (sdk+0x59a2b0, +0x59a670, +0x59a3c0; seedds/nxnative c8521eeb, MIT). The SDK
   opens pl:u for these and aborts when it is absent; answer them from the shared-font region instead. The built-in data
   record is {u8 type, u8 flag, 6 pad, const void *address, u64 size}; the game hands the address to
   ScalableFontEngine::LoadFont, and its main imports ScalableFontEngineHelper::Decode, so the BFTTF header stays (the
   address is the file start, as nxnative's font_skip does when Decode is imported). */
typedef struct { uint8_t type, flag, pad[6]; const void *address; uint64_t size; } pl_builtin_font_t;
static unsigned builtin_font(pl_builtin_font_t *out, int type) {
    if (type < 0 || type >= SHARED_FONT_COUNT) {
#ifdef GAME_WONDER2
        fprintf(stderr, "[font] built-in font %d asked: none on the host\n", type);
#endif
        return 0;
    }
    valid(type);
    *out = (pl_builtin_font_t){ .type = (uint8_t)type, .address = region + offsets[type] - 8,
                                .size = rows[type].font_bytes + 8 };
#ifdef GAME_WONDER2
    /* Wonder imports no nn::font decoder and reads the data itself: hand it the TTF past the 8-byte BFTTF header. */
    out->address = region + offsets[type]; out->size = rows[type].font_bytes;
    { static unsigned seen; if (!(seen & 1u << type)) { seen |= 1u << type; fprintf(stderr, "[font] built-in font %d asked: TTF, %llu bytes\n", type, (unsigned long long)out->size); } }
#endif
    return 1;
}
static unsigned builtin_font_nx(pl_builtin_font_t *out, int type, unsigned b) { (void)b; return builtin_font(out, type); }
static unsigned builtin_font_set(int *count, pl_builtin_font_t *out, const uint8_t *types, int n, uint64_t lang, unsigned b) {
    (void)lang; (void)b; int k = 0;
    for (int i = 0; i < n; i++) k += (int)builtin_font(&out[k], types[i]);
    *count = k;
    return k > 0;
}
/* SDK 21 GetSharedFont returns the number of records written. The address
   for each record points past the 8-byte header. */
typedef struct { uint32_t type, pad; const void *address; size_t size; } pl_font_data_t;
static unsigned all_fonts(int *count, pl_font_data_t *out, int max, uint64_t lang) {
    (void)lang;
    if (!count || !out || max <= 0) return 0;
    int n = max < SHARED_FONT_COUNT ? max : SHARED_FONT_COUNT;
    for (int t = 0; t < n; t++) {
        valid(t);
        out[t] = (pl_font_data_t){ (uint32_t)t, 0, region + offsets[t], (size_t)rows[t].font_bytes };
    }
    *count = n;
    return 1;
}
static void request_nx_font(void *buf, size_t bytes) { (void)buf; (void)bytes; }
static unsigned char running_on_ounce(void) { return 0; }
#endif
#if defined(GAME_BOTW) || defined(GAME_BOTW2)
/* SDK 7 (Breath of the Wild 1.6.0, botw.md): it asks for each font to be loaded before reading it; the fonts are loaded at
   startup. Labo's display mode is supplied by the optional Mac VR integration. */
static void request_load(int type){(void)type;}
static unsigned char vr_mode(void){return 0;}
static void vr_mode_change(void){} /* Game Labo cannot control our renderer. */
/* The options' VR mode first asks nn::pctl::CheckStereoVisionPermission(false) (1.6.0 main+0xf8bb4c, +0x11a109c). The
   SDK's own one calls into a parental-control session the host never opened and crashed. It is a bool, true = permitted
   (as in games/ssbu). The game option is always unavailable, including our VR
   and explicit research sessions. Our stereo renderer has a separate entry. */
/* 1.9.0 asks whether it runs on a Switch 2 ("Ounce"): no, it gets the original Switch's paths. */
static unsigned char running_on_ounce(void){return 0;}   /* the Switch 2 Edition (GAME_BOTW2) does not ask */
#endif
void *runtime_font_override(const char *name){
 static const struct{const char *name;void *fn;} entries[]={
  {"_ZN2nn2pl22GetSharedFontLoadStateENS0_14SharedFontTypeE",load_state},
  {"_ZN2nn2pl20GetSharedFontAddressENS0_14SharedFontTypeE",address},
  {"_ZN2nn2pl17GetSharedFontSizeENS0_14SharedFontTypeE",size}
#if defined(GAME_SPLR) || defined(GAME_WONDER2)
  ,{"_ZN2nn2pl18GetBuiltInFontDataEPNS0_17BuiltInFontDataNxENS0_17BuiltInFontTypeNxEb",builtin_font_nx},
  {"_ZN2nn2pl18GetBuiltInFontDataEPNS0_20BuiltInFontDataOunceENS0_20BuiltInFontTypeOunceEb",builtin_font_nx},
  {"_ZN2nn2pl21GetBuiltInFontDataSetEPiPNS0_20BuiltInFontDataOunceEPKNS0_20BuiltInFontTypeOunceEiNS_8settings12LanguageCodeEb",builtin_font_set},
  {"_ZN2nn2pl21GetBuiltInFontDataSetEPiPNS0_17BuiltInFontDataNxEPKNS0_17BuiltInFontTypeNxEiNS_8settings12LanguageCodeEb",builtin_font_set},
  {"_ZN2nn2pl13GetSharedFontEPiPNS0_14SharedFontDataEiNS_8settings12LanguageCodeE",all_fonts},
  {"_ZN2nn2pl17RequestLoadNxFontEPvm",request_nx_font},
  {"_ZN2nn2pl16IsRunningOnOunceEv",running_on_ounce},
#endif
#if defined(GAME_BOTW) || defined(GAME_BOTW2)
  ,{"_ZN2nn2pl21RequestSharedFontLoadENS0_14SharedFontTypeE",request_load},{"_ZN2nn2pl8IsVrModeEv",vr_mode},
  {"_ZN2nn2pl11BeginVrModeEv",vr_mode_change},{"_ZN2nn2pl9EndVrModeEv",vr_mode_change},
  {"_ZN2nn4pctl27CheckStereoVisionPermissionEb",vr_labo_option_permitted},
  {"_ZN2nn2pl16IsRunningOnOunceEv",running_on_ounce}
#endif
  };
 for(unsigned i=0;i<sizeof(entries)/sizeof(*entries);i++)if(!strcmp(name,entries[i].name))return entries[i].fn;return NULL;
}
#endif
#endif
#endif
#endif
#endif
#endif
