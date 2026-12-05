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
#include <CommonCrypto/CommonDigest.h>   /* character_tab_unlike: GameBanana gives each file's MD5 */

#define CHARACTER_TAB_PER_PAGE 20
void runtime_front_request_close(void);   /* frontend.m: the window's close, the saves written first */
enum { CHARACTER_TAB_ROW_H = 62, CHARACTER_TAB_GAP = 4 };

static BOOL character_tab_shown(NSDictionary *r);
static NSString *character_tab_unlike(NSString *path,NSDictionary *file);   /* below: what GameBanana itself shows by default */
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
 NSSegmentedControl *kind=[NSSegmentedControl segmentedControlWithLabels:@[settings_text("可玩角色","Playable characters"),settings_text("模型外观","Models")]
  trackingMode:NSSegmentSwitchTrackingSelectOne target:self action:@selector(kindChanged:)];
 kind.controlSize=NSControlSizeSmall;kind.selectedSegment=0;kind.refusesFirstResponder=YES;[kind sizeToFit];
 kind.frame=NSMakeRect(18,top-kind.frame.size.height,kind.frame.size.width,kind.frame.size.height);[self addSubview:kind];self.kind=kind;
 NSButton *restart=character_tab_button(settings_text("重启游戏让模组生效","Restart the game to use the mods"),self,@selector(restartGame:));
 restart.frame=NSMakeRect(W-14-restart.frame.size.width,top-restart.frame.size.height,restart.frame.size.width,restart.frame.size.height);
 [self addSubview:restart];self.restart=restart;
 NSTextField *state=character_tab_label(@"",11,0.7);state.frame=NSMakeRect(18,NSMinY(kind.frame)-20,W-36,16);[self addSubview:state];self.state=state;
 NSButton *more=character_tab_button(settings_text("更多","More"),self,@selector(loadMore:));
 more.frame=NSMakeRect(floor((W-more.frame.size.width)/2),6,more.frame.size.width,more.frame.size.height);[self addSubview:more];self.more=more;
 NSScrollView *scroll=[[NSScrollView alloc] initWithFrame:NSMakeRect(0,NSMaxY(more.frame)+4,W,NSMinY(state.frame)-6-NSMaxY(more.frame)-4)];
 scroll.hasVerticalScroller=YES;scroll.autohidesScrollers=YES;scroll.scrollerStyle=NSScrollerStyleOverlay;scroll.drawsBackground=NO;scroll.borderType=NSNoBorder;
 [self addSubview:scroll];self.scroll=scroll;
 self.applied=character_tab_last_apply(character_tab_data_dir());
 restart.toolTip=settings_text("游戏正常关闭，应用模组后重新打开，自动读取最新的存档。还没存的进度会丢：先在游戏里存档",
  "The game closes normally, the mods are applied, and it opens again in your newest save. Progress you have not saved is lost: save first");
 [self refresh];
 return self;
}

-(int)category{return self.kind.selectedSegment==1?SETTINGS_GAMEBANANA_MODELS:SETTINGS_GAMEBANANA_CHARACTERS;}
-(void)kindChanged:(id)sender{(void)sender;[self dismissChoice];self.generation++;self.page=0;self.total=0;[self.records removeAllObjects];self.loading=NO;[self layoutList];[self loadMore:nil];}

