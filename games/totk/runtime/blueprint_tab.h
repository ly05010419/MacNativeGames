/* The 蓝图 page (Tears of the Kingdom 1.4.3 on the Mac; included by settings_panel.h; user 2026-12-06: "蓝图tab 加上 ，列出
   自己的蓝图 可以点击按钮 分享，网站新添加 蓝图分享页面 类似图片分享 大家可以看到", then "网站上 不支持下载 只能用我的 设置
   蓝图tab添加 在 蓝图tab里 列出来网站的分享 用户可以选择 导入都哪里 比如第一个蓝图"; the file import of 2026-12-05 kept).
   Top: the newest save and how full its Autobuild history is (with how the last import went); 要导入 (the blueprint the
   import takes: one picked from the site below, or a file, 选择文件 / 打开文件夹); 导入到 (排第一, or 第 N 个: in place of
   the entry at that place, keeping it, settings_blueprints.h) and 导入 (straight into the game being played, user
   2026-12-06 "直接生效": blueprint_live.h; 我的蓝图 shows it once the game has saved).
   Below, two views. 网站分享: what players shared on the site (blueprint_site.h), newest first, four to a row, the site's
   picture of each, its player and size; 选择 fetches that blueprint into the blueprints folder (shared-<id>.cai) and makes
   it the one to import; 更多 for older ones. 我的蓝图: the newest save's history as the game last saved it, in its order,
   the game's own picture of each entry when its picture cache has one drawn (profile/cache/0/icon/Draft_NNN.png; the
   game writes empty ones too, and none for an import until it draws it), else the same blueprint's picture on the site
   (by SHA-256: what was imported from there), a star on the favourites, and 分享 / 撤回分享: 分享 sends that one entry, nothing else (the job's `blueprint_export` reads its 6688
   bytes from the save, checked against the entry shown, as the game may have saved since) with the game's picture as a
   small JPEG, under the board's random id (the screenshots' anonymous name). Which entries are shared is the site's list
   of the player's own (matched by SHA-256), read when the page is shown and at most once a minute. The site's lists are
   read only while the page is shown; nothing is sent until the player presses 分享. */
#pragma once
#include "blueprint_site.h"

#define BLUEPRINT_TAB_COLUMNS 4
#define BLUEPRINT_TAB_GAP 10.0
#define BLUEPRINT_TAB_PAD 5.0
#define BLUEPRINT_TAB_TEXT_H 34.0
#define BLUEPRINT_TAB_REFETCH_S 60.0
#define BLUEPRINT_TAB_FLASH_S 6.0

enum { BLUEPRINT_VIEW_SITE, BLUEPRINT_VIEW_MINE };
static int blueprint_tab_view=BLUEPRINT_VIEW_SITE;   /* kept while the app runs */

/* The file a shared blueprint is fetched to. */
static NSString *blueprint_shared_path(NSString *shareId) {
 NSString *folder=blueprint_folder();return folder?[folder stringByAppendingPathComponent:[NSString stringWithFormat:@"shared-%@.cai",shareId]]:nil;
}

@class TOTKBlueprintsPage;

/* One tile: a history entry (我的蓝图) or a shared blueprint (网站分享); a controller reaches its button. */
@interface TOTKBlueprintCell:NSView
@property(copy) NSDictionary *row;
@property BOOL site;
@property(strong) NSButton *button;
@property(weak) TOTKBlueprintsPage *owner;
+(CGFloat)heightForWidth:(CGFloat)w;
-(NSString *)key;
-(void)showState;
@end

@interface TOTKBlueprintsGrid:NSView
@end
@implementation TOTKBlueprintsGrid
-(BOOL)isFlipped{return YES;}
@end

/* 导入到: a menu with the mouse; with a controller (A, which presses) the next choice. */
@interface TOTKBlueprintPlacePopUp:NSPopUpButton
@end
@implementation TOTKBlueprintPlacePopUp
-(void)performClick:(id)sender{
 (void)sender;if(self.numberOfItems<2)return;
 [self selectItemAtIndex:(self.indexOfSelectedItem+1)%self.numberOfItems];[self sendAction:self.action to:self.target];
}
@end

@interface TOTKBlueprintsPage:NSView
@property(strong) NSTextField *state, *fileLabel, *placeLabel, *status, *note;
@property(strong) NSButton *chooseButton, *folderButton, *importButton, *siteButton, *mineButton, *moreButton;
@property(strong) TOTKBlueprintPlacePopUp *place;
@property(strong) NSScrollView *scroll;
@property(strong) TOTKBlueprintsGrid *grid;
@property(strong) NSArray<TOTKBlueprintCell *> *cells;
@property(copy) NSString *signature, *placeSignature;      /* what the grid and 导入到 show: made again when it changes */
@property(strong) NSDictionary<NSString *,NSString *> *shared;   /* my entries' sha256 -> the site's id; nil until read */
@property(strong) NSArray<NSDictionary *> *siteList;       /* the site's shared blueprints; nil until read */
@property(copy) NSString *siteNext;                        /* the next page's id, nil at the end */
@property(strong) NSMutableSet<NSString *> *busy;          /* the tiles (key) under way */
@property(strong) NSSet<NSString *> *bare;                 /* my shares the site has no picture of (sha256) */
@property(strong) NSMutableSet<NSString *> *pictureTried;  /* the ones a picture was sent for, once a page */
@property(copy) NSString *sharedError, *siteError, *flash;
@property double flashUntil, fetchedAt, siteFetchedAt;
@property BOOL fetching, siteFetching;
@property(copy) void (^targetsChanged)(void);
-(void)refresh;
-(void)pressed:(TOTKBlueprintCell *)cell;
-(NSString *)siteIdOfSha:(NSString *)sha;
-(NSArray<NSView *> *)targets;
@end

