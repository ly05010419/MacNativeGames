/* The settings panel's 角色替换 page (Mac; included by settings_panel.h when the game sets SETTINGS_HAS_CHARACTERS; user
   2026-12-04: "换模型 / 角色…纯换数据，兼容性最好。做 新tab 叫角色替换", and "另加 GameBanana 浏览"). The most liked mods of
   two GameBanana categories of this game (SETTINGS_GAMEBANANA_GAME, SETTINGS_GAMEBANANA_CHARACTERS / _MODELS), read
   from its public API when the page is shown, 20 at a time (更多 reads the next 20). 安装 downloads the mod's file (a
   menu when it has several) into <data>/mod-downloads/<mod id>/ and hands it to the Launcher's own mod tool, as its
   Mods page does (tools/builder_jobs tab mods add, then enable for what it added; the Python and the source folder the
   app was built with, Info.plist MNGBuildPython / MNGSourceRepo): the mod is checked against this version's files there
   and refused in words when it does not fit. The game reads its mods at the start only, and the mod folder may not change
   under a running game, so 重启游戏 closes the game normally (its saves written), then a small script applies the mods
   (tab mods apply) and opens the app again, in the newest save (user 2026-12-04 chose this over swapping mods in a running
   game: the game reads the size table, its text and RSDB only at boot and keeps a worn armor loaded across a save load,
   scratch/runs/2026-12/tkmm/fs1). Nothing is shipped: the list, the pictures and the files come from
   GameBanana on the player's Mac; without the network (or where it is blocked) the page says so and the game is as it
   was. A controller moves over the buttons; A presses. */
#pragma once
#include "character_gamebanana.h"        /* GameBanana's records: what is shown, a download's check, versions, pictures */
#include "exit_reason.h"   /* mng_close_because */
#include "character_parts.h"             /* a download of several mods: the parts the player chooses */
#include "character_library.h"           /* what the page downloaded, in the library and in the game (one in use per category) */

#define CHARACTER_TAB_PER_PAGE 20
void runtime_front_request_close(void);   /* frontend.m: the window's close, the saves written first */
enum { CHARACTER_TAB_ROW_H = 62, CHARACTER_TAB_GAP = 4, CHARACTER_TAB_SUB_TAG = -7, CHARACTER_TAB_TITLE_TAG = -8 };   /* a row's detail line, its name: below 0, never a row's button (its tag is the row number; 7 and 8 found the buttons of rows 8 and 9 and shrank them, 2026-12-05) */

@interface TOTKCharactersPage:NSView
@property(strong) NSSegmentedControl *kind;
@property(strong) NSTextField *state;
@property(strong) NSButton *more, *restart;
@property(strong) NSScrollView *scroll;
@property(strong) NSMutableArray<NSDictionary *> *records;
@property(strong) NSMutableArray<NSButton *> *installs;
@property(strong) NSScrollView *choice;   /* a mod's files to pick from, over the list (never a pop-up menu: one holds the main thread) */
@property(strong) NSMutableArray<NSButton *> *choiceButtons;
@property(strong) NSArray<NSDictionary *> *choiceFiles;
@property(strong) NSNumber *choiceMod;
@property(strong) NSArray<NSString *> *choiceParts;   /* a download's mods to choose from (character_parts.h), its file */
@property(copy) NSString *choiceTarget;
@property(strong) NSMutableSet<NSString *> *chosen;
@property(strong) NSMutableArray<NSButton *> *partBoxes;
@property(strong) NSButton *partsInstall;
@property(strong) NSTextField *current;   /* 当前：the playable character and the model in use, and whether the game has them */
@property(strong) NSDictionary<NSNumber *, NSDictionary *> *downloads;   /* character_library_downloads */
@property(strong) NSDictionary<NSNumber *, NSDictionary *> *library;     /* character_library_state */
@property(strong) NSMutableDictionary<NSNumber *, NSString *> *notes;    /* a row's own line: why it failed, or the version warning */
@property(strong) NSMutableSet<NSNumber *> *warned;                      /* the version warning shown: the next 下载 goes ahead */
@property(strong) NSMutableArray<NSButton *> *deletes;                   /* 我的模型: each row's 删除 */
@property BOOL pendingApply, libraryRead;   /* the library holds changes the game has not got (tab mods state: not_applied) */
@property(strong) NSURLSessionDownloadTask *download;   /* the file coming down, for its row (progress bar, 取消) */
@property(strong) NSNumber *downloadMod;
@property(copy) NSString *downloadAmount;
@property double downloadFraction;
@property(weak) NSProgressIndicator *downloadBar;
@property(weak) NSButton *downloadCancel;
@property(weak) NSTextField *downloadSub;
@property(strong) NSCache<NSString *, NSImage *> *pictures;
@property(copy) void (^targetsChanged)(void);
@property int page, total, generation;
@property BOOL loading, busy, added;   /* added: a mod went into the library this run (重启游戏 applies it) */
@property(copy) NSString *message, *applied;   /* applied: how the last 重启游戏 went (character_tab_last_apply) */
-(void)refresh;
@end

@implementation TOTKCharactersPage
static NSTextField *character_tab_label(NSString *text, CGFloat size, CGFloat white) {
 NSTextField *l=[NSTextField labelWithString:text];l.font=[NSFont systemFontOfSize:size];
 l.textColor=[NSColor colorWithCalibratedWhite:white alpha:1];l.lineBreakMode=NSLineBreakByTruncatingTail;return l;
}
static NSButton *character_tab_button(NSString *title, id target, SEL action) {
 NSButton *b=[NSButton buttonWithTitle:title target:target action:action];b.controlSize=NSControlSizeSmall;b.font=[NSFont systemFontOfSize:11];
 b.refusesFirstResponder=YES;[b sizeToFit];return b;
}
/* Info.plist of the app this game runs from: the Launcher's tools (build_app.record_update_source). */
static NSString *character_tab_info(NSString *key) {
 id v=NSBundle.mainBundle.infoDictionary[key];return [v isKindOfClass:NSString.class]&&[v length]?v:nil;
}
static NSString *character_tab_data_dir(void) {
 const char *p=getenv("TOTK_PROFILE_DIR");   /* <data>/profile (app/launcher.m) */
 return p&&*p?[@(p) stringByDeletingLastPathComponent]:nil;
}

-(instancetype)initWithFrame:(NSRect)frame{
 if(!(self=[super initWithFrame:frame]))return nil;
 CGFloat W=frame.size.width,H=frame.size.height,top=H-10;
 self.records=[NSMutableArray array];self.installs=[NSMutableArray array];self.pictures=[NSCache new];
 self.notes=[NSMutableDictionary dictionary];self.warned=[NSMutableSet set];self.deletes=[NSMutableArray array];
 NSSegmentedControl *kind=[NSSegmentedControl segmentedControlWithLabels:@[settings_text("可玩角色","Playable characters"),settings_text("模型外观","Models"),settings_text("我的模型","My mods")]
  trackingMode:NSSegmentSwitchTrackingSelectOne target:self action:@selector(kindChanged:)];
 kind.controlSize=NSControlSizeSmall;kind.selectedSegment=0;kind.refusesFirstResponder=YES;[kind sizeToFit];
 kind.frame=NSMakeRect(18,top-kind.frame.size.height,kind.frame.size.width,kind.frame.size.height);[self addSubview:kind];self.kind=kind;
 NSButton *restart=character_tab_button(settings_text("重启游戏让模组生效","Restart the game to use the mods"),self,@selector(restartGame:));
 restart.frame=NSMakeRect(W-14-restart.frame.size.width,top-restart.frame.size.height,restart.frame.size.width,restart.frame.size.height);
 [self addSubview:restart];self.restart=restart;
 NSTextField *current=character_tab_label(@"",11,0.85);
 current.frame=NSMakeRect(NSMaxX(kind.frame)+12,NSMidY(kind.frame)-8,NSMinX(restart.frame)-NSMaxX(kind.frame)-20,16);[self addSubview:current];self.current=current;
 NSTextField *state=character_tab_label(@"",11,0.7);state.frame=NSMakeRect(18,NSMinY(kind.frame)-20,W-36,16);[self addSubview:state];self.state=state;
 NSButton *more=character_tab_button(settings_text("更多","More"),self,@selector(loadMore:));
 more.frame=NSMakeRect(floor((W-more.frame.size.width)/2),6,more.frame.size.width,more.frame.size.height);[self addSubview:more];self.more=more;
 NSScrollView *scroll=[[TOTKPageScroll alloc] initWithFrame:NSMakeRect(0,NSMaxY(more.frame)+4,W,NSMinY(state.frame)-6-NSMaxY(more.frame)-4)];
 scroll.hasVerticalScroller=YES;scroll.autohidesScrollers=YES;scroll.scrollerStyle=NSScrollerStyleOverlay;scroll.drawsBackground=NO;scroll.borderType=NSNoBorder;
 [self addSubview:scroll];self.scroll=scroll;
 self.applied=character_tab_last_apply(character_tab_data_dir());
 restart.toolTip=settings_text("游戏正常关闭，应用模组后重新打开，自动读取最新的存档。还没存的进度会丢：先在游戏里存档",
  "The game closes normally, the mods are applied, and it opens again in your newest save. Progress you have not saved is lost: save first");
 [self refresh];
 return self;
}

