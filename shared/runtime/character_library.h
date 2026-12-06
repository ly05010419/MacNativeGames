/* What the 角色替换 page (character_tab.h) knows of the mods it downloaded, from data only (user 2026-12-05: "可以下载多个
   模型 但是 只能激活一个", then "b": one playable character and one model at a time, and "我的模型" with 删除):
   - the downloads: <data>/mod-downloads/<GameBanana id>/<file>, with .mng.json beside it, the GameBanana record the page
     showed (name, pictures, submitter, tags) and its category (the page's category id, or GameBanana's _aCategory for a
     download made before the record was kept);
   - the library: the mod tool names a mod after the file it came from (its name without the extension; a package's
     parts "<that> / <part>"), so a library mod of that name came from that download;
   - in the game: `tab mods live` says how many of each mod's paths the folder the game reads lists in its manifest.
   A download's state: DOWNLOADED (the file, nothing in the library), OFF (in the library, switched off), PENDING (on,
   but the game does not have it yet: the library changed since the last apply, or a path of it is not in the game's
   folder), LIVE (on, applied, every path of it in the game's folder), UNUSABLE (in the library, but the mod tool cannot
   switch it on and switching on would not try again: 2026-12-06, Nayru Water Dress, made for 1.1, showed 使用 and
   then an English refusal). The page uses one per category: using one switches
   off the others of its category (never a mod the page did not download); two copies of one file (a reinstall) are
   merged into the newest. Plain Foundation: tests/test_cheats.py compiles it on its own. */
#pragma once
#import <Foundation/Foundation.h>

enum { CHARACTER_DOWNLOADED = 1, CHARACTER_OFF, CHARACTER_PENDING, CHARACTER_LIVE, CHARACTER_UNUSABLE };
#define CHARACTER_META @".mng.json"

/* GameBanana id → {stems: [file names without extension], meta: the kept record or NSNull}. */
static NSDictionary<NSNumber *, NSDictionary *> *character_library_downloads(NSString *data) {
 NSFileManager *fm=NSFileManager.defaultManager;NSString *dir=[data stringByAppendingPathComponent:@"mod-downloads"];
 NSMutableDictionary *out=[NSMutableDictionary dictionary];
 for(NSString *gb in [fm contentsOfDirectoryAtPath:dir error:NULL]?:@[]){
  if(gb.longLongValue<=0||![gb isEqualToString:[NSString stringWithFormat:@"%lld",gb.longLongValue]])continue;
  NSString *folder=[dir stringByAppendingPathComponent:gb];NSMutableArray<NSString *> *stems=[NSMutableArray array];
  for(NSString *f in [[fm contentsOfDirectoryAtPath:folder error:NULL]?:@[] sortedArrayUsingSelector:@selector(compare:)])
   if(![f hasPrefix:@"."]&&f.stringByDeletingPathExtension.length)[stems addObject:f.stringByDeletingPathExtension];
  if(!stems.count)continue;
  NSData *bytes=[NSData dataWithContentsOfFile:[folder stringByAppendingPathComponent:CHARACTER_META]];
  id meta=bytes?[NSJSONSerialization JSONObjectWithData:bytes options:0 error:NULL]:nil;
  out[@(gb.longLongValue)]=@{@"stems":stems,@"meta":[meta isKindOfClass:NSDictionary.class]?meta:NSNull.null};
 }
 return out;
}
static NSDictionary *character_library_meta(NSDictionary *download) {
 return [download[@"meta"] isKindOfClass:NSDictionary.class]?download[@"meta"]:nil;
}
static NSNumber *character_library_category(NSDictionary *download) {
 id c=character_library_meta(download)[@"category"];return [c isKindOfClass:NSNumber.class]?c:nil;
}

/* The page's category of a GameBanana record: the one of tops (the page's two, Playable Characters and Models) among
   its own category, the one above it and its root (2026-12-05: Linkle's own category was "Linkle Port Add-ons", 40593,
   below Playable Characters, 36350; taken as its category, it was never one with Rico's and both stayed in use); nil
   when none of them is (the page then asks GameBanana for the parents). */
static NSNumber *character_library_top(NSDictionary *record, NSSet<NSNumber *> *tops) {
 for(NSString *key in @[@"_aCategory",@"_aSuperCategory",@"_aRootCategory"]){
  id c=[record[key] isKindOfClass:NSDictionary.class]?record[key][@"_idRow"]:nil;
  if([c isKindOfClass:NSNumber.class]&&[tops containsObject:c])return c;
 }
 return nil;
}
static BOOL character_library_known(NSDictionary *download, NSSet<NSNumber *> *tops) {   /* its kept record has one of tops */
 NSNumber *c=character_library_category(download);return c&&[tops containsObject:c];
}

/* GameBanana id → {state, ids (library order), on (the switched-on ones), keep (the newest of each name), dupes (older
   copies of a name), wear (what to wear to see it, "" when it changes no armor piece), why (the mod tool's line for a
   newest copy it cannot switch on, "" when every one can)}. mods: the mod tool's list ({id, name, enabled, valid, why,
   retry}; one without valid counts as valid); live: {id: {files, in_game}}; pending: the library changed since the
   last apply. */