static NSTextField *blueprint_tab_label(NSString *text, CGFloat size, CGFloat white, NSTextAlignment align) {
 NSTextField *l=[NSTextField labelWithString:text];l.font=[NSFont systemFontOfSize:size];l.alignment=align;
 l.textColor=[NSColor colorWithCalibratedWhite:white alpha:1];l.lineBreakMode=NSLineBreakByTruncatingTail;return l;
}
static NSButton *blueprint_tab_button(NSString *title, id target, SEL action) {
 NSButton *b=[NSButton buttonWithTitle:title target:target action:action];b.refusesFirstResponder=YES;[b sizeToFit];return b;
}
static NSString *blueprint_row_text(NSDictionary *row) {
 NSString *size=blueprint_size_text(row);return size.length?[NSString stringWithFormat:@"%@ · %@",blueprint_parts(row),size]:blueprint_parts(row);
}

@implementation TOTKBlueprintCell
+(CGFloat)heightForWidth:(CGFloat)w{return BLUEPRINT_TAB_PAD+floor((w-2*BLUEPRINT_TAB_PAD)*9/16)+BLUEPRINT_TAB_TEXT_H+BLUEPRINT_TAB_PAD;}
-(instancetype)initWithRow:(NSDictionary *)row site:(BOOL)site width:(CGFloat)w owner:(TOTKBlueprintsPage *)owner{
 CGFloat h=[TOTKBlueprintCell heightForWidth:w],iw=w-2*BLUEPRINT_TAB_PAD,ih=floor(iw*9/16);
 if(!(self=[super initWithFrame:NSMakeRect(0,0,w,h)]))return nil;
 self.row=row;self.site=site;self.owner=owner;self.wantsLayer=YES;
 NSView *box=[[NSView alloc] initWithFrame:NSMakeRect(BLUEPRINT_TAB_PAD,h-BLUEPRINT_TAB_PAD-ih,iw,ih)];box.wantsLayer=YES;
 box.layer.backgroundColor=[NSColor colorWithCalibratedWhite:0 alpha:0.35].CGColor;box.layer.cornerRadius=3;[self addSubview:box];
 NSImageView *view=[[NSImageView alloc] initWithFrame:box.bounds];view.imageScaling=NSImageScaleProportionallyUpOrDown;
 view.imageFrameStyle=NSImageFrameNone;view.editable=NO;
 BOOL picture=NO;
 if(site&&[row[@"picture"] boolValue]){   /* the site's picture, when it comes */
  picture=YES;[box addSubview:view];
  blueprint_fetch_picture(row[@"id"],^(NSImage *image){view.image=image;});
 }else if(!site&&[row[@"picture_file"] isKindOfClass:NSString.class]){
  NSImage *image=[[NSImage alloc] initWithContentsOfFile:row[@"picture_file"]];
  if(image){picture=YES;view.image=image;[box addSubview:view];}
 }
 NSString *siteId=!site&&!picture?[owner siteIdOfSha:row[@"sha256"]]:nil;
 if(siteId){   /* no picture of the game's (none drawn yet, or an empty one): the same blueprint's on the site */
  picture=YES;[box addSubview:view];
  blueprint_fetch_picture(siteId,^(NSImage *image){view.image=image;});
 }
 if(!picture){   /* no picture of it: what it is made of */
  NSTextField *parts=blueprint_tab_label(blueprint_parts(row),13,0.9,NSTextAlignmentCenter);parts.font=[NSFont systemFontOfSize:13 weight:NSFontWeightSemibold];
  parts.frame=NSMakeRect(0,floor(ih/2)+2,iw,18);[box addSubview:parts];
  NSTextField *size=blueprint_tab_label(blueprint_size_text(row),11,0.65,NSTextAlignmentCenter);size.frame=NSMakeRect(0,floor(ih/2)-16,iw,15);[box addSubview:size];
 }
 NSString *title;
 if(site)title=[row[@"me"] boolValue]?[NSString stringWithFormat:settings_text("%@（我的）","%@ (mine)"),row[@"name"]?:@"?"]:[row[@"name"] description]?:@"?";
 else{
  NSMutableArray *actors=[NSMutableArray array];
  for(NSDictionary *a in [row[@"actors"] isKindOfClass:NSArray.class]?row[@"actors"]:@[])
   if([a isKindOfClass:NSDictionary.class])[actors addObject:[NSString stringWithFormat:@"%@ ×%@",a[@"actor"],a[@"count"]]];
  self.toolTip=[actors componentsJoinedByString:@"\n"];
  title=[NSString stringWithFormat:settings_text("第 %ld 个%@","#%ld%@"),(long)[row[@"order"] integerValue]+1,[row[@"favorite"] boolValue]?@" ★":@""];
 }
 NSTextField *name=blueprint_tab_label(title,11,0.92,NSTextAlignmentLeft);name.font=[NSFont systemFontOfSize:11 weight:NSFontWeightMedium];
 name.frame=NSMakeRect(BLUEPRINT_TAB_PAD,BLUEPRINT_TAB_PAD+16,iw,15);[self addSubview:name];
 NSTextField *what=blueprint_tab_label(row[@"error"]?row[@"error"]:blueprint_row_text(row),10,0.65,NSTextAlignmentLeft);
 what.frame=NSMakeRect(BLUEPRINT_TAB_PAD,BLUEPRINT_TAB_PAD,iw,14);[self addSubview:what];
 if(self.key){
  NSButton *b=[NSButton buttonWithTitle:@"" target:self action:@selector(press:)];
  b.controlSize=NSControlSizeSmall;b.font=[NSFont systemFontOfSize:11];b.refusesFirstResponder=YES;self.button=b;[self addSubview:b];
  [self showState];
  what.frame=NSMakeRect(BLUEPRINT_TAB_PAD,BLUEPRINT_TAB_PAD,iw-b.frame.size.width-4,14);
 }
 return self;
}
/* What the page knows the tile by: the site's id, or the entry's sha256 (nil: an entry that does not read). */
-(NSString *)key{
 id k=self.site?self.row[@"id"]:self.row[@"sha256"];return [k isKindOfClass:NSString.class]?k:nil;
}
-(BOOL)chosen{
 NSString *path=self.site?blueprint_shared_path(self.key):nil;return path&&[blueprint_chosen()[@"path"] isEqual:path];
}
/* 我的蓝图: 分享, or 撤回分享 when the site has it (green); disabled until the site's list is read. 网站分享: 选择, or 已选择
   for the one to import (green). 请稍候… while one is under way. */