-(int)category{return self.kind.selectedSegment==1?SETTINGS_GAMEBANANA_MODELS:SETTINGS_GAMEBANANA_CHARACTERS;}
-(BOOL)mine{return self.kind.selectedSegment==2;}   /* 我的模型: the downloads, not GameBanana's list */
-(void)kindChanged:(id)sender{(void)sender;[self dismissChoice];self.generation++;self.page=0;self.total=0;[self.records removeAllObjects];self.loading=NO;
 if(self.mine){[self showMine];[self readLibrary];return;}
 [self layoutList];[self loadMore:nil];}
/* 我的模型's rows: every download, its kept GameBanana record (or its file's name), by name. */
-(void)showMine{
 NSMutableArray<NSDictionary *> *rows=[NSMutableArray array];
 for(NSNumber *gb in self.downloads){
  NSDictionary *meta=character_library_meta(self.downloads[gb]);NSMutableDictionary *r=[meta mutableCopy]?:[NSMutableDictionary dictionary];
  r[@"_idRow"]=gb;if(![r[@"_sName"] isKindOfClass:NSString.class])r[@"_sName"]=[self.downloads[gb][@"stems"] firstObject]?:gb.stringValue;
  [rows addObject:r];
 }
 [rows sortUsingComparator:^NSComparisonResult(NSDictionary *a,NSDictionary *b){return [a[@"_sName"] localizedStandardCompare:b[@"_sName"]];}];
 [self.records setArray:rows];self.total=(int)rows.count;
 [self layoutList];[self refresh];
}

/* Twice a second with the panel's tick: the first list once the page is on screen, the buttons, the state line. */
-(void)refresh{
 if(!self.mine&&!self.page&&!self.loading&&self.window&&!self.hiddenOrHasHiddenAncestor)[self loadMore:nil];
 if(!self.libraryRead&&self.window&&!self.hiddenOrHasHiddenAncestor)[self readLibrary];
 BOOL tools=character_tab_info(@"MNGBuildPython")&&character_tab_info(@"MNGSourceRepo")&&character_tab_data_dir();
 NSString *line=self.message?:(self.loading?settings_text("正在读取 GameBanana…","Reading GameBanana…")
  :[NSString stringWithFormat:@"%@%@",self.applied?[self.applied stringByAppendingString:@" · "]:@"",
    self.mine?[NSString stringWithFormat:settings_text("下载过的模型 %lu 个 · 每类只能用一个","%lu downloaded · one in use per kind"),(unsigned long)self.records.count]
    :[NSString stringWithFormat:settings_text("GameBanana 点赞最多 · 已列出 %lu / %d 个","GameBanana, most liked · %lu of %d listed"),(unsigned long)self.records.count,self.total]]);
 if(!tools)line=settings_text("这个 App 不是用 MNG Launcher 打包的，不能在这里安装模组","This app was not built by MNG Launcher: mods cannot be installed here");
 self.state.stringValue=line;self.state.toolTip=line;
 self.more.hidden=self.mine||self.choice;self.more.enabled=!self.mine&&!self.loading&&(int)self.records.count<self.total;
 self.restart.enabled=(self.added||self.pendingApply)&&!self.busy;
 for(NSButton *b in self.installs)b.enabled=b==self.downloadCancel||(tools&&!self.busy&&b.action);   /* a download's 取消 stays */
 for(NSButton *b in self.deletes)b.enabled=tools&&!self.busy&&!self.downloadMod;
 self.current.stringValue=[self currentLine];self.current.toolTip=self.current.stringValue;
}
/* 当前：角色 X（已生效）· 外观 原版 — from the library and the game's folder (character_library_current). */
-(NSString *)currentLine{
 NSMutableArray<NSString *> *parts=[NSMutableArray array];
 for(int k=0;k<2;k++){
  NSNumber *category=@(k?SETTINGS_GAMEBANANA_MODELS:SETTINGS_GAMEBANANA_CHARACTERS);
  NSNumber *gb=character_library_current(self.downloads,self.library,category);
  NSString *name=gb?([character_library_meta(self.downloads[gb])[@"_sName"] isKindOfClass:NSString.class]?character_library_meta(self.downloads[gb])[@"_sName"]:[self.downloads[gb][@"stems"] firstObject]):nil;
  NSString *what=k?settings_text("外观","Model"):settings_text("角色","Character");
  [parts addObject:!gb?[NSString stringWithFormat:settings_text("%@：原版","%@: original"),what]
   :[NSString stringWithFormat:settings_text("%@：%@（%@）","%@: %@ (%@)"),what,name,[self.library[gb][@"state"] intValue]==CHARACTER_LIVE?settings_text("已生效","in the game"):settings_text("重启后生效","after a restart")]];
 }
 return [parts componentsJoinedByString:@" · "];
}
/* The library as the mod tool reads it with what the game's folder holds (tab mods live), off the main thread: a
   download made before its record was kept gets it from GameBanana (its category above all), older copies of one file
   are merged into the newest (the newest switched on when an older one was); then every row, the 当前 line, 我的模型. */
-(void)readLibrary{
 self.libraryRead=YES;NSString *data=character_tab_data_dir();
 if(!data||!character_tab_info(@"MNGBuildPython")||!character_tab_info(@"MNGSourceRepo"))return;
 __weak TOTKCharactersPage *weakSelf=self;
 dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY,0),^{
  NSDictionary *downloads=character_library_downloads(data);
  for(NSNumber *gb in downloads)if(!character_library_known(downloads[gb],character_tab_tops()))character_tab_keep_record(data,gb,character_tab_profile(gb),nil);
  downloads=character_library_downloads(data);
  NSString *error=nil;NSDictionary *state=nil;NSDictionary *library=nil;BOOL pending=NO;
  for(int pass=0;pass<2;pass++){
   state=character_tab_tool(@"live",@{@"outfits":@YES},&error);if(!state)return;
   pending=[state[@"not_applied"] isKindOfClass:NSString.class]&&[state[@"not_applied"] length]>0;
   NSArray *mods=state[@"mods"];NSDictionary *live=[state[@"live"] isKindOfClass:NSDictionary.class]?state[@"live"]:@{};
   library=character_library_state(downloads,mods,live,pending);
   BOOL merged=NO;
   for(NSNumber *gb in library)for(NSString *old in library[gb][@"dupes"]){
    if([library[gb][@"on"] containsObject:old])for(NSString *keep in library[gb][@"keep"])character_tab_tool(@"enable",@{@"mod":keep,@"on":@YES},&error);
    merged|=character_tab_tool(@"remove",@{@"mod":old},&error)!=nil;
   }
   if(!merged)break;
  }
  dispatch_async(dispatch_get_main_queue(),^{TOTKCharactersPage *p=weakSelf;if(!p)return;
   p.downloads=downloads;p.library=library;p.pendingApply=pending;
   if(p.mine&&!p.choice)[p showMine];
   else for(NSButton *b in p.installs)if(b!=p.downloadCancel)[p setRowButton:b];
   [p refresh];if(p.targetsChanged)p.targetsChanged();});
 });
}
/* A download's GameBanana record (ProfilePage: name, pictures, submitter, tags, _aCategory), off the main thread; nil
   without the network. */
static NSDictionary *character_tab_profile(NSNumber *gb) {
 NSData *bytes=[NSData dataWithContentsOfURL:[NSURL URLWithString:[NSString stringWithFormat:@"https://gamebanana.com/apiv11/Mod/%@/ProfilePage",gb]]];
 id json=bytes?[NSJSONSerialization JSONObjectWithData:bytes options:0 error:NULL]:nil;
 return [json isKindOfClass:NSDictionary.class]?json:nil;
}
static NSSet<NSNumber *> *character_tab_tops(void){return [NSSet setWithObjects:@(SETTINGS_GAMEBANANA_CHARACTERS),@(SETTINGS_GAMEBANANA_MODELS),nil];}
/* The page's category of a record GameBanana gave (off the main thread): character_library_top, else up its parents
   (ModCategory _idParentCategoryRow, at most 6 steps); nil when it is under neither. */