static NSDictionary<NSNumber *, NSDictionary *> *character_library_state(NSDictionary<NSNumber *, NSDictionary *> *downloads, NSArray *mods, NSDictionary *live, BOOL pending) {
 NSMutableDictionary *out=[NSMutableDictionary dictionary];
 for(NSNumber *gb in downloads){
  NSMutableArray<NSString *> *ids=[NSMutableArray array],*on=[NSMutableArray array],*dupes=[NSMutableArray array];
  NSMutableDictionary<NSString *, NSString *> *newest=[NSMutableDictionary dictionary];
  for(NSDictionary *m in [mods isKindOfClass:NSArray.class]?mods:@[]){
   if(![m isKindOfClass:NSDictionary.class]||![m[@"name"] isKindOfClass:NSString.class]||![m[@"id"] isKindOfClass:NSString.class])continue;
   BOOL ours=NO;
   for(NSString *stem in downloads[gb][@"stems"])ours|=[m[@"name"] isEqualToString:stem]||[m[@"name"] hasPrefix:[stem stringByAppendingString:@" / "]];
   if(!ours)continue;
   [ids addObject:m[@"id"]];if([m[@"enabled"] boolValue])[on addObject:m[@"id"]];
   if(newest[m[@"name"]])[dupes addObject:newest[m[@"name"]]];
   newest[m[@"name"]]=m[@"id"];
  }
  NSMutableArray<NSString *> *keep=[NSMutableArray array];for(NSString *i in ids)if(![dupes containsObject:i])[keep addObject:i];
  NSString *why=@"";BOOL usable=NO;   /* a newest copy the mod tool switches on, or tries to (tab mods: valid, retry, why) */
  for(NSDictionary *m in [mods isKindOfClass:NSArray.class]?mods:@[]){
   if(![m isKindOfClass:NSDictionary.class]||![keep containsObject:m[@"id"]])continue;
   const BOOL valid=!m[@"valid"]||[m[@"valid"] boolValue];usable|=valid||[m[@"retry"] boolValue];
   if(!valid&&!why.length&&[m[@"why"] isKindOfClass:NSString.class])why=m[@"why"];
  }
  BOOL inGame=on.count>0;
  for(NSString *i in on){NSDictionary *l=[live[i] isKindOfClass:NSDictionary.class]?live[i]:nil;
   inGame&=[l[@"files"] intValue]>0&&[l[@"in_game"] intValue]==[l[@"files"] intValue];}
  const int state=!ids.count?CHARACTER_DOWNLOADED:!on.count?(usable?CHARACTER_OFF:CHARACTER_UNUSABLE):(!pending&&inGame)?CHARACTER_LIVE:CHARACTER_PENDING;
  NSMutableArray<NSString *> *wear=[NSMutableArray array];   /* what to wear to see it (tab mods live outfits: mod_outfits.wear) */
  for(NSString *i in keep){id w=[live[i] isKindOfClass:NSDictionary.class]?live[i][@"wear"]:nil;
   if([w isKindOfClass:NSString.class]&&[w length]&&![wear containsObject:w])[wear addObject:w];}
  out[gb]=@{@"state":@(state),@"ids":ids,@"on":on,@"keep":keep,@"dupes":dupes,@"wear":[wear componentsJoinedByString:@" · "],@"why":why};
 }
 return out;
}

/* The library changes for 使用 (use) or 停用 (not use) of gb: {on: [ids], off: [ids]}. Using switches on its newest
   copies and off its older copies and every switched-on mod of another download of its category. */
static NSDictionary<NSString *, NSArray<NSString *> *> *character_library_switch(NSDictionary<NSNumber *, NSDictionary *> *downloads, NSDictionary<NSNumber *, NSDictionary *> *library, NSNumber *gb, BOOL use) {
 NSMutableArray<NSString *> *on=[NSMutableArray array],*off=[NSMutableArray array];
 NSDictionary *mine=library[gb];
 if(!use){[off addObjectsFromArray:mine[@"on"]?:@[]];return @{@"on":on,@"off":off};}
 for(NSString *i in mine[@"keep"])if(![mine[@"on"] containsObject:i])[on addObject:i];
 for(NSString *i in mine[@"on"])if([mine[@"dupes"] containsObject:i])[off addObject:i];
 NSNumber *category=character_library_category(downloads[gb]);
 for(NSNumber *other in [library.allKeys sortedArrayUsingSelector:@selector(compare:)]){
  if([other isEqual:gb]||!category||![character_library_category(downloads[other]) isEqual:category])continue;
  [off addObjectsFromArray:library[other][@"on"]?:@[]];
 }
 return @{@"on":on,@"off":off};
}

/* The download in use in a category (PENDING or LIVE), or nil: the page's 当前 line. */
static NSNumber *character_library_current(NSDictionary<NSNumber *, NSDictionary *> *downloads, NSDictionary<NSNumber *, NSDictionary *> *library, NSNumber *category) {
 for(NSNumber *gb in [library.allKeys sortedArrayUsingSelector:@selector(compare:)]){
  const int s=[library[gb][@"state"] intValue];
  if((s==CHARACTER_PENDING||s==CHARACTER_LIVE)&&[character_library_category(downloads[gb]) isEqual:category])return gb;
 }
 return nil;
}

/* Whether a mod's GameBanana version tags ("Game Version: Version 1.1.1", ...) reach the game's version: no tags, or
   one of them the same or newer. The page asks before a download that does not. */
static BOOL character_library_fits(NSDictionary *record, NSString *game) {
 BOOL tagged=NO;
 for(id tag in [record[@"_aTags"] isKindOfClass:NSArray.class]?record[@"_aTags"]:@[]){
  if(![tag isKindOfClass:NSString.class]||![tag hasPrefix:@"Game Version: Version "])continue;
  tagged=YES;
  if([[tag substringFromIndex:22] compare:game options:NSNumericSearch]!=NSOrderedAscending)return YES;
 }
 return !tagged;
}