-(void)showState{
 if(!self.button)return;
 BOOL busy=[self.owner.busy containsObject:self.key],marked=self.site?[self chosen]:self.owner.shared[self.key]!=nil;
 NSString *title=busy?settings_text("请稍候…","Wait…"):self.site?(marked?settings_text("已选择","Chosen"):settings_text("选择","Choose"))
  :marked?settings_text("撤回分享","Take back"):settings_text("分享","Share");
 if(![self.button.title isEqualToString:title]){self.button.title=title;[self.button sizeToFit];
  NSSize s=self.button.frame.size;self.button.frame=NSMakeRect(self.frame.size.width-BLUEPRINT_TAB_PAD-s.width,BLUEPRINT_TAB_PAD-3,s.width,s.height);}
 BOOL on=!busy&&(self.site?!marked:self.owner.shared!=nil);   /* 分享 first needs the site's list: else it could not tell */
 if(self.button.enabled!=on)self.button.enabled=on;
 self.layer.borderWidth=marked?2:0;self.layer.cornerRadius=5;self.layer.borderColor=NSColor.systemGreenColor.CGColor;
}
-(void)press:(NSButton *)button{(void)button;[self.owner pressed:self];}
@end

@implementation TOTKBlueprintsPage
-(instancetype)initWithFrame:(NSRect)frame{
 if(!(self=[super initWithFrame:frame]))return nil;
 CGFloat W=frame.size.width,H=frame.size.height,y=H-12;
 self.cells=@[];self.busy=[NSMutableSet set];
 NSTextField *state=blueprint_tab_label(@"",11,0.75,NSTextAlignmentLeft);state.frame=NSMakeRect(18,y-16,W-36,16);[self addSubview:state];self.state=state;
 y-=16+8;
 /* 要导入: the blueprint, 选择文件, 打开文件夹 */
 self.folderButton=blueprint_tab_button(settings_text("打开文件夹","Open folder"),self,@selector(openFolder:));
 self.chooseButton=blueprint_tab_button(settings_text("选择文件","Choose a file"),self,@selector(chooseFile:));
 CGFloat bh=self.folderButton.frame.size.height,x=W-18;
 for(NSButton *b in @[self.folderButton,self.chooseButton]){x-=b.frame.size.width;b.frame=NSMakeRect(x,y-bh,b.frame.size.width,bh);[self addSubview:b];x-=6;}
 NSTextField *file=blueprint_tab_label(@"",12,0.9,NSTextAlignmentLeft);file.lineBreakMode=NSLineBreakByTruncatingMiddle;
 file.frame=NSMakeRect(18,y-bh+floor((bh-17)/2),x-18-4,17);[self addSubview:file];self.fileLabel=file;
 y-=bh+6;
 /* 导入到 and 导入 */
 self.importButton=blueprint_tab_button(settings_text("导入","Import"),self,@selector(importFile:));
 self.importButton.frame=NSMakeRect(W-18-self.importButton.frame.size.width,y-bh,self.importButton.frame.size.width,bh);[self addSubview:self.importButton];
 NSTextField *placeLabel=blueprint_tab_label(settings_text("导入到","Import to"),12,0.9,NSTextAlignmentLeft);[placeLabel sizeToFit];
 placeLabel.frame=NSMakeRect(18,y-bh+floor((bh-17)/2),placeLabel.frame.size.width,17);[self addSubview:placeLabel];self.placeLabel=placeLabel;
 TOTKBlueprintPlacePopUp *place=[[TOTKBlueprintPlacePopUp alloc] initWithFrame:NSMakeRect(NSMaxX(placeLabel.frame)+8,y-bh,
  NSMinX(self.importButton.frame)-NSMaxX(placeLabel.frame)-8-10,bh) pullsDown:NO];
 place.target=self;place.action=@selector(placeChanged:);place.refusesFirstResponder=YES;[self addSubview:place];self.place=place;
 y-=bh+10;
 /* the two views */
 self.siteButton=blueprint_tab_button(settings_text("网站分享","Shared on the site"),self,@selector(showView:));
 self.mineButton=blueprint_tab_button(settings_text("我的蓝图","My blueprints"),self,@selector(showView:));
 x=14;for(NSButton *b in @[self.siteButton,self.mineButton]){[b setButtonType:NSButtonTypePushOnPushOff];b.frame=NSMakeRect(x,y-bh,b.frame.size.width,bh);[self addSubview:b];x+=b.frame.size.width+6;}
 y-=bh+6;
 CGFloat noteH=30,bottom=8+noteH+4;
 NSScrollView *scroll=[[NSScrollView alloc] initWithFrame:NSMakeRect(14,bottom,W-28,fmax(0,y-bottom))];
 scroll.hasVerticalScroller=YES;scroll.autohidesScrollers=YES;scroll.scrollerStyle=NSScrollerStyleOverlay;scroll.drawsBackground=NO;scroll.borderType=NSNoBorder;
 TOTKBlueprintsGrid *grid=[[TOTKBlueprintsGrid alloc] initWithFrame:NSMakeRect(0,0,scroll.contentSize.width,scroll.contentSize.height)];
 scroll.documentView=grid;[self addSubview:scroll];self.scroll=scroll;self.grid=grid;
 self.moreButton=blueprint_tab_button(settings_text("更多","More"),self,@selector(more:));
 NSTextField *status=blueprint_tab_label(@"",12,0.7,NSTextAlignmentCenter);status.frame=NSMakeRect(20,NSMidY(scroll.frame)-10,W-40,20);[self addSubview:status];self.status=status;
 NSTextField *note=blueprint_tab_label(@"",10.5,0.6,NSTextAlignmentCenter);
 note.lineBreakMode=NSLineBreakByWordWrapping;note.maximumNumberOfLines=2;note.frame=NSMakeRect(30,8,W-60,noteH);[self addSubview:note];self.note=note;
 [self showTop];[self showStatus];   /* nothing is read until the page is shown (refresh) */
 return self;
}