static NSNumber *character_tab_top_category(NSDictionary *record) {
 NSNumber *top=character_library_top(record,character_tab_tops());if(top)return top;
 id walk=[record[@"_aCategory"] isKindOfClass:NSDictionary.class]?record[@"_aCategory"][@"_idRow"]:nil;
 for(int n=0;[walk isKindOfClass:NSNumber.class]&&[walk intValue]>0&&n<6;n++){
  NSData *bytes=[NSData dataWithContentsOfURL:[NSURL URLWithString:[NSString stringWithFormat:@"https://gamebanana.com/apiv11/ModCategory/%@?_csvProperties=_idParentCategoryRow",walk]]];
  id json=bytes?[NSJSONSerialization JSONObjectWithData:bytes options:0 error:NULL]:nil;
  walk=[json isKindOfClass:NSDictionary.class]?json[@"_idParentCategoryRow"]:nil;
  if([walk isKindOfClass:NSNumber.class]&&[character_tab_tops() containsObject:walk])return walk;
 }
 return nil;
}
/* <data>/mod-downloads/<gb>/.mng.json: the record the page showed and its category (the page's, or found from GameBanana's). */
static void character_tab_keep_record(NSString *data, NSNumber *gb, NSDictionary *record, NSNumber *category) {
 if(!record)return;
 NSMutableDictionary *meta=[NSMutableDictionary dictionary];
 for(NSString *key in @[@"_idRow",@"_sName",@"_aPreviewMedia",@"_aSubmitter",@"_nLikeCount",@"_aTags"])if(record[key])meta[key]=record[key];
 meta[@"category"]=category?:character_tab_top_category(record)?:@0;meta[@"_idRow"]=gb;
 NSString *dir=[[data stringByAppendingPathComponent:@"mod-downloads"] stringByAppendingPathComponent:gb.stringValue];
 [NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:NULL];
 [[NSJSONSerialization dataWithJSONObject:meta options:0 error:NULL] writeToFile:[dir stringByAppendingPathComponent:CHARACTER_META] atomically:YES];
}
/* 使用 / 停用 of a download (off the main thread): the library read again, then the switches character_library_switch
   names: the new one on first, then the others off, so a mod the tool refuses leaves the one in use as it was
   (2026-12-06: Nayru Water Dress refused, and Rico's had already been switched off). The line to show. */
static NSString *character_tab_use(NSString *data, NSNumber *gb, BOOL use) {
 NSString *error=nil;NSDictionary *state=character_tab_tool(@"live",@{},&error);
 if(!state)return [NSString stringWithFormat:settings_text("模组工具：%@","The mod tool: %@"),error];
 NSDictionary *downloads=character_library_downloads(data);
 NSDictionary *library=character_library_state(downloads,state[@"mods"],[state[@"live"] isKindOfClass:NSDictionary.class]?state[@"live"]:@{},NO);
 NSDictionary *change=character_library_switch(downloads,library,gb,use);
 NSMutableArray<NSString *> *done=[NSMutableArray array];
 for(NSString *mod in change[@"on"]){
  if(character_tab_tool(@"enable",@{@"mod":mod,@"on":@YES},&error)){[done addObject:mod];continue;}
  NSString *refused=error;
  for(NSString *back in done)character_tab_tool(@"enable",@{@"mod":back,@"on":@NO},&error);   /* none of it, as before */
  return [NSString stringWithFormat:settings_text("没能使用：%@","Could not use it: %@"),refused];
 }
 for(NSString *mod in change[@"off"])if(!character_tab_tool(@"enable",@{@"mod":mod,@"on":@NO},&error))return [NSString stringWithFormat:settings_text("没能停用（%@）","Could not switch it off (%@)"),error];
 return nil;
}
-(void)switchUse:(NSButton *)b use:(BOOL)use{
 if(self.busy||b.tag<0||b.tag>=(NSInteger)self.records.count)return;
 NSDictionary *r=self.records[(NSUInteger)b.tag];NSNumber *gb=r[@"_idRow"];NSString *data=character_tab_data_dir(),*name=r[@"_sName"];
 self.busy=YES;[self.notes removeObjectForKey:gb];
 __weak TOTKCharactersPage *weakSelf=self;
 dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
  NSString *failed=character_tab_use(data,gb,use);
  dispatch_async(dispatch_get_main_queue(),^{TOTKCharactersPage *p=weakSelf;if(!p)return;p.busy=NO;
   if(failed)p.notes[gb]=failed;else p.added=YES;
   [p say:failed?:use?[NSString stringWithFormat:settings_text("已换成 %@：点“重启游戏让模组生效”","Now %@: restart the game to use it"),name]
    :settings_text("已停用：重启游戏后换回原版","Not in use: restart the game for the original")];
   [p readLibrary];});
 });
}
-(void)useMod:(NSButton *)b{[self switchUse:b use:YES];}
-(void)stopMod:(NSButton *)b{[self switchUse:b use:NO];}
/* 删除 (我的模型): its copies out of the library and its download off the disk. */
-(void)deleteMod:(NSButton *)b{
 if(self.busy||b.tag<0||b.tag>=(NSInteger)self.records.count)return;
 NSDictionary *r=self.records[(NSUInteger)b.tag];NSNumber *gb=r[@"_idRow"];NSString *data=character_tab_data_dir();
 NSArray<NSString *> *ids=self.library[gb][@"ids"]?:@[];
 self.busy=YES;[self say:[NSString stringWithFormat:settings_text("正在删除 %@…","Deleting %@…"),r[@"_sName"]]];
 __weak TOTKCharactersPage *weakSelf=self;
 dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
  NSString *error=nil;BOOL ok=YES;for(NSString *mod in ids)ok&=character_tab_tool(@"remove",@{@"mod":mod},&error)!=nil;
  if(ok)[NSFileManager.defaultManager removeItemAtPath:[[data stringByAppendingPathComponent:@"mod-downloads"] stringByAppendingPathComponent:gb.stringValue] error:NULL];
  dispatch_async(dispatch_get_main_queue(),^{TOTKCharactersPage *p=weakSelf;if(!p)return;p.busy=NO;
   if(ok)p.added=YES;
   [p say:ok?settings_text("已删除：用着的话，重启游戏后换回原版","Deleted: if it was in use, restart the game for the original")
    :[NSString stringWithFormat:settings_text("没能删除（%@）","Could not delete it (%@)"),error?:@"?"]];
   [p readLibrary];});
 });
}
-(void)say:(NSString *)text{self.message=text;[self refresh];}

-(void)loadMore:(id)sender{(void)sender;
 if(self.loading)return;
 self.loading=YES;self.message=nil;int generation=self.generation,page=self.page+1;
 NSString *url=[NSString stringWithFormat:@"https://gamebanana.com/apiv11/Mod/Index?_nPage=%d&_nPerpage=%d&_aFilters%%5BGeneric_Category%%5D=%d&_sSort=Generic_MostLiked",
  page,CHARACTER_TAB_PER_PAGE,[self category]];
 __weak TOTKCharactersPage *weakSelf=self;
 [[NSURLSession.sharedSession dataTaskWithURL:[NSURL URLWithString:url] completionHandler:^(NSData *data,NSURLResponse *response,NSError *error){
  (void)response;id json=data?[NSJSONSerialization JSONObjectWithData:data options:0 error:NULL]:nil;
  dispatch_async(dispatch_get_main_queue(),^{
   TOTKCharactersPage *p=weakSelf;if(!p||generation!=p.generation)return;
   p.loading=NO;
   NSArray *records=[json isKindOfClass:NSDictionary.class]?json[@"_aRecords"]:nil;
   if(![records isKindOfClass:NSArray.class]){[p say:[NSString stringWithFormat:settings_text("读不到 GameBanana（%@）","GameBanana could not be read (%@)"),
    error?error.localizedDescription:settings_text("回答不对","an unexpected answer")]];return;}
   NSDictionary *meta=json[@"_aMetadata"];p.total=[meta isKindOfClass:NSDictionary.class]?[meta[@"_nRecordCount"] intValue]:0;p.page=page;
   for(id r in records)if([r isKindOfClass:NSDictionary.class]&&[r[@"_idRow"] isKindOfClass:NSNumber.class]&&character_tab_shown(r))[p.records addObject:r];
   [p layoutList];[p refresh];
  });
 }] resume];
 [self refresh];
}