/* Twice a second with the panel's tick: the first list once the page is on screen, the buttons, the state line. */
-(void)refresh{
 if(!self.page&&!self.loading&&self.window&&!self.hiddenOrHasHiddenAncestor)[self loadMore:nil];
 BOOL tools=character_tab_info(@"MNGBuildPython")&&character_tab_info(@"MNGSourceRepo")&&character_tab_data_dir();
 NSString *line=self.message?:(self.loading?settings_text("正在读取 GameBanana…","Reading GameBanana…")
  :[NSString stringWithFormat:@"%@%@",self.applied?[self.applied stringByAppendingString:@" · "]:@"",
    [NSString stringWithFormat:settings_text("GameBanana 点赞最多 · 已列出 %lu / %d 个","GameBanana, most liked · %lu of %d listed"),(unsigned long)self.records.count,self.total]]);
 if(!tools)line=settings_text("这个 App 不是用 MNG Launcher 打包的，不能在这里安装模组","This app was not built by MNG Launcher: mods cannot be installed here");
 self.state.stringValue=line;self.state.toolTip=line;
 self.more.enabled=!self.loading&&(int)self.records.count<self.total;
 self.restart.enabled=self.added&&!self.busy;
 for(NSButton *b in self.installs)b.enabled=tools&&!self.busy;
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

/* No adult content on the page (user 2026-12-04: "去掉 成人 内容"). A mod is listed only when GameBanana itself shows it
   by default (_sInitialVisibility "show": not "warn", a mild rating, nor "hide", nudity or sexual content) and it carries
   no content rating at all (_bHasContentRatings: "Skimpy Attire", "Partial Nudity", "Full Nudity", "Sexual Themes"...);
   a name that says so is left out too, for an author who gave no rating. Nor an obsolete mod. The records are dropped
   before the list is drawn, so their pictures are never fetched. On 2026-12-04 the Models list's top 60 had 7 rated
   ones (6 "hide", 1 "warn"); the Playable Characters list's had none. */
/* What a downloaded file is not that GameBanana says it is (its size, its MD5), or nil: a cut-off or damaged download is
   never handed to the mod tool. GameBanana gives only MD5; it is a check against damage, not a signature. */
static NSString *character_tab_unlike(NSString *path,NSDictionary *file) {
 NSData *data=[NSData dataWithContentsOfFile:path options:NSDataReadingMappedIfSafe error:NULL];
 if(!data)return @"?";
 id size=file[@"_nFilesize"],md5=file[@"_sMd5Checksum"];
 if([size isKindOfClass:NSNumber.class]&&[size longLongValue]>0&&(long long)data.length!=[size longLongValue])
  return [NSString stringWithFormat:@"%.1f / %.1f MB",data.length/1e6,[size doubleValue]/1e6];
 if([md5 isKindOfClass:NSString.class]&&[md5 length]==32){
  unsigned char d[CC_MD5_DIGEST_LENGTH];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
  CC_MD5(data.bytes,(CC_LONG)data.length,d);
#pragma clang diagnostic pop
  NSMutableString *hex=[NSMutableString string];for(int i=0;i<CC_MD5_DIGEST_LENGTH;i++)[hex appendFormat:@"%02x",d[i]];
  if(![hex isEqualToString:[md5 lowercaseString]])return @"MD5";
 }
 return nil;
}

static BOOL character_tab_shown(NSDictionary *r) {
 id seen=r[@"_sInitialVisibility"],rated=r[@"_bHasContentRatings"],obsolete=r[@"_bIsObsolete"],name=r[@"_sName"];
 if([obsolete isKindOfClass:NSNumber.class]&&[obsolete boolValue])return NO;
 if([rated isKindOfClass:NSNumber.class]&&[rated boolValue])return NO;
 if([seen isKindOfClass:NSString.class]&&![seen isEqualToString:@"show"])return NO;
 if([name isKindOfClass:NSString.class])
  for(NSString *word in @[@"nsfw",@"nude",@"naked",@"topless",@"hentai",@"lewd",@"18+"])
   if([name rangeOfString:word options:NSCaseInsensitiveSearch].location!=NSNotFound)return NO;
 return YES;
}
/* "1.4.0–1.4.2" from the mod's "Game Version: Version 1.4.2" tags; "" without them. */
static NSString *character_tab_versions(NSDictionary *r) {
 NSMutableArray<NSString *> *v=[NSMutableArray array];
 for(id tag in [r[@"_aTags"] isKindOfClass:NSArray.class]?r[@"_aTags"]:@[])
  if([tag isKindOfClass:NSString.class]&&[tag hasPrefix:@"Game Version: Version "])[v addObject:[tag substringFromIndex:22]];
 return v.count<2?(v.firstObject?:@""):[NSString stringWithFormat:@"%@–%@",v.firstObject,v.lastObject];
}
static NSURL *character_tab_picture_url(NSDictionary *r) {
 NSDictionary *media=[r[@"_aPreviewMedia"] isKindOfClass:NSDictionary.class]?r[@"_aPreviewMedia"]:nil;
 NSArray *images=[media[@"_aImages"] isKindOfClass:NSArray.class]?media[@"_aImages"]:nil;NSDictionary *first=images.firstObject;
 if(![first isKindOfClass:NSDictionary.class]||![first[@"_sBaseUrl"] isKindOfClass:NSString.class])return nil;
 NSString *file=[first[@"_sFile100"] isKindOfClass:NSString.class]?first[@"_sFile100"]:first[@"_sFile"];
 return [file isKindOfClass:NSString.class]?[NSURL URLWithString:[NSString stringWithFormat:@"%@/%@",first[@"_sBaseUrl"],file]]:nil;
}

-(void)layoutList{
 [self.installs removeAllObjects];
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
  NSString *name=[r[@"_sName"] isKindOfClass:NSString.class]?r[@"_sName"]:@"?";
  NSTextField *title=character_tab_label(name,13,0.95);title.font=[NSFont systemFontOfSize:13 weight:NSFontWeightSemibold];
  title.frame=NSMakeRect(98,CHARACTER_TAB_ROW_H-26,NSMinX(install.frame)-98-8,18);title.toolTip=name;[band addSubview:title];
  NSString *versions=character_tab_versions(r),*who=[r[@"_aSubmitter"] isKindOfClass:NSDictionary.class]&&[r[@"_aSubmitter"][@"_sName"] isKindOfClass:NSString.class]?r[@"_aSubmitter"][@"_sName"]:@"";
  NSString *detail=[NSString stringWithFormat:@"♥ %@ · %@%@",r[@"_nLikeCount"]?:@0,who,versions.length?[NSString stringWithFormat:settings_text(" · 游戏版本 %@"," · game %@"),versions]:@""];
  NSTextField *sub=character_tab_label(detail,11,0.7);sub.frame=NSMakeRect(98,10,NSMinX(install.frame)-98-8,16);sub.toolTip=detail;[band addSubview:sub];
 }
 self.scroll.documentView=doc;[doc scrollPoint:NSMakePoint(0,doc.frame.size.height)];
 if(self.targetsChanged)self.targetsChanged();
}