/* The site's id of a blueprint with these bytes and a picture there (the site's list, else the player's own shares). */
-(NSString *)siteIdOfSha:(NSString *)sha{
 if(![sha isKindOfClass:NSString.class])return nil;
 for(NSDictionary *r in self.siteList)if([r[@"sha"] isEqual:sha]&&[r[@"picture"] boolValue])return r[@"id"];
 return nil;
}
/* The shared blueprint the file is, when it is one fetched from the site. */
-(NSDictionary *)siteRowOfPath:(NSString *)path{
 for(NSDictionary *r in self.siteList)if([blueprint_shared_path(r[@"id"]) isEqual:path])return r;
 return nil;
}
-(void)showTop{
 NSString *save;
 if(!blueprint_view)save=settings_text("正在读存档…","Reading the save…");
 else if([blueprint_view[@"save_error"] isKindOfClass:NSString.class])save=blueprint_view[@"save_error"];
 else save=[NSString stringWithFormat:settings_text("最新存档 %@ · 究极建造历史 %lu / 30 个","Newest save %@ · Autobuild history %lu / 30"),blueprint_view[@"slot"],(unsigned long)blueprint_entries().count];
 BOOL flash=self.flash&&CACurrentMediaTime()<self.flashUntil;
 NSString *error=blueprint_tab_view==BLUEPRINT_VIEW_SITE?self.siteError:self.sharedError;
 NSString *tail=flash?self.flash:blueprint_said?blueprint_said:error?[NSString stringWithFormat:settings_text("读不到网站（%@）","The site could not be read (%@)"),error]:nil;
 NSString *text=tail?[NSString stringWithFormat:@"%@ · %@",save,tail]:save;
 if(![self.state.stringValue isEqualToString:text]){self.state.stringValue=text;self.state.toolTip=text;}
 self.state.textColor=flash?NSColor.systemOrangeColor:[NSColor colorWithCalibratedWhite:0.75 alpha:1];
 NSDictionary *f=blueprint_chosen(),*shared=f?[self siteRowOfPath:f[@"path"]]:nil;
 NSString *fileText=!f?settings_text("要导入：在“网站分享”里选一个，或选择文件","To import: choose one shared on the site, or a file")
  :f[@"error"]?[NSString stringWithFormat:@"%@：%@",f[@"name"],f[@"error"]]
  :shared?[NSString stringWithFormat:settings_text("要导入：网站分享，%@ 的（%@）","To import: shared by %@ (%@)"),shared[@"name"],blueprint_row_text(shared)]
  :[NSString stringWithFormat:settings_text("要导入：%@（%@）","To import: %@ (%@)"),f[@"name"],blueprint_row_text(f)];
 if(![self.fileLabel.stringValue isEqualToString:fileText]){self.fileLabel.stringValue=fileText;self.fileLabel.toolTip=f[@"path"]?:fileText;}
 BOOL canImport=f&&!f[@"error"]&&!blueprint_importing;
 if(self.importButton.enabled!=canImport)self.importButton.enabled=canImport;
 [self showPlace];
 NSString *note=blueprint_tab_view==BLUEPRINT_VIEW_SITE
  ?settings_text("大家在网站上分享的蓝图。点“选择”，再选“导入到”哪个位置（排第一，或替换第 N 个），点“导入”，马上就在究极建造里。","Blueprints players shared on the site. Choose one, pick where it goes (first, or in place of #N), then Import: it is in Autobuild at once.")
  :settings_text("最新存档里究极建造的历史（游戏上次存档时的），从新到旧。“分享”只上传那一条和它的小图，匿名名字和截图分享一样。没有图的：游戏的图片缓存里还没有它。","Your newest save's Autobuild history as last saved, newest first. Share sends only that blueprint and its small picture, under your screenshots' anonymous name.");
 if(![self.note.stringValue isEqualToString:note])self.note.stringValue=note;
 for(NSButton *b in @[self.siteButton,self.mineButton]){   /* the view shown: on, in the accent colour */
  BOOL on=(b==self.mineButton)==(blueprint_tab_view==BLUEPRINT_VIEW_MINE);
  b.state=on?NSControlStateValueOn:NSControlStateValueOff;b.bezelColor=on?NSColor.controlAccentColor:nil;}
}
/* 导入到: 排第一, then each entry in the history's order (made again when the history changes). */
-(void)showPlace{
 NSArray<NSDictionary *> *entries=blueprint_entries();
 NSMutableArray *parts=[NSMutableArray arrayWithObject:blueprint_lang()];
 for(NSDictionary *r in entries)[parts addObject:[NSString stringWithFormat:@"%@/%@/%@/%@",r[@"index"],r[@"order"],r[@"parts"],r[@"favorite"]]];
 [parts addObject:[blueprint_view[@"free"] description]?:@""];
 NSString *signature=[parts componentsJoinedByString:@"|"];
 if(![signature isEqualToString:self.placeSignature?:@"-"]){
  self.placeSignature=signature;[self.place removeAllItems];
  BOOL room=[blueprint_view[@"free"] isKindOfClass:NSNumber.class];
  [self.place addItemWithTitle:room?settings_text("排第一（用一个空位）","First (into a free place)")
   :settings_text("排第一（历史满了：换掉最旧的、没收藏的）","First (the history is full: the oldest that is not a favourite goes)")];
  self.place.lastItem.tag=-1;
  for(NSDictionary *r in entries){
   [self.place addItemWithTitle:[NSString stringWithFormat:settings_text("第 %ld 个（替换它：%@%@）","#%ld (in place of it: %@%@)"),(long)[r[@"order"] integerValue]+1,
    blueprint_parts(r),[r[@"favorite"] boolValue]?settings_text("，收藏的",", a favourite"):@""]];
   self.place.lastItem.tag=[r[@"index"] integerValue];
  }
 }
 NSInteger tag=blueprint_place();
 if(self.place.selectedTag!=tag)[self.place selectItemWithTag:tag];
 BOOL on=blueprint_view&&!blueprint_view[@"save_error"];
 if(self.place.enabled!=on)self.place.enabled=on;
}
-(void)placeChanged:(NSPopUpButton *)pop{blueprint_replace=pop.selectedTag;[self showTop];}
-(void)showStatus{
 NSString *text=@"";
 if(!self.cells.count){
  if(blueprint_tab_view==BLUEPRINT_VIEW_SITE)text=self.siteList?settings_text("网站上还没有人分享蓝图","No one has shared a blueprint yet")
   :self.siteError?@"":settings_text("正在读网站…","Reading the site…");
  else text=!blueprint_view?settings_text("正在读存档…","Reading the save…")
   :blueprint_view[@"save_error"]?@"":settings_text("究极建造的历史是空的","The Autobuild history is empty");
 }
 if(![self.status.stringValue isEqualToString:text])self.status.stringValue=text;
}