-(void)layoutList{
 [self.installs removeAllObjects];[self.deletes removeAllObjects];
 CGFloat W=self.scroll.contentSize.width,docH=self.records.count*(CHARACTER_TAB_ROW_H+CHARACTER_TAB_GAP);
 NSView *doc=[[NSView alloc] initWithFrame:NSMakeRect(0,0,W,fmax(docH,self.scroll.contentSize.height))];
 CGFloat y=doc.frame.size.height;NSInteger k=0;
 for(NSDictionary *r in self.records){
  y-=CHARACTER_TAB_ROW_H+CHARACTER_TAB_GAP;
  TOTKRowBand *band=[[TOTKRowBand alloc] initWithFrame:NSMakeRect(14,y,W-28,CHARACTER_TAB_ROW_H)];[doc addSubview:band];CGFloat rw=band.frame.size.width;
  NSImageView *picture=[[NSImageView alloc] initWithFrame:NSMakeRect(8,6,80,CHARACTER_TAB_ROW_H-12)];picture.imageScaling=NSImageScaleProportionallyUpOrDown;
  picture.wantsLayer=YES;picture.layer.cornerRadius=6;picture.layer.masksToBounds=YES;[band addSubview:picture];
  NSURL *pictureUrl=character_tab_picture_url(r);
  if(pictureUrl){NSImage *cached=[self.pictures objectForKey:pictureUrl.absoluteString];
   if(cached)picture.image=cached;
   else{__weak NSImageView *weakPicture=picture;__weak TOTKCharactersPage *weakSelf=self;
    [[NSURLSession.sharedSession dataTaskWithURL:pictureUrl completionHandler:^(NSData *data,NSURLResponse *response,NSError *error){(void)response;(void)error;
     NSImage *image=data.length&&data.length<(2u<<20)?[[NSImage alloc] initWithData:data]:nil;if(!image)return;
     dispatch_async(dispatch_get_main_queue(),^{[weakSelf.pictures setObject:image forKey:pictureUrl.absoluteString];weakPicture.image=image;});}] resume];}}
  NSButton *install=character_tab_button(settings_text("安装","Install"),self,@selector(install:));install.tag=k++;
  install.frame=NSMakeRect(rw-10-install.frame.size.width,floor((CHARACTER_TAB_ROW_H-install.frame.size.height)/2),install.frame.size.width,install.frame.size.height);
  [band addSubview:install];[self.installs addObject:install];
  if(self.mine){NSButton *del=character_tab_button(settings_text("删除","Delete"),self,@selector(deleteMod:));del.tag=install.tag;
   del.frame=NSMakeRect(NSMinX(install.frame)-8-NSWidth(del.frame),NSMinY(install.frame),NSWidth(del.frame),NSHeight(del.frame));[band addSubview:del];[self.deletes addObject:del];}
  NSString *name=[r[@"_sName"] isKindOfClass:NSString.class]?r[@"_sName"]:@"?";
  NSTextField *title=character_tab_label(name,13,0.95);title.font=[NSFont systemFontOfSize:13 weight:NSFontWeightSemibold];
  title.frame=NSMakeRect(98,CHARACTER_TAB_ROW_H-26,NSMinX(install.frame)-98-8,18);title.toolTip=name;title.tag=CHARACTER_TAB_TITLE_TAG;[band addSubview:title];
  NSString *versions=character_tab_versions(r),*who=[r[@"_aSubmitter"] isKindOfClass:NSDictionary.class]&&[r[@"_aSubmitter"][@"_sName"] isKindOfClass:NSString.class]?r[@"_aSubmitter"][@"_sName"]:@"";
  NSNumber *kindOf=character_library_category(self.downloads[r[@"_idRow"]]);
  NSString *kindName=!self.mine||!kindOf.intValue?@"":[kindOf intValue]==SETTINGS_GAMEBANANA_MODELS?settings_text("模型外观 · ","Model · "):settings_text("可玩角色 · ","Playable character · ");
  NSString *detail=[NSString stringWithFormat:@"%@♥ %@ · %@%@",kindName,r[@"_nLikeCount"]?:@0,who,versions.length?[NSString stringWithFormat:settings_text(" · 游戏版本 %@"," · game %@"),versions]:@""];
  NSTextField *sub=character_tab_label(detail,11,0.7);sub.frame=NSMakeRect(98,10,NSMinX(install.frame)-98-8,16);sub.toolTip=detail;sub.tag=CHARACTER_TAB_SUB_TAG;[band addSubview:sub];
  [self setRowButton:install];
 }
 self.scroll.documentView=doc;[doc scrollPoint:NSMakePoint(0,doc.frame.size.height)];
 if(self.downloadMod)[self showDownloadRow];   /* the list was laid out again (更多, the category) while it comes down */
 if(self.targetsChanged)self.targetsChanged();
}

/* --- installing --------------------------------------------------------------------------------------------------- */
/* One call of the Launcher's mod tool: its JSON answer, or nil (the reason in *error). Off the main thread. */
static NSDictionary *character_tab_tool(NSString *action, NSDictionary *args, NSString **error) {
 NSString *py=character_tab_info(@"MNGBuildPython"),*repo=character_tab_info(@"MNGSourceRepo");
 NSData *argsJson=[NSJSONSerialization dataWithJSONObject:args?:@{} options:0 error:NULL];
 NSTask *task=[NSTask new];task.executableURL=[NSURL fileURLWithPath:py];task.currentDirectoryURL=[NSURL fileURLWithPath:repo isDirectory:YES];
 task.arguments=@[@"-B",@"-m",@"tools.builder_jobs",@"tab",@"mods",action,@"--app",NSBundle.mainBundle.bundlePath,@"--args",[[NSString alloc] initWithData:argsJson encoding:NSUTF8StringEncoding]];
 NSMutableDictionary *env=[NSProcessInfo.processInfo.environment mutableCopy];env[@"MNG_LANG"]=@(TOTK_UI("zh","en"));task.environment=env;   /* its refusals in the page's language (tools/builder_jobs/text.py) */
 NSPipe *out=[NSPipe pipe];task.standardOutput=out;task.standardError=[NSFileHandle fileHandleWithNullDevice];
 NSError *e=nil;if(![task launchAndReturnError:&e]){*error=e.localizedDescription;return nil;}
 NSData *data=[out.fileHandleForReading readDataToEndOfFile];[task waitUntilExit];
 NSDictionary *answer=[NSJSONSerialization JSONObjectWithData:data options:0 error:NULL];
 if(![answer isKindOfClass:NSDictionary.class]){*error=[NSString stringWithFormat:settings_text("模组工具没有回答（退出码 %d）","The mod tool gave no answer (exit %d)"),task.terminationStatus];return nil;}
 if(![answer[@"ok"] boolValue]){*error=[answer[@"error"] description]?:@"?";return nil;}
 return [answer[@"result"] isKindOfClass:NSDictionary.class]?answer[@"result"]:@{};
}
static NSSet<NSString *> *character_tab_ids(NSDictionary *view) {
 NSMutableSet *ids=[NSMutableSet set];
 for(id m in [view[@"mods"] isKindOfClass:NSArray.class]?view[@"mods"]:@[])if([m isKindOfClass:NSDictionary.class]&&[m[@"id"] isKindOfClass:NSString.class])[ids addObject:m[@"id"]];
 return ids;
}
/* The library before, the file added (pick: the parts the player chose, nil for all), then every valid mod it added
   switched on. Off the main thread; the line to show. */
static NSString *character_tab_add(NSString *file, NSArray<NSString *> *pick, BOOL *added) {
 NSString *error=nil;NSDictionary *before=character_tab_tool(@"state",@{@"full":@NO},&error);
 if(!before)return [NSString stringWithFormat:settings_text("模组工具：%@","The mod tool: %@"),error];
 NSDictionary *after=character_tab_tool(@"add",pick?@{@"path":file,@"pick":pick}:@{@"path":file},&error);
 if(!after)return [NSString stringWithFormat:settings_text("没装上：%@","Not installed: %@"),error];
 NSDictionary *status=[after[@"status"] isKindOfClass:NSDictionary.class]?after[@"status"]:@{};
 if(![status[@"ok"] boolValue])return [status[@"text"] description]?:settings_text("没装上","Not installed");
 NSSet *old=character_tab_ids(before);int on=0;
 for(NSDictionary *m in after[@"mods"])if([m isKindOfClass:NSDictionary.class]&&![old containsObject:m[@"id"]]&&[m[@"valid"] boolValue]&&![m[@"enabled"] boolValue])
  if(character_tab_tool(@"enable",@{@"mod":m[@"id"],@"on":@YES},&error))on++;
 *added=on>0;
 return on?[NSString stringWithFormat:settings_text("已装好并打开（%d 个）：点“重启游戏让模组生效”，会自动回到最新存档（先在游戏里存档）","Installed and on (%d): restart the game to use it; it goes back into your newest save (save first)"),on]
  :[NSString stringWithFormat:settings_text("%@（没有能打开的模组：%@）","%@ (nothing could be switched on: %@)"),status[@"text"]?:@"",error?:settings_text("和这个版本不符","it does not fit this version")];
}

-(void)install:(NSButton *)button{
 if(self.busy||button.tag<0||button.tag>=(NSInteger)self.records.count)return;
 NSDictionary *record=self.records[(NSUInteger)button.tag];NSNumber *mod=record[@"_idRow"];
 if(character_tab_paused(mod)){[self resumeDownload:button];return;}   /* never the whole file again */
 if(!character_library_fits(record,@SETTINGS_GAME_VERSION)&&![self.warned containsObject:mod]){   /* asked on the row: the next press goes ahead */
  [self.warned addObject:mod];
  self.notes[mod]=[NSString stringWithFormat:settings_text("标注支持 %@，可能和 %s 不兼容","Marked for %@: it may not fit %s"),character_tab_versions(record),SETTINGS_GAME_VERSION];
  [self setRowButton:button];[self refresh];return;
 }
 [self.notes removeObjectForKey:mod];
 if(!self.mine)character_tab_keep_record(character_tab_data_dir(),mod,record,@([self category]));
 self.busy=YES;[self say:settings_text("正在读取模组的文件…","Reading the mod's files…")];
 __weak TOTKCharactersPage *weakSelf=self;
 NSURL *url=[NSURL URLWithString:[NSString stringWithFormat:@"https://gamebanana.com/apiv11/Mod/%@/ProfilePage",mod]];
 [[NSURLSession.sharedSession dataTaskWithURL:url completionHandler:^(NSData *data,NSURLResponse *response,NSError *error){
  (void)response;id json=data?[NSJSONSerialization JSONObjectWithData:data options:0 error:NULL]:nil;
  NSMutableArray<NSDictionary *> *files=[NSMutableArray array];
  for(id f in [json isKindOfClass:NSDictionary.class]&&[json[@"_aFiles"] isKindOfClass:NSArray.class]?json[@"_aFiles"]:@[])
   if([f isKindOfClass:NSDictionary.class]&&[f[@"_sDownloadUrl"] isKindOfClass:NSString.class]&&[f[@"_sFile"] isKindOfClass:NSString.class])[files addObject:f];
  dispatch_async(dispatch_get_main_queue(),^{
   TOTKCharactersPage *p=weakSelf;if(!p)return;
   if(!files.count){p.busy=NO;[p say:[NSString stringWithFormat:settings_text("读不到这个模组的文件（%@）","The mod's files could not be read (%@)"),error?error.localizedDescription:settings_text("没有文件","no files")]];return;}
   if(files.count==1){[p fetchFile:files[0] mod:mod];return;}
   p.busy=NO;[p offerFiles:files mod:mod];   /* several files (versions, options): the player picks one */
  });
 }] resume];
}
/* 安装 of a download already on the disk (nothing in the library: a package not chosen yet, or taken out): the same
   check and parts as after a download, no second download. */