/* --- installing --------------------------------------------------------------------------------------------------- */
/* One call of the Launcher's mod tool: its JSON answer, or nil (the reason in *error). Off the main thread. */
static NSDictionary *character_tab_tool(NSString *action, NSDictionary *args, NSString **error) {
 NSString *py=character_tab_info(@"MNGBuildPython"),*repo=character_tab_info(@"MNGSourceRepo");
 NSData *argsJson=[NSJSONSerialization dataWithJSONObject:args?:@{} options:0 error:NULL];
 NSTask *task=[NSTask new];task.executableURL=[NSURL fileURLWithPath:py];task.currentDirectoryURL=[NSURL fileURLWithPath:repo isDirectory:YES];
 task.arguments=@[@"-B",@"-m",@"tools.builder_jobs",@"tab",@"mods",action,@"--app",NSBundle.mainBundle.bundlePath,@"--args",[[NSString alloc] initWithData:argsJson encoding:NSUTF8StringEncoding]];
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
/* The library before, the file added, then every valid mod it added switched on. Off the main thread; the line to show. */
static NSString *character_tab_add(NSString *file, BOOL *added) {
 NSString *error=nil;NSDictionary *before=character_tab_tool(@"state",@{@"full":@NO},&error);
 if(!before)return [NSString stringWithFormat:settings_text("模组工具：%@","The mod tool: %@"),error];
 NSDictionary *after=character_tab_tool(@"add",@{@"path":file},&error);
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
 NSNumber *mod=self.records[(NSUInteger)button.tag][@"_idRow"];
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
/* The files as buttons over the list, and 取消: a pop-up menu runs its own loop on the main thread, so the window's close
   (the saves, an agent's close, the idle watchdog) waits until someone picks with the mouse, and a controller cannot
   pick at all (2026-12-05, Breath of the Wild's Linkle mod: two files, the game held open by the menu). */
-(void)offerFiles:(NSArray<NSDictionary *> *)files mod:(NSNumber *)mod{
 [self dismissChoice];
 self.choiceFiles=files;self.choiceMod=mod;self.choiceButtons=[NSMutableArray array];
 NSRect frame=self.scroll.frame;CGFloat W=frame.size.width,rowH=30;
 NSScrollView *choice=[[NSScrollView alloc] initWithFrame:frame];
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
 self.scroll.hidden=NO;self.more.hidden=NO;
 if(self.targetsChanged)self.targetsChanged();
}
-(void)chooseFile:(NSButton *)button{
 NSDictionary *file=button.tag>=0&&button.tag<(NSInteger)self.choiceFiles.count?self.choiceFiles[(NSUInteger)button.tag]:nil;
 NSNumber *mod=self.choiceMod;[self dismissChoice];
 if(!file){[self say:@""];return;}
 self.busy=YES;[self fetchFile:file mod:mod];
}
-(void)fetchFile:(NSDictionary *)file mod:(NSNumber *)mod{
 NSString *dir=[[character_tab_data_dir() stringByAppendingPathComponent:@"mod-downloads"] stringByAppendingPathComponent:mod.stringValue];
 NSString *name=[[file[@"_sFile"] lastPathComponent] stringByReplacingOccurrencesOfString:@"/" withString:@"_"];
 NSString *target=[dir stringByAppendingPathComponent:name.length&&![name hasPrefix:@"."]?name:@"mod.zip"];
 [self say:[NSString stringWithFormat:settings_text("正在下载 %@（%.1f MB）…","Downloading %@ (%.1f MB)…"),name,[file[@"_nFilesize"] doubleValue]/1e6]];
 __weak TOTKCharactersPage *weakSelf=self;
 [[NSURLSession.sharedSession downloadTaskWithURL:[NSURL URLWithString:file[@"_sDownloadUrl"]] completionHandler:^(NSURL *location,NSURLResponse *response,NSError *error){
  NSInteger code=[response isKindOfClass:NSHTTPURLResponse.class]?((NSHTTPURLResponse *)response).statusCode:0;
  NSString *line=nil;BOOL added=NO;
  if(error||code!=200||!location)line=[NSString stringWithFormat:settings_text("下载失败（%@）","Download failed (%@)"),error?error.localizedDescription:[NSString stringWithFormat:@"HTTP %ld",(long)code]];
  else{NSFileManager *fm=NSFileManager.defaultManager;[fm createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:NULL];[fm removeItemAtPath:target error:NULL];
   NSError *move=nil;NSString *wrong=character_tab_unlike(location.path,file);
   if(wrong){[fm removeItemAtURL:location error:NULL];line=[NSString stringWithFormat:settings_text("下载的文件不完整（%@），没有安装，请再试一次","The download is incomplete (%@), not installed; try again"),wrong];}
   else if(![fm moveItemAtURL:location toURL:[NSURL fileURLWithPath:target] error:&move])line=[NSString stringWithFormat:settings_text("没能保存（%@）","Could not keep it (%@)"),move.localizedDescription];
   else line=character_tab_add(target,&added);   /* the mod tool, here off the main thread */
  }
  dispatch_async(dispatch_get_main_queue(),^{TOTKCharactersPage *p=weakSelf;if(!p)return;p.busy=NO;if(added)p.added=YES;[p say:line];});
 }] resume];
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
 if(!py||!repo||!data||!self.added)return;
 NSString *log=[data stringByAppendingPathComponent:@"mod-downloads/apply.log"];
 NSTask *task=[NSTask new];task.executableURL=[NSURL fileURLWithPath:@"/bin/sh"];task.currentDirectoryURL=[NSURL fileURLWithPath:repo isDirectory:YES];
 task.arguments=@[@"-c",@CHARACTER_TAB_RESTART,@"mng-apply-mods",[NSString stringWithFormat:@"%d",getpid()],py,app,log,
  [data stringByAppendingPathComponent:@"autoload-once"],@"/usr/bin/open",@(getenv("TOTK_PROFILE_DIR"))];   /* data is its folder (character_tab_data_dir) */
 task.standardOutput=task.standardError=[NSFileHandle fileHandleWithNullDevice];
 NSError *error=nil;
 if(![task launchAndReturnError:&error]){[self say:[NSString stringWithFormat:settings_text("没能重启（%@）","Could not restart (%@)"),error.localizedDescription]];return;}
 self.busy=YES;[self say:settings_text("正在关闭游戏，应用模组后自动重新打开并读取最新存档…","Closing the game; it opens again with the mods, in your newest save…")];
 settings_show(0);runtime_front_request_close();
}
-(NSArray<NSView *> *)targets{
 if(self.choice)return [self.choiceButtons copy];   /* a mod's files, then 取消 */
 NSMutableArray<NSView *> *t=[NSMutableArray array];
 if(self.restart.enabled)[t addObject:self.restart];   /* the category: with the mouse (a segmented control is no button to press) */
 for(NSButton *b in self.installs)if(b.enabled)[t addObject:b];
 if(self.more.enabled)[t addObject:self.more];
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