/* Twice a second with the panel's tick while shown: the save again when older than 3 s (settings_blueprints.h); the view's
   list from the site when a minute old (the site's first page only while no older one was asked for). The site's list is
   read once in 我的蓝图 too: its pictures stand in for entries the game has none of. */
-(void)refresh{
 blueprint_read();
 double now=CACurrentMediaTime();
 if(blueprint_tab_view==BLUEPRINT_VIEW_MINE&&!self.fetching&&(!self.fetchedAt||now-self.fetchedAt>BLUEPRINT_TAB_REFETCH_S))[self fetchShared];
 if(!self.siteFetching&&(!self.siteFetchedAt||(blueprint_tab_view==BLUEPRINT_VIEW_SITE&&now-self.siteFetchedAt>BLUEPRINT_TAB_REFETCH_S&&self.siteList.count<=60)))
  [self fetchSite:nil];
 [self sendPictures];
 [self showTop];[self showGrid];
}
/* A share made before the game had drawn the entry's picture (the game draws a missing one about a minute after it
   starts, and its number reaches the save only when the game saves next; 2026-12-06): once the save has the picture,
   the same blueprint is sent again with it, and the site adds the picture to the share (the same id). Once per entry a
   page; nothing to press. */
-(void)sendPictures{
 if(!self.bare.count)return;
 if(!self.pictureTried)self.pictureTried=[NSMutableSet set];
 for(NSDictionary *r in blueprint_entries()){
  NSString *sha=r[@"sha256"];
  if(![sha isKindOfClass:NSString.class]||![self.bare containsObject:sha]||![r[@"picture_file"] isKindOfClass:NSString.class]
     ||[self.pictureTried containsObject:sha]||[self.busy containsObject:sha])continue;
  [self.pictureTried addObject:sha];
  fprintf(stderr,"[blueprints] picture for shared entry %ld\n",(long)[r[@"index"] integerValue]);
  __weak TOTKBlueprintsPage *weakSelf=self;
  blueprint_tab_export([r[@"index"] integerValue],^(NSDictionary *result, __unused NSString *error){
   if(![result[@"sha256"] isEqual:sha]||![result[@"picture_file"] isKindOfClass:NSString.class])return;
   NSString *cai=result[@"cai"],*picture=result[@"picture_file"];
   dispatch_async(totk_shot_worker(),^{
    NSString *thumb=blueprint_thumb(picture);
    if(!thumb)return;
    blueprint_post(cai,thumb,^(NSString *posted, NSString *why){
     TOTKBlueprintsPage *page=weakSelf;if(!page)return;
     if(!posted){fprintf(stderr,"[blueprints] picture not sent: %s\n",why.UTF8String);return;}
     NSMutableSet *bare=[page.bare mutableCopy];[bare removeObject:sha];page.bare=bare;page.siteFetchedAt=0;
     [page showGrid];
    });
   });
  });
 }
}
-(void)fetchShared{
 self.fetching=YES;__weak TOTKBlueprintsPage *weakSelf=self;
 blueprint_fetch_mine(^(NSDictionary *shared, NSSet *bare, NSString *error){
  TOTKBlueprintsPage *page=weakSelf;if(!page)return;
  page.fetching=NO;page.fetchedAt=CACurrentMediaTime();page.sharedError=error;
  if(shared){page.shared=shared;page.bare=bare;}
  for(TOTKBlueprintCell *c in page.cells)[c showState];
  [page showTop];
 });
}
/* The site's first page, or (before: an id) the next one after the list. */
-(void)fetchSite:(NSString *)before{
 self.siteFetching=YES;__weak TOTKBlueprintsPage *weakSelf=self;
 blueprint_fetch_list(before,^(NSArray *list, NSString *next, NSString *error){
  TOTKBlueprintsPage *page=weakSelf;if(!page)return;
  page.siteFetching=NO;page.siteError=error;
  if(!before)page.siteFetchedAt=CACurrentMediaTime();
  if(list){page.siteList=before?[(page.siteList?:@[]) arrayByAddingObjectsFromArray:list]:list;page.siteNext=next;}
  [page showTop];[page showGrid];
 });
}
-(CGFloat)cellWidth{return floor((self.scroll.contentSize.width-(BLUEPRINT_TAB_COLUMNS-1)*BLUEPRINT_TAB_GAP)/BLUEPRINT_TAB_COLUMNS);}
/* The grid made again only when what it shows changed. */
-(void)showGrid{
 BOOL site=blueprint_tab_view==BLUEPRINT_VIEW_SITE;
 NSArray<NSDictionary *> *rows=site?(self.siteList?:@[]):blueprint_entries();
 NSMutableArray *parts=[NSMutableArray arrayWithObject:site?@"site":@"mine"];
 for(NSDictionary *r in rows)[parts addObject:site?[NSString stringWithFormat:@"%@/%@",r[@"id"],r[@"name"]]
  :[NSString stringWithFormat:@"%@/%@/%@/%@/%@/%@",r[@"index"],r[@"order"],r[@"sha256"]?:r[@"error"]?:@"",r[@"picture_file"]?:@"",r[@"favorite"],
    r[@"picture_file"]?@"":[self siteIdOfSha:r[@"sha256"]]?:@""]];
 [parts addObject:site&&self.siteNext?self.siteNext:@""];
 NSString *signature=[parts componentsJoinedByString:@"|"];
 if(![signature isEqualToString:self.signature?:@"-"]){
  BOOL sameView=[self.signature hasPrefix:parts[0]];
  self.signature=signature;
  for(TOTKBlueprintCell *c in self.cells)[c removeFromSuperview];
  [self.moreButton removeFromSuperview];
  CGFloat w=[self cellWidth],h=[TOTKBlueprintCell heightForWidth:w];
  NSMutableArray<TOTKBlueprintCell *> *cells=[NSMutableArray array];
  for(NSDictionary *r in rows)[cells addObject:[[TOTKBlueprintCell alloc] initWithRow:r site:site width:w owner:self]];
  NSUInteger lines=(cells.count+BLUEPRINT_TAB_COLUMNS-1)/BLUEPRINT_TAB_COLUMNS;
  CGFloat more=site&&self.siteNext?self.moreButton.frame.size.height+BLUEPRINT_TAB_GAP:0;
  CGFloat used=(lines?lines*(h+BLUEPRINT_TAB_GAP)-BLUEPRINT_TAB_GAP:0)+more;
  NSPoint kept=self.scroll.contentView.bounds.origin;
  self.grid.frame=NSMakeRect(0,0,self.scroll.contentSize.width,fmax(self.scroll.contentSize.height,used));
  for(NSUInteger i=0;i<cells.count;i++){
   cells[i].frame=NSMakeRect((i%BLUEPRINT_TAB_COLUMNS)*(w+BLUEPRINT_TAB_GAP),(i/BLUEPRINT_TAB_COLUMNS)*(h+BLUEPRINT_TAB_GAP),w,h);
   [self.grid addSubview:cells[i]];}
  if(more){NSSize s=self.moreButton.frame.size;self.moreButton.frame=NSMakeRect(floor((self.grid.frame.size.width-s.width)/2),used-s.height,s.width,s.height);
   [self.grid addSubview:self.moreButton];}
  if(!sameView)kept=NSZeroPoint;   /* the other view: from its top */
  [self.scroll.contentView scrollToPoint:kept];[self.scroll reflectScrolledClipView:self.scroll.contentView];
  self.cells=cells;
  if(self.targetsChanged)self.targetsChanged();
 }
 for(TOTKBlueprintCell *c in self.cells)[c showState];
 [self showStatus];
}
-(void)say:(NSString *)text{self.flash=text;self.flashUntil=CACurrentMediaTime()+BLUEPRINT_TAB_FLASH_S;[self showTop];}
-(void)showView:(NSButton *)b{
 blueprint_tab_view=b==self.mineButton?BLUEPRINT_VIEW_MINE:BLUEPRINT_VIEW_SITE;
 [self refresh];
}
-(void)more:(NSButton *)b{(void)b;if(self.siteNext&&!self.siteFetching)[self fetchSite:self.siteNext];}