-(void)installLocal:(NSButton *)button{
 if(self.busy||button.tag<0||button.tag>=(NSInteger)self.records.count)return;
 NSNumber *mod=self.records[(NSUInteger)button.tag][@"_idRow"];
 NSString *dir=[[character_tab_data_dir() stringByAppendingPathComponent:@"mod-downloads"] stringByAppendingPathComponent:mod.stringValue];
 NSString *file=nil;for(NSString *f in [[NSFileManager.defaultManager contentsOfDirectoryAtPath:dir error:NULL] sortedArrayUsingSelector:@selector(compare:)])if(![f hasPrefix:@"."]){file=f;break;}
 if(!file)return;
 self.busy=YES;[self.notes removeObjectForKey:mod];[self installDownloaded:[dir stringByAppendingPathComponent:file] mod:mod];
}
/* A file on the disk into the library (off the main thread): its parts offered when there are several, else added and
   put in use; a failure stays on its row. */
-(void)installDownloaded:(NSString *)target mod:(NSNumber *)mod{
 __weak TOTKCharactersPage *weakSelf=self;NSString *name=target.lastPathComponent;
 [self say:[NSString stringWithFormat:settings_text("正在检查并安装 %@…","Checking and installing %@…"),name]];
 dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
  NSString *why=nil,*line=nil;BOOL added=NO;NSDictionary *inside=character_tab_tool(@"contents",@{@"path":target},&why);
  NSArray *parts=[inside[@"mods"] isKindOfClass:NSArray.class]?inside[@"mods"]:@[];
  if(parts.count>1){   /* several mods in it: the player chooses which go in (character_parts.h) */
   dispatch_async(dispatch_get_main_queue(),^{TOTKCharactersPage *p=weakSelf;if(!p)return;p.busy=NO;[p offerParts:parts target:target mod:mod];});
   return;
  }
  if(!inside)line=[NSString stringWithFormat:settings_text("模组工具：%@","The mod tool: %@"),why];
  else if(!parts.count)line=[inside[@"status"] isKindOfClass:NSDictionary.class]&&[inside[@"status"][@"text"] isKindOfClass:NSString.class]?inside[@"status"][@"text"]:settings_text("没装上","Not installed");
  else line=character_tab_add(target,nil,&added);
  dispatch_async(dispatch_get_main_queue(),^{TOTKCharactersPage *p=weakSelf;if(!p)return;p.busy=NO;
   if(added)[p installedMod:mod];else{p.notes[mod]=line;[p readLibrary];}
   [p say:line];});
 });
}
/* The files as buttons over the list, and 取消: a pop-up menu runs its own loop on the main thread, so the window's close
   (the saves, an agent's close, the idle watchdog) waits until someone picks with the mouse, and a controller cannot
   pick at all (2026-12-05, Breath of the Wild's Linkle mod: two files, the game held open by the menu). */
-(void)offerFiles:(NSArray<NSDictionary *> *)files mod:(NSNumber *)mod{
 [self dismissChoice];
 self.choiceFiles=files;self.choiceMod=mod;self.choiceButtons=[NSMutableArray array];
 NSRect frame=self.scroll.frame;CGFloat W=frame.size.width,rowH=30;
 NSScrollView *choice=[[TOTKPageScroll alloc] initWithFrame:frame];
 choice.hasVerticalScroller=YES;choice.autohidesScrollers=YES;choice.scrollerStyle=NSScrollerStyleOverlay;choice.drawsBackground=NO;choice.borderType=NSNoBorder;
 NSInteger n=(NSInteger)files.count+1;
 NSView *doc=[[NSView alloc] initWithFrame:NSMakeRect(0,0,W,fmax(n*rowH+34,frame.size.height))];
 CGFloat y=doc.frame.size.height-28;
 NSTextField *head=character_tab_label(settings_text("这个模组有几个文件，选一个：","The mod has several files; pick one:"),12,0.85);head.frame=NSMakeRect(20,y,W-40,18);[doc addSubview:head];
 for(NSInteger i=0;i<n;i++){
  NSString *title=i<(NSInteger)files.count?[NSString stringWithFormat:@"%@  (%.1f MB)",files[(NSUInteger)i][@"_sFile"],[files[(NSUInteger)i][@"_nFilesize"] doubleValue]/1e6]:settings_text("取消","Cancel");
  NSButton *b=character_tab_button(title,self,@selector(chooseFile:));b.tag=i<(NSInteger)files.count?i:-1;
  y-=rowH;b.frame=NSMakeRect(20,y,fmin(b.frame.size.width,W-40),b.frame.size.height);[doc addSubview:b];[self.choiceButtons addObject:b];
 }
 choice.documentView=doc;[doc scrollPoint:NSMakePoint(0,doc.frame.size.height)];
 self.scroll.hidden=YES;self.more.hidden=YES;[self addSubview:choice];self.choice=choice;
 [self say:settings_text("这个模组有几个文件，选一个","The mod has several files: pick one")];
 if(self.targetsChanged)self.targetsChanged();
}
-(void)dismissChoice{
 if(!self.choice)return;
 [self.choice removeFromSuperview];self.choice=nil;self.choiceButtons=nil;self.choiceFiles=nil;self.choiceMod=nil;
 self.choiceParts=nil;self.choiceTarget=nil;self.chosen=nil;self.partBoxes=nil;self.partsInstall=nil;
 self.scroll.hidden=NO;self.more.hidden=NO;
 if(self.targetsChanged)self.targetsChanged();
}
-(void)chooseFile:(NSButton *)button{
 NSDictionary *file=button.tag>=0&&button.tag<(NSInteger)self.choiceFiles.count?self.choiceFiles[(NSUInteger)button.tag]:nil;
 NSNumber *mod=self.choiceMod;[self dismissChoice];
 if(!file){[self say:@""];return;}
 self.busy=YES;[self fetchFile:file mod:mod];
}
/* The download's line while it runs (user 2026-12-05: "没有下载进度？？？", a 119 MB file said only 正在下载 until it was
   in): what has come of how much, from the task's own counts; the size GameBanana gave when the server sends none. */
static NSString *character_tab_amount(int64_t got, int64_t total) {   /* "8.4 / 119.1 MB（7%）": the row's line */
 if(total<=0)return [NSString stringWithFormat:settings_text("已下载 %.1f MB","%.1f MB so far"),got/1e6];
 const int percent=(int)(got>=total?100:got*100/total);
 return [NSString stringWithFormat:settings_text("%.1f / %.1f MB（%d%%）","%.1f of %.1f MB (%d%%)"),got/1e6,total/1e6,percent];
}
static NSString *character_tab_progress(NSString *name, int64_t got, int64_t total) {
 return [NSString stringWithFormat:settings_text("正在下载 %@：%@","Downloading %@: %@"),name,character_tab_amount(got,total)];
}
/* The row of the mod coming down (user 2026-12-05: "在 row 上显示 进度条 和取消 按钮"): a bar under its name, the amount
   in place of its detail line, its 安装 turned 取消; put back as it was when the download ends. */
/* A row's button as its mod stands (user 2026-12-05: "安装 完了 还显示 安装 应该显示 重启游戏让模组生效"): 安装, or,
   once installed this run, 重启游戏让模组生效 (the page's own restart); at the row's right, its name and lines beside it. */
-(void)setRowButton:(NSButton *)b{
 if(b.tag<0||b.tag>=(NSInteger)self.records.count)return;
 NSDictionary *r=self.records[(NSUInteger)b.tag];NSNumber *gb=r[@"_idRow"];
 const int state=self.downloads[gb]?[self.library[gb][@"state"] intValue]?:CHARACTER_DOWNLOADED:0;
 NSString *note=self.notes[gb];const BOOL warning=[self.warned containsObject:gb]&&state==0;
 NSString *title;SEL action;NSString *line=nil;NSColor *colour=nil;
 switch(state){
  case CHARACTER_DOWNLOADED:title=settings_text("安装","Install");action=@selector(installLocal:);break;
  case CHARACTER_OFF:title=settings_text("使用","Use");action=@selector(useMod:);
   if([self.library[gb][@"why"] length]){line=self.library[gb][@"why"];colour=NSColor.systemOrangeColor;}break;   /* Use reads it again */
  case CHARACTER_UNUSABLE:title=settings_text("用不了","Cannot use");action=nil;   /* only 删除 (user 2026-12-06: "为什么？") */
   line=[self.library[gb][@"why"] length]?self.library[gb][@"why"]:settings_text("模组工具打不开它","The mod tool cannot switch it on");colour=NSColor.systemRedColor;break;
  case CHARACTER_PENDING:title=settings_text("重启游戏","Restart the game");action=@selector(restartGame:);
   line=settings_text("✓ 使用中 · 重启游戏后生效","✓ In use · after a restart");colour=NSColor.systemGreenColor;break;
  case CHARACTER_LIVE:title=settings_text("停用","Stop using");action=@selector(stopMod:);
   line=settings_text("✓ 使用中 · 已生效","✓ In use · in the game");colour=NSColor.systemGreenColor;break;
  default:{NSDictionary *paused=character_tab_paused(gb);
   if(paused){title=settings_text("继续下载","Continue");action=@selector(resumeDownload:);
    line=[NSString stringWithFormat:settings_text("已暂停 · %@","Paused · %@"),character_tab_amount([paused[@"got"] longLongValue],(int64_t)[paused[@"file"][@"_nFilesize"] longLongValue])];colour=NSColor.systemOrangeColor;}
   else{title=warning?settings_text("仍然下载","Download anyway"):settings_text("下载","Download");action=@selector(install:);}}
 }
 NSString *wear=state==CHARACTER_OFF||state==CHARACTER_PENDING||state==CHARACTER_LIVE?self.library[gb][@"wear"]:nil;   /* 穿上：… (user 2026-12-05: "1 做") */
 if([wear isKindOfClass:NSString.class]&&[wear length])line=line?[NSString stringWithFormat:@"%@ · %@",line,wear]:wear;
 if(note){line=note;colour=warning?NSColor.systemOrangeColor:NSColor.systemRedColor;if(!warning&&state<=CHARACTER_DOWNLOADED&&action!=@selector(resumeDownload:))title=settings_text("重试","Try again");}
 b.title=title;b.action=action;
 NSView *band=b.superview;NSTextField *sub=[band viewWithTag:CHARACTER_TAB_SUB_TAG];
 if(sub){sub.stringValue=line?[NSString stringWithFormat:@"%@ · %@",line,sub.toolTip?:@""]:sub.toolTip?:@"";
  sub.textColor=colour?:[NSColor colorWithCalibratedWhite:0.7 alpha:1];}
 band.layer.borderWidth=state==CHARACTER_PENDING||state==CHARACTER_LIVE?1.5:0;band.layer.borderColor=NSColor.systemGreenColor.CGColor;   /* the one in use */
 [self fitRow:b];
}
-(void)fitRow:(NSButton *)b{
 NSView *band=b.superview;[b sizeToFit];
 b.frame=NSMakeRect(NSWidth(band.frame)-10-NSWidth(b.frame),NSMinY(b.frame),NSWidth(b.frame),NSHeight(b.frame));
 CGFloat left=NSMinX(b.frame);
 for(NSView *v in band.subviews)if([v isKindOfClass:NSButton.class]&&((NSButton *)v).action==@selector(deleteMod:)){
  v.frame=NSMakeRect(left-8-NSWidth(v.frame),NSMinY(v.frame),NSWidth(v.frame),NSHeight(v.frame));left=NSMinX(v.frame);}
 for(NSView *v in @[[band viewWithTag:CHARACTER_TAB_TITLE_TAG]?:NSNull.null,[band viewWithTag:CHARACTER_TAB_SUB_TAG]?:NSNull.null])
  if([v isKindOfClass:NSView.class])v.frame=NSMakeRect(NSMinX(v.frame),NSMinY(v.frame),fmax(left-NSMinX(v.frame)-8,20),NSHeight(v.frame));
}
-(NSButton *)rowButtonOf:(NSNumber *)mod{
 NSUInteger k=[self.records indexOfObjectPassingTest:^BOOL(NSDictionary *r,NSUInteger i,BOOL *stop){(void)i;(void)stop;return [r[@"_idRow"] isEqual:mod];}];
 return k!=NSNotFound&&k<self.installs.count?self.installs[k]:nil;
}
/* Installed (main thread): it is put in use at once, the others of its category switched off (one per category). */
-(void)installedMod:(NSNumber *)mod{
 if(!mod)return;
 self.added=YES;[self.notes removeObjectForKey:mod];
 NSString *data=character_tab_data_dir();self.busy=YES;
 __weak TOTKCharactersPage *weakSelf=self;
 dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
  NSString *failed=character_tab_use(data,mod,YES);
  dispatch_async(dispatch_get_main_queue(),^{TOTKCharactersPage *p=weakSelf;if(!p)return;p.busy=NO;
   if(failed)p.notes[mod]=failed;
   [p readLibrary];});
 });
}
-(void)showDownloadRow{
 NSButton *b=[self rowButtonOf:self.downloadMod];if(!b)return;
 NSView *band=b.superview;NSTextField *sub=[band viewWithTag:CHARACTER_TAB_SUB_TAG];
 b.title=settings_text("取消","Cancel");b.action=@selector(cancelDownload:);[self fitRow:b];b.enabled=YES;
 NSProgressIndicator *bar=[[NSProgressIndicator alloc] initWithFrame:NSMakeRect(98,29,fmax(NSMinX(b.frame)-98-8,40),6)];
 bar.style=NSProgressIndicatorStyleBar;bar.indeterminate=NO;bar.minValue=0;bar.maxValue=1;bar.controlSize=NSControlSizeMini;[band addSubview:bar];
 self.downloadBar=bar;self.downloadCancel=b;self.downloadSub=sub;
 [self updateDownloadRow];
 if(self.targetsChanged)self.targetsChanged();
}
-(void)updateDownloadRow{
 self.downloadBar.doubleValue=self.downloadFraction;
 if(self.downloadAmount)self.downloadSub.stringValue=self.downloadAmount;
}
-(void)endDownloadRow{
 NSButton *b=self.downloadCancel;
 [self.downloadBar removeFromSuperview];
 if(self.downloadSub)self.downloadSub.stringValue=self.downloadSub.toolTip?:@"";
 self.download=nil;self.downloadMod=nil;self.downloadAmount=nil;self.downloadFraction=0;
 self.downloadBar=nil;self.downloadCancel=nil;self.downloadSub=nil;
 if(b)[self setRowButton:b];
 [self refresh];
 if(self.targetsChanged)self.targetsChanged();
}
-(void)cancelDownload:(id)sender{(void)sender;[self.download cancelByProducingResumeData:^(NSData *data){(void)data;}];}   /* kept: the completion writes it */
/* A download's mods to choose from, over the list as a mod's files are (character_parts.h has the rules): 安装所选 and
   取消 first, then each folder's parts as check boxes; the line under the list says what is still missing. */