-(void)pressed:(TOTKBlueprintCell *)cell{
 NSString *key=cell.key;if(!key||[self.busy containsObject:key])return;
 if(cell.site)[self choose:cell];else [self share:cell];
}
/* 选择: the shared blueprint fetched into the blueprints folder, then the one to import. */
-(void)choose:(TOTKBlueprintCell *)cell{
 NSString *key=cell.key,*name=[cell.row[@"name"] description]?:@"?";
 [self.busy addObject:key];[cell showState];
 __weak TOTKBlueprintsPage *weakSelf=self;
 fprintf(stderr,"[blueprints] choose shared %s\n",key.UTF8String);
 blueprint_fetch_cai(key,blueprint_folder(),^(NSString *path, NSString *error){
  TOTKBlueprintsPage *page=weakSelf;if(!page)return;
  [page.busy removeObject:key];
  if(path){blueprint_file=path;blueprint_read_at=nil;blueprint_read();
   [page say:[NSString stringWithFormat:settings_text("已选择 %@ 的蓝图：选好“导入到”，点“导入”","Chose %@'s blueprint: pick where it goes, then Import"),name]];}
  else [page say:[NSString stringWithFormat:settings_text("没有取到：%@","Not fetched: %@"),error]];
  [page showGrid];
 });
}
/* 分享: the entry read from the save again, checked to be the one shown, then sent with its picture. 撤回分享: taken back. */
-(void)share:(TOTKBlueprintCell *)cell{
 NSString *sha=cell.key;if(!self.shared)return;
 [self.busy addObject:sha];[cell showState];
 __weak TOTKBlueprintsPage *weakSelf=self;
 NSString *shareId=self.shared[sha];
 if(shareId){
  fprintf(stderr,"[blueprints] take back entry %ld (%s)\n",(long)[cell.row[@"index"] integerValue],shareId.UTF8String);
  blueprint_unshare(shareId,^(BOOL ok){
   TOTKBlueprintsPage *page=weakSelf;if(!page)return;
   [page.busy removeObject:sha];
   if(ok){NSMutableDictionary *now=[page.shared mutableCopy];[now removeObjectForKey:sha];page.shared=now;page.siteFetchedAt=0;[page say:settings_text("已撤回分享","Taken back")];}
   else [page say:settings_text("没有撤回，稍后再试","Not taken back; try again later")];
   [page showGrid];
  });
  return;
 }
 NSInteger index=[cell.row[@"index"] integerValue];
 fprintf(stderr,"[blueprints] share entry %ld\n",(long)index);
 blueprint_tab_export(index,^(NSDictionary *result, NSString *error){
  TOTKBlueprintsPage *page=weakSelf;if(!page)return;
  if(!result||![result[@"sha256"] isEqual:sha]){
   [page.busy removeObject:sha];blueprint_read_at=nil;   /* the save changed since it was shown: read it again */
   [page say:result?settings_text("存档刚变过，再点一次","The save just changed; press again"):[NSString stringWithFormat:settings_text("没有分享：%@","Not shared: %@"),error]];
   [page showGrid];return;}
  NSString *cai=result[@"cai"];id picture=result[@"picture_file"];
  dispatch_async(totk_shot_worker(),^{   /* the JPEG off the main thread */
   NSString *thumb=blueprint_thumb([picture isKindOfClass:NSString.class]?picture:nil);
   blueprint_post(cai,thumb,^(NSString *posted, NSString *why){
    TOTKBlueprintsPage *again=weakSelf;if(!again)return;
    [again.busy removeObject:sha];
    if(posted){NSMutableDictionary *now=[again.shared mutableCopy]?:[NSMutableDictionary dictionary];now[sha]=posted;again.shared=now;again.siteFetchedAt=0;
     [again say:settings_text("已分享：“网站分享”和网站上都能看到","Shared: it is on the site and under Shared on the site")];}
    else [again say:[NSString stringWithFormat:settings_text("没有分享：%@","Not shared: %@"),why]];
    [again showGrid];
   });
  });
 });
}
-(void)chooseFile:(NSButton *)b{(void)b;blueprint_choose_file();[self showTop];[self showGrid];}
-(void)openFolder:(NSButton *)b{(void)b;blueprint_open_folder();}
-(void)importFile:(NSButton *)b{(void)b;NSDictionary *f=blueprint_chosen();
 if(f&&!f[@"error"])blueprint_import_live();
 else blueprint_live_log([NSString stringWithFormat:@"pressed with no file to import: %@",f[@"error"]?:@"(none chosen)"]);
 [self showTop];}