-(void)offerParts:(NSArray<NSString *> *)parts target:(NSString *)target mod:(NSNumber *)mod{
 [self dismissChoice];
 self.choiceMod=mod;self.choiceParts=parts;self.choiceTarget=target;self.chosen=[NSMutableSet set];self.partBoxes=[NSMutableArray array];self.choiceButtons=[NSMutableArray array];
 NSRect frame=self.scroll.frame;CGFloat W=frame.size.width,rowH=24;
 NSMutableArray<NSString *> *folders=[NSMutableArray array];
 for(NSString *part in parts)if(![folders containsObject:character_parts_folder(part)])[folders addObject:character_parts_folder(part)];
 NSScrollView *choice=[[TOTKPageScroll alloc] initWithFrame:frame];
 choice.hasVerticalScroller=YES;choice.autohidesScrollers=YES;choice.scrollerStyle=NSScrollerStyleOverlay;choice.drawsBackground=NO;choice.borderType=NSNoBorder;
 NSView *doc=[[NSView alloc] initWithFrame:NSMakeRect(0,0,W,fmax((CGFloat)(parts.count+folders.count)*rowH+92,frame.size.height))];
 CGFloat y=doc.frame.size.height-28;
 NSTextField *head=character_tab_label(settings_text("这个模组由几部分组成：在一个文件夹里选；“必要配置”每组选一个，其他按需要选","This mod comes in parts: choose in one folder; one of each required group, the rest as you like"),12,0.85);
 head.frame=NSMakeRect(20,y,W-40,18);[doc addSubview:head];
 y-=34;
 NSButton *install=character_tab_button(settings_text("安装所选","Install the chosen"),self,@selector(installParts:));install.frame=NSMakeRect(20,y,install.frame.size.width,install.frame.size.height);
 NSButton *cancel=character_tab_button(settings_text("取消","Cancel"),self,@selector(cancelParts:));cancel.frame=NSMakeRect(NSMaxX(install.frame)+10,y,cancel.frame.size.width,cancel.frame.size.height);
 [doc addSubview:install];[doc addSubview:cancel];self.partsInstall=install;[self.choiceButtons addObject:install];[self.choiceButtons addObject:cancel];
 for(NSString *folder in folders){
  y-=rowH+4;
  NSTextField *title=character_tab_label(folder.length?folder:settings_text("（压缩包顶层）","(the archive's top)"),11,0.6);title.frame=NSMakeRect(20,y,W-40,16);[doc addSubview:title];
  for(NSUInteger i=0;i<parts.count;i++){
   if(![character_parts_folder(parts[i]) isEqualToString:folder])continue;
   y-=rowH;
   NSButton *box=[NSButton checkboxWithTitle:character_parts_label(parts,parts[i]) target:self action:@selector(togglePart:)];
   box.tag=(NSInteger)i;box.controlSize=NSControlSizeSmall;box.font=[NSFont systemFontOfSize:11];box.refusesFirstResponder=YES;box.toolTip=parts[i];
   box.frame=NSMakeRect(36,y,W-56,20);[doc addSubview:box];[self.partBoxes addObject:box];[self.choiceButtons addObject:box];
  }
 }
 choice.documentView=doc;[doc scrollPoint:NSMakePoint(0,doc.frame.size.height)];
 self.scroll.hidden=YES;self.more.hidden=YES;[self addSubview:choice];self.choice=choice;
 [self partsChanged];
 if(self.targetsChanged)self.targetsChanged();
}
-(void)partsChanged{
 for(NSButton *box in self.partBoxes)box.state=[self.chosen containsObject:self.choiceParts[(NSUInteger)box.tag]]?NSControlStateValueOn:NSControlStateValueOff;
 NSString *missing=character_parts_missing(self.choiceParts,self.chosen);
 const BOOL ready=self.chosen.count>0&&!missing&&self.chosen.count<=CHARACTER_PARTS_MAX;
 self.partsInstall.enabled=ready;
 [self say:!self.chosen.count?[NSString stringWithFormat:settings_text("里面有 %lu 个模组，选要装的部分","It holds %lu mods: choose the parts to install"),(unsigned long)self.choiceParts.count]
  :missing?[NSString stringWithFormat:settings_text("还要选：必要配置 %@（每组一个）","Still to choose: required %@ (one of each)"),missing]
  :self.chosen.count>CHARACTER_PARTS_MAX?[NSString stringWithFormat:settings_text("一次最多装 %d 个部分","At most %d parts at a time"),CHARACTER_PARTS_MAX]
  :[NSString stringWithFormat:settings_text("已选 %lu 个部分：点“安装所选”","%lu parts chosen: press Install the chosen"),(unsigned long)self.chosen.count]];
}
-(void)togglePart:(NSButton *)box{
 if(box.tag<0||box.tag>=(NSInteger)self.choiceParts.count)return;
 character_parts_toggle(self.chosen,self.choiceParts[(NSUInteger)box.tag]);[self partsChanged];
}
-(void)cancelParts:(id)sender{(void)sender;[self dismissChoice];[self say:@""];}
-(void)installParts:(id)sender{(void)sender;
 NSArray<NSString *> *pick=character_parts_pick(self.choiceParts,self.chosen);NSString *target=self.choiceTarget;NSNumber *mod=self.choiceMod;
 if(!pick.count||character_parts_missing(self.choiceParts,self.chosen)||!target)return;
 [self dismissChoice];self.busy=YES;
 [self say:[NSString stringWithFormat:settings_text("正在安装 %lu 个部分…（每个要读一遍游戏文件，可能要半分钟）","Installing %lu parts… (each is checked against the game files: it can take half a minute)"),(unsigned long)pick.count]];
 __weak TOTKCharactersPage *weakSelf=self;
 dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
  BOOL added=NO;NSString *line=character_tab_add(target,pick,&added);
  dispatch_async(dispatch_get_main_queue(),^{TOTKCharactersPage *p=weakSelf;if(!p)return;p.busy=NO;if(added)[p installedMod:mod];[p say:line];});
 });
}
/* Resuming (user 2026-12-05: "下载失败 也不能 续传 … 必须支持 续传"): a download that fails or is stopped keeps the
   session's resume data in <gb>/.resume and the GameBanana file it is for, with how much had come, in .resume.json;
   继续下载 asks the server for the rest (GameBanana's file servers answer ranges, 206, with an ETag; measured
   2026-12-05, scratch/runs/2026-12/resume: paused at 2.07 MB in one process, the rest in another, the MD5 GameBanana's).
   Resume data the session can no longer use (its partial file gone) starts the file again, once, and says so. */
static NSString *character_tab_resume_path(NSNumber *mod, NSString *name) {
 return [[[character_tab_data_dir() stringByAppendingPathComponent:@"mod-downloads"] stringByAppendingPathComponent:mod.stringValue] stringByAppendingPathComponent:name];
}
static NSDictionary *character_tab_paused(NSNumber *mod) {   /* {file, got} of a stopped download, or nil */
 if(!character_tab_data_dir()||![NSFileManager.defaultManager fileExistsAtPath:character_tab_resume_path(mod,@".resume")])return nil;
 NSData *bytes=[NSData dataWithContentsOfFile:character_tab_resume_path(mod,@".resume.json")];
 id json=bytes?[NSJSONSerialization JSONObjectWithData:bytes options:0 error:NULL]:nil;
 return [json isKindOfClass:NSDictionary.class]&&[json[@"file"] isKindOfClass:NSDictionary.class]?json:nil;
}
static void character_tab_forget_resume(NSNumber *mod) {
 [NSFileManager.defaultManager removeItemAtPath:character_tab_resume_path(mod,@".resume") error:NULL];
 [NSFileManager.defaultManager removeItemAtPath:character_tab_resume_path(mod,@".resume.json") error:NULL];
}
-(void)resumeDownload:(NSButton *)button{
 if(self.busy||button.tag<0||button.tag>=(NSInteger)self.records.count)return;
 NSNumber *mod=self.records[(NSUInteger)button.tag][@"_idRow"];NSDictionary *paused=character_tab_paused(mod);
 NSData *data=[NSData dataWithContentsOfFile:character_tab_resume_path(mod,@".resume")];
 if(!paused||!data){character_tab_forget_resume(mod);[self install:button];return;}
 self.busy=YES;[self.notes removeObjectForKey:mod];[self fetchFile:paused[@"file"] mod:mod resume:data];
}
-(void)fetchFile:(NSDictionary *)file mod:(NSNumber *)mod{[self fetchFile:file mod:mod resume:nil];}
-(void)fetchFile:(NSDictionary *)file mod:(NSNumber *)mod resume:(NSData *)resume{
 NSString *dir=[[character_tab_data_dir() stringByAppendingPathComponent:@"mod-downloads"] stringByAppendingPathComponent:mod.stringValue];
 NSString *name=[[file[@"_sFile"] lastPathComponent] stringByReplacingOccurrencesOfString:@"/" withString:@"_"];
 NSString *target=[dir stringByAppendingPathComponent:name.length&&![name hasPrefix:@"."]?name:@"mod.zip"];
 [self say:[NSString stringWithFormat:settings_text("正在下载 %@（%.1f MB）…","Downloading %@ (%.1f MB)…"),name,[file[@"_nFilesize"] doubleValue]/1e6]];
 __weak TOTKCharactersPage *weakSelf=self;
 NSMutableDictionary *come=[NSMutableDictionary dictionaryWithObject:@0 forKey:@"got"];   /* how much has come (the timer below) */
 void (^done)(NSURL *,NSURLResponse *,NSError *)=^(NSURL *location,NSURLResponse *response,NSError *error){
  NSInteger code=[response isKindOfClass:NSHTTPURLResponse.class]?((NSHTTPURLResponse *)response).statusCode:0;
  NSString *line=nil;
  dispatch_async(dispatch_get_main_queue(),^{[weakSelf endDownloadRow];});   /* the row as it was, before the file is looked at */
  NSData *again=error.userInfo[NSURLSessionDownloadTaskResumeData];
  if(error&&again.length){   /* stopped or failed with what has come kept: 继续下载 asks for the rest */
   [again writeToFile:character_tab_resume_path(mod,@".resume") atomically:YES];
   const int64_t got=[come[@"got"] longLongValue],total=(int64_t)[file[@"_nFilesize"] longLongValue];
   [[NSJSONSerialization dataWithJSONObject:@{@"file":file,@"got":@(got)} options:0 error:NULL] writeToFile:character_tab_resume_path(mod,@".resume.json") atomically:YES];
   const BOOL stopped=[error.domain isEqualToString:NSURLErrorDomain]&&error.code==NSURLErrorCancelled;
   line=stopped?[NSString stringWithFormat:settings_text("已暂停：%@，点“继续下载”接着下","Paused at %@: Continue picks it up"),character_tab_amount(got,total)]
    :[NSString stringWithFormat:settings_text("下载中断（%@）：已下载 %@，点“继续下载”接着下","Interrupted (%@) at %@: Continue picks it up"),error.localizedDescription,character_tab_amount(got,total)];
   dispatch_async(dispatch_get_main_queue(),^{TOTKCharactersPage *p=weakSelf;if(!p)return;p.busy=NO;
    if(!stopped)p.notes[mod]=line;
    NSButton *row=[p rowButtonOf:mod];if(row)[p setRowButton:row];
    [p say:line];});
   return;
  }
  if(resume&&error&&!again.length&&!([error.domain isEqualToString:NSURLErrorDomain]&&error.code==NSURLErrorCancelled)){   /* the kept part is gone: once from the start */
   character_tab_forget_resume(mod);
   dispatch_async(dispatch_get_main_queue(),^{TOTKCharactersPage *p=weakSelf;if(!p)return;
    p.notes[mod]=settings_text("续传数据已失效，从头下载","The kept part was gone: downloading from the start");[p fetchFile:file mod:mod resume:nil];});
   return;
  }
  character_tab_forget_resume(mod);
  if([error.domain isEqualToString:NSURLErrorDomain]&&error.code==NSURLErrorCancelled)line=settings_text("已取消下载","Download cancelled");
  else if(error||(code!=200&&code!=206)||!location)line=[NSString stringWithFormat:settings_text("下载失败（%@）","Download failed (%@)"),error?error.localizedDescription:[NSString stringWithFormat:@"HTTP %ld",(long)code]];
  else{NSFileManager *fm=NSFileManager.defaultManager;[fm createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:NULL];[fm removeItemAtPath:target error:NULL];
   NSError *move=nil;NSString *wrong=character_tab_unlike(location.path,file);
   if(wrong){[fm removeItemAtURL:location error:NULL];line=[NSString stringWithFormat:settings_text("下载的文件不完整（%@），没有安装，请再试一次","The download is incomplete (%@), not installed; try again"),wrong];}
   else if(![fm moveItemAtURL:location toURL:[NSURL fileURLWithPath:target] error:&move])line=[NSString stringWithFormat:settings_text("没能保存（%@）","Could not keep it (%@)"),move.localizedDescription];
   else{   /* the mod tool next (installDownloaded: its parts, or added and in use) */
    dispatch_async(dispatch_get_main_queue(),^{TOTKCharactersPage *p=weakSelf;if(!p)return;[p installDownloaded:target mod:mod];});
    return;
   }
  }
  const BOOL cancelled=[error.domain isEqualToString:NSURLErrorDomain]&&error.code==NSURLErrorCancelled;
  dispatch_async(dispatch_get_main_queue(),^{TOTKCharactersPage *p=weakSelf;if(!p)return;p.busy=NO;
   if(!cancelled)p.notes[mod]=line;
   NSButton *row=[p rowButtonOf:mod];if(row)[p setRowButton:row];
   [p say:line];});
 };
 NSURLSessionDownloadTask *task=resume?[NSURLSession.sharedSession downloadTaskWithResumeData:resume completionHandler:done]
  :[NSURLSession.sharedSession downloadTaskWithURL:[NSURL URLWithString:file[@"_sDownloadUrl"]] completionHandler:done];
 self.download=task;self.downloadMod=mod;self.downloadAmount=nil;self.downloadFraction=0;[self showDownloadRow];
 [task resume];
 const int64_t size=(int64_t)[file[@"_nFilesize"] longLongValue];
 [NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *timer){   /* main run loop: fetchFile runs on the main thread */
  TOTKCharactersPage *p=weakSelf;
  if(!p||task.state!=NSURLSessionTaskStateRunning||p.download!=task){[timer invalidate];return;}
  const int64_t total=task.countOfBytesExpectedToReceive>0?task.countOfBytesExpectedToReceive:size,got=task.countOfBytesReceived;
  come[@"got"]=@(got);
  p.downloadFraction=total>0?fmin(1,(double)got/(double)total):0;p.downloadAmount=character_tab_amount(got,total);[p updateDownloadRow];
  [p say:character_tab_progress(name,got,total)];
 }];
}