/* What a controller reaches: 选择文件, 打开文件夹, 导入到 (A: the next place), 导入, the two views, each tile's button,
   更多. */
-(NSArray<NSView *> *)targets{
 NSMutableArray<NSView *> *targets=[NSMutableArray arrayWithObjects:self.chooseButton,self.folderButton,self.place,self.importButton,self.siteButton,self.mineButton,nil];
 for(TOTKBlueprintCell *c in self.cells)if(c.button)[targets addObject:c.button];
 if(self.moreButton.superview)[targets addObject:self.moreButton];
 return targets;
}
@end

@interface TOTKSettingsPanel (BlueprintsTabTargets)
-(void)updateTargets;
@end
@interface TOTKSettingsPanel (BlueprintsTab)
-(NSView *)blueprintsPageWithFrame:(NSRect)frame;
-(void)refreshBlueprintsPage;
-(NSArray<NSView *> *)blueprintsPageTargets;
@end
@implementation TOTKSettingsPanel (BlueprintsTab)
-(NSView *)blueprintsPageWithFrame:(NSRect)frame{
 TOTKBlueprintsPage *page=[[TOTKBlueprintsPage alloc] initWithFrame:frame];
 __weak TOTKSettingsPanel *weakSelf=self;
 page.targetsChanged=^{TOTKSettingsPanel *panel=weakSelf;if(panel&&panel.page==SETTINGS_PAGE_BLUEPRINTS)[panel updateTargets];};
 return page;
}
-(void)refreshBlueprintsPage{[(TOTKBlueprintsPage *)self.pages[SETTINGS_PAGE_BLUEPRINTS] refresh];}
-(NSArray<NSView *> *)blueprintsPageTargets{return [(TOTKBlueprintsPage *)self.pages[SETTINGS_PAGE_BLUEPRINTS] targets];}
@end