/* The game closes as its close button does (the saves written first); a script waits for it, applies the mods with the
   Launcher's tool and opens the app again. */
/* 重启游戏's script ($1 the game's pid, $2 the Launcher's Python, $3 the app, $4 the apply log, $5 the one-load marker
   beside the profile, $6 the program that opens the app, $7 the profile folder): once the game has exited, the mods are
   applied with the Launcher's tool; only when that worked is the marker written (app/launcher.m hands it to
   runtime_autoload_marker: the newest save is loaded, user 2026-12-04 "1": back in the game without a step); the app
   opens again either way, on the same profile, and this page says how the apply went. */
#define CHARACTER_TAB_RESTART \
 "while kill -0 \"$1\" 2>/dev/null; do sleep 1; done; " \
 "\"$2\" -B -m tools.builder_jobs tab mods apply --app \"$3\" --args '{}' >\"$4\" 2>&1; " \
 "\"$2\" -I -c 'import json,sys; sys.exit(0 if json.load(open(sys.argv[1])).get(\"result\",{}).get(\"ok\") else 1)' \"$4\" 2>/dev/null && : >\"$5\"; " \
 "\"$6\" --env TOTK_PROFILE_DIR=\"$7\" \"$3\""

/* How the last 重启游戏's apply went (its log, read once: renamed to apply-shown.log), or nil. */
static NSString *character_tab_last_apply(NSString *data) {
 if(!data)return nil;
 NSString *log=[data stringByAppendingPathComponent:@"mod-downloads/apply.log"];
 NSData *bytes=[NSData dataWithContentsOfFile:log];if(!bytes)return nil;
 [NSFileManager.defaultManager removeItemAtPath:[log.stringByDeletingLastPathComponent stringByAppendingPathComponent:@"apply-shown.log"] error:NULL];
 [NSFileManager.defaultManager moveItemAtPath:log toPath:[log.stringByDeletingLastPathComponent stringByAppendingPathComponent:@"apply-shown.log"] error:NULL];
 id json=[NSJSONSerialization JSONObjectWithData:bytes options:0 error:NULL];
 NSDictionary *result=[json isKindOfClass:NSDictionary.class]&&[json[@"result"] isKindOfClass:NSDictionary.class]?json[@"result"]:nil;
 if([result[@"ok"] isKindOfClass:NSNumber.class]&&[result[@"ok"] boolValue])return settings_text("模组已应用","The mods are on");
 id why=result[@"message"]?:([json isKindOfClass:NSDictionary.class]?json[@"error"]:nil);
 if(!why){NSString *text=[[NSString alloc] initWithData:bytes encoding:NSUTF8StringEncoding];why=text.length>200?[text substringFromIndex:text.length-200]:text;}
 return [NSString stringWithFormat:settings_text("上次应用模组没有成功：%@","The mods were not applied last time: %@"),[why description]?:@"?"];
}

-(void)restartGame:(id)sender{(void)sender;
 NSString *py=character_tab_info(@"MNGBuildPython"),*repo=character_tab_info(@"MNGSourceRepo"),*app=NSBundle.mainBundle.bundlePath,*data=character_tab_data_dir();
 if(!py||!repo||!data||!(self.added||self.pendingApply))return;
 NSString *log=[data stringByAppendingPathComponent:@"mod-downloads/apply.log"];
 NSTask *task=[NSTask new];task.executableURL=[NSURL fileURLWithPath:@"/bin/sh"];task.currentDirectoryURL=[NSURL fileURLWithPath:repo isDirectory:YES];
 task.arguments=@[@"-c",@CHARACTER_TAB_RESTART,@"mng-apply-mods",[NSString stringWithFormat:@"%d",getpid()],py,app,log,
  [data stringByAppendingPathComponent:@"autoload-once"],@"/usr/bin/open",@(getenv("TOTK_PROFILE_DIR"))];   /* data is its folder (character_tab_data_dir) */
 task.standardOutput=task.standardError=[NSFileHandle fileHandleWithNullDevice];
 NSError *error=nil;
 if(![task launchAndReturnError:&error]){[self say:[NSString stringWithFormat:settings_text("没能重启（%@）","Could not restart (%@)"),error.localizedDescription]];return;}
 self.busy=YES;[self say:settings_text("正在关闭游戏，应用模组后自动重新打开并读取最新存档…","Closing the game; it opens again with the mods, in your newest save…")];
 settings_show(0);mng_close_because("the settings page's restart (character mods)");runtime_front_request_close();
}
-(NSArray<NSView *> *)targets{
 if(self.choice)return [self.choiceButtons copy];   /* a mod's files, then 取消 */
 NSMutableArray<NSView *> *t=[NSMutableArray array];
 if(self.restart.enabled)[t addObject:self.restart];   /* the category: with the mouse (a segmented control is no button to press) */
 for(NSUInteger i=0;i<self.installs.count;i++){
  if(i<self.deletes.count&&self.deletes[i].enabled)[t addObject:self.deletes[i]];
  if(self.installs[i].enabled)[t addObject:self.installs[i]];
 }
 if(self.more.enabled&&!self.more.hidden)[t addObject:self.more];
 return t;
}
@end

@interface TOTKSettingsPanel (CharactersTab)
-(NSView *)charactersPageWithFrame:(NSRect)frame;
-(void)refreshCharactersPage;
-(NSArray<NSView *> *)charactersPageTargets;
@end
@implementation TOTKSettingsPanel (CharactersTab)
-(NSView *)charactersPageWithFrame:(NSRect)frame{
 TOTKCharactersPage *page=[[TOTKCharactersPage alloc] initWithFrame:frame];
 __weak TOTKSettingsPanel *weakSelf=self;
 page.targetsChanged=^{TOTKSettingsPanel *panel=weakSelf;if(panel&&panel.page==SETTINGS_PAGE_CHARACTERS)[panel updateTargets];};
 return page;
}
-(void)refreshCharactersPage{[(TOTKCharactersPage *)self.pages[SETTINGS_PAGE_CHARACTERS] refresh];}
-(NSArray<NSView *> *)charactersPageTargets{return [(TOTKCharactersPage *)self.pages[SETTINGS_PAGE_CHARACTERS] targets];}
@end
