/* The settings panel's 金手指 page (Mac; included by settings_panel.h when the game sets SETTINGS_HAS_CHEATS; user
   2026-12-04: "设置页面 添加一个新tab 叫 金手指"). The game's cheat engine (Tears of the Kingdom: games/totk/runtime/
   cheats.c) reads an Atmosphère cheat file of this build, <data>/cheats/<build id>.txt; this page lists its cheats, one
   switch each, in force at once and kept for the next start, and says why one cannot be used (it would change code the
   app rewrote, an instruction the interpreter does not know, two cheats writing one place). A section without code is a
   heading. The app's own cheats for the build come first (runtime/cheats_mng.h: Tears of the Kingdom 1.4.3, Breath of the Wild 1.9.0, under the
   heading "MacNativeGames 自带"). Its buttons: 下载 fetches the build's file from SETTINGS_CHEATS_SOURCE (a printf format
   taking the build id; the player's Mac fetches it, the app does not carry it), 重新读取 reads the file again after the player changed it, 打开文件夹
   shows the folder in Finder. A controller moves over the buttons and the switches; A presses or flips. */
#pragma once

/* The game's engine (cheats.c): state bits as there. */
enum { CHEAT_TAB_ON = 1, CHEAT_TAB_REFUSED = 2, CHEAT_TAB_CODE = 4, CHEAT_TAB_TITLE = 8, CHEAT_TAB_MASTER = 16 };
int runtime_cheats_ready(void);
int runtime_cheats_code_ok(void);
int runtime_cheats_count(void);
const char *runtime_cheats_name(int i);
const char *runtime_cheats_name_zh(int i);   /* NULL: none (games/totk/runtime/cheat_names_zh.h) */
int runtime_cheats_state(int i);
void runtime_cheats_problem(int i, char *out, size_t n);
int runtime_cheats_set(int i, int on);
int runtime_cheats_reload(void);
int runtime_cheats_path(char *out, size_t n, const char *suffix);
int runtime_cheats_dir(char *out, size_t n);
const char *runtime_cheats_build_id(void);

enum { CHEAT_TAB_ROW_H = 30, CHEAT_TAB_GAP = 4, CHEAT_TAB_HEAD_H = 22 };

@interface TOTKCheatsPage:NSView
@property(strong) NSTextField *state, *note;
@property(strong) NSButton *download, *reload, *folder;
@property(strong) NSScrollView *scroll;
@property(strong) NSMutableArray<NSSwitch *> *switches;          /* by cheat index; NSNull-free: only cheats with code */
@property(strong) NSMutableArray<NSNumber *> *switchCheat;        /* the cheat each switch is */
@property(strong) NSMutableArray<NSTextField *> *problems;        /* beside each switch */
@property(copy) void (^targetsChanged)(void);
@property int shown;                                              /* the count the list was made for (-1: none yet) */
@property BOOL fetching;
@property(copy) NSString *flash;                                  /* what the last button did, for a while */
@property double flashUntil;
-(void)refresh;
@end

@implementation TOTKCheatsPage
/* The panel shows Chinese (settings_text picks the Chinese text). */
static BOOL cheat_tab_chinese(void) { return [settings_text("中", "en") isEqualToString:@"中"]; }
static NSTextField *cheat_tab_label(NSString *text, CGFloat size, CGFloat white) {
 NSTextField *l=[NSTextField labelWithString:text];l.font=[NSFont systemFontOfSize:size];
 l.textColor=[NSColor colorWithCalibratedWhite:white alpha:1];l.lineBreakMode=NSLineBreakByTruncatingTail;return l;
}
static NSButton *cheat_tab_button(NSString *title, id target, SEL action) {
 NSButton *b=[NSButton buttonWithTitle:title target:target action:action];b.controlSize=NSControlSizeSmall;b.font=[NSFont systemFontOfSize:11];
 b.refusesFirstResponder=YES;[b sizeToFit];return b;
}

-(instancetype)initWithFrame:(NSRect)frame{
 if(!(self=[super initWithFrame:frame]))return nil;
 CGFloat W=frame.size.width,H=frame.size.height,top=H-10;
 self.shown=-1;self.switches=[NSMutableArray array];self.switchCheat=[NSMutableArray array];self.problems=[NSMutableArray array];
 /* the buttons on the right of the first line, the state on its left */
 NSButton *folder=cheat_tab_button(settings_text("打开文件夹","Open folder"),self,@selector(openFolder:));
 NSButton *reload=cheat_tab_button(settings_text("重新读取","Read again"),self,@selector(readAgain:));
 NSButton *download=nil;
#if defined(SETTINGS_CHEATS_SOURCE)
 download=cheat_tab_button(settings_text("下载金手指","Download cheats"),self,@selector(fetch:));
#endif
 CGFloat x=W-14;
 NSMutableArray<NSButton *> *buttons=[NSMutableArray arrayWithObjects:folder,reload,nil];if(download)[buttons addObject:download];
 for(NSButton *b in buttons){x-=b.frame.size.width;b.frame=NSMakeRect(x,top-b.frame.size.height,b.frame.size.width,b.frame.size.height);x-=6;[self addSubview:b];}
 self.folder=folder;self.reload=reload;self.download=download;
 NSTextField *state=cheat_tab_label(@"",13,0.95);state.font=[NSFont systemFontOfSize:13 weight:NSFontWeightSemibold];
 state.frame=NSMakeRect(18,top-20,x-18-8,18);[self addSubview:state];self.state=state;
 NSTextField *note=cheat_tab_label(settings_text("金手指直接改游戏内存：第一次打开前会把存档备份到 profile-before-cheats；改游戏代码的关掉就恢复原样，改数值的（血量、材料）关掉后数值留着。",
  "Cheats change the game's memory: the profile is copied to profile-before-cheats before the first one; one that changes code is put back when switched off, one that sets a value (hearts, materials) leaves the value."),10.5,0.62);
 note.lineBreakMode=NSLineBreakByWordWrapping;note.maximumNumberOfLines=2;note.frame=NSMakeRect(18,top-24-30,W-36,30);[self addSubview:note];self.note=note;
 NSScrollView *scroll=[[TOTKPageScroll alloc] initWithFrame:NSMakeRect(0,0,W,NSMinY(note.frame)-6)];
 scroll.hasVerticalScroller=YES;scroll.autohidesScrollers=YES;scroll.scrollerStyle=NSScrollerStyleOverlay;scroll.drawsBackground=NO;scroll.borderType=NSNoBorder;
 [self addSubview:scroll];self.scroll=scroll;
 [self refresh];
 return self;
}

/* The list again: one heading per section without code, one row per cheat (the master code, always run, is not listed). */
-(void)rebuild{
 int n=runtime_cheats_count();self.shown=n;
 [self.switches removeAllObjects];[self.switchCheat removeAllObjects];[self.problems removeAllObjects];
 CGFloat W=self.scroll.contentSize.width,docH=0;
 NSMutableArray<NSArray *> *items=[NSMutableArray array];   /* @[kind, index]: 0 heading, 1 cheat */
 NSString *open=nil;   /* the group a heading opened */
 for(int i=0;i<n;i++){int st=runtime_cheats_state(i);
  if(st&CHEAT_TAB_MASTER)continue;   /* always run, nothing to switch */
  if(st&CHEAT_TAB_TITLE){   /* a heading; the same name again closes its group (1.4.3's file: [Link] ... [Link]) */
   NSString *name=@(runtime_cheats_name(i))?:@"";
   if([name isEqualToString:open])open=nil;else if(name.length){open=name;[items addObject:@[@0,@(i)]];}
   continue;}
  [items addObject:@[@1,@(i)]];}
 for(NSArray *it in items)docH+=([it[0] intValue]?CHEAT_TAB_ROW_H:CHEAT_TAB_HEAD_H)+CHEAT_TAB_GAP;
 NSView *doc=[[NSView alloc] initWithFrame:NSMakeRect(0,0,W,fmax(docH,self.scroll.contentSize.height))];
 CGFloat y=doc.frame.size.height;
 for(NSArray *it in items){
  int i=[it[1] intValue];NSString *name=@(runtime_cheats_name(i))?:@"?";
  name=[name stringByTrimmingCharactersInSet:[NSCharacterSet characterSetWithCharactersInString:@"-=*~ "]];
  const char *zhName=runtime_cheats_name_zh(i);
  NSString *shown=cheat_tab_chinese()&&zhName?@(zhName):nil;   /* the Chinese name; the file's own beside it, grey */
  if(![it[0] intValue]){y-=CHEAT_TAB_HEAD_H+CHEAT_TAB_GAP;
   NSTextField *h=cheat_tab_label(shown?:name,11,0.6);h.toolTip=name;h.font=[NSFont systemFontOfSize:11 weight:NSFontWeightSemibold];h.frame=NSMakeRect(20,y+2,W-40,16);[doc addSubview:h];continue;}
  y-=CHEAT_TAB_ROW_H+CHEAT_TAB_GAP;
  TOTKRowBand *band=[[TOTKRowBand alloc] initWithFrame:NSMakeRect(14,y,W-28,CHEAT_TAB_ROW_H)];[doc addSubview:band];
  NSSwitch *s=[NSSwitch new];s.controlSize=NSControlSizeSmall;[s sizeToFit];CGFloat rw=band.frame.size.width;
  s.frame=NSMakeRect(rw-10-s.frame.size.width,(CHEAT_TAB_ROW_H-s.frame.size.height)/2,s.frame.size.width,s.frame.size.height);
  s.target=self;s.action=@selector(flipped:);s.tag=i;s.refusesFirstResponder=YES;[band addSubview:s];
  NSTextField *label=cheat_tab_label(name,12.5,0.92);
  if(shown){NSMutableAttributedString *t=[[NSMutableAttributedString alloc] initWithString:shown attributes:@{NSFontAttributeName:[NSFont systemFontOfSize:12.5],NSForegroundColorAttributeName:[NSColor colorWithWhite:0.92 alpha:1]}];
   [t appendAttributedString:[[NSAttributedString alloc] initWithString:[@"  " stringByAppendingString:name] attributes:@{NSFontAttributeName:[NSFont systemFontOfSize:10.5],NSForegroundColorAttributeName:[NSColor colorWithWhite:0.55 alpha:1]}]];
   label.attributedStringValue=t;label.lineBreakMode=NSLineBreakByTruncatingTail;}label.frame=NSMakeRect(12,floor((CHEAT_TAB_ROW_H-17)/2),rw*0.55,17);label.toolTip=name;[band addSubview:label];
  NSTextField *why=cheat_tab_label(@"",10.5,0.92);why.alignment=NSTextAlignmentRight;why.textColor=NSColor.systemOrangeColor;
  why.frame=NSMakeRect(NSMaxX(label.frame)+6,floor((CHEAT_TAB_ROW_H-15)/2),NSMinX(s.frame)-NSMaxX(label.frame)-14,15);[band addSubview:why];
  [self.switches addObject:s];[self.switchCheat addObject:@(i)];[self.problems addObject:why];
 }
 self.scroll.documentView=doc;[doc scrollPoint:NSMakePoint(0,doc.frame.size.height)];
 if(self.targetsChanged)self.targetsChanged();
}

/* Twice a second with the panel's tick: the switches, the reasons, the state line. */
-(void)refresh{
 int ready=runtime_cheats_ready(),n=runtime_cheats_count();
 if(n!=self.shown)[self rebuild];
 int on=0,usable=0;
 for(NSUInteger k=0;k<self.switches.count;k++){
  int i=self.switchCheat[k].intValue,st=runtime_cheats_state(i);char why[192];runtime_cheats_problem(i,why,sizeof why);
  NSSwitch *s=self.switches[k];s.state=st&CHEAT_TAB_ON?NSControlStateValueOn:NSControlStateValueOff;s.enabled=!(st&CHEAT_TAB_REFUSED);
  NSString *text=@(why)?:@"";self.problems[k].stringValue=text;self.problems[k].toolTip=text.length?text:nil;
  on+=(st&CHEAT_TAB_ON)!=0;usable+=!(st&CHEAT_TAB_REFUSED);
 }
 const char *bid=runtime_cheats_build_id();
 NSString *line=!ready?settings_text("这次运行没有金手指（不是从 App 启动的）","No cheats in this run (not started from the app)")
  :!n?[NSString stringWithFormat:settings_text("还没有这个版本（%s）的金手指：点“下载金手指”，或把文件放进文件夹","No cheats for this build (%s) yet: Download, or put a file in the folder"),bid]
  :[NSString stringWithFormat:settings_text("%s · %lu 条，能用 %d 条，开着 %d 条","%s · %lu cheats, %d usable, %d on"),bid,(unsigned long)self.switches.count,usable,on];
 if(ready&&n&&!runtime_cheats_code_ok())line=[line stringByAppendingString:settings_text("（这个 App 不能改游戏代码：更新一次 App）"," (this app cannot change code: update it once)")];
 if(self.flash&&CACurrentMediaTime()<self.flashUntil)line=self.flash;
 self.state.stringValue=line;self.state.toolTip=line;
 self.download.enabled=ready&&!self.fetching&&bid[0];self.reload.enabled=ready;self.folder.enabled=ready;
}
-(void)say:(NSString *)text{self.flash=text;self.flashUntil=CACurrentMediaTime()+6;[self refresh];}

-(void)flipped:(NSSwitch *)s{
 runtime_cheats_set((int)s.tag,s.state==NSControlStateValueOn);
 [self refresh];
}
-(void)readAgain:(id)sender{(void)sender;
 int r=runtime_cheats_reload();self.shown=-1;
 [self say:r>0?settings_text("已重新读取","Read again"):r==0?settings_text("文件夹里没有这个版本的文件","No file for this build in the folder")
  :settings_text("这个文件不是金手指文件（看游戏日志里的 [cheats]）","That file is not a cheat file (see [cheats] in the game's log)")];
}
-(void)openFolder:(id)sender{(void)sender;
 char dir[1100];if(!runtime_cheats_dir(dir,sizeof dir))return;
 mkdir(dir,0755);[NSWorkspace.sharedWorkspace openURL:[NSURL fileURLWithPath:@(dir) isDirectory:YES]];
}
/* The build's file from SETTINGS_CHEATS_SOURCE; a file the player had is kept as <build id>.txt.before-download. */
-(void)fetch:(id)sender{(void)sender;
#if defined(SETTINGS_CHEATS_SOURCE)
 char path[1100],dir[1100];
 if(self.fetching||!runtime_cheats_path(path,sizeof path,".txt")||!runtime_cheats_dir(dir,sizeof dir))return;
 NSURL *url=[NSURL URLWithString:[NSString stringWithFormat:@SETTINGS_CHEATS_SOURCE,runtime_cheats_build_id()]];
 if(!url)return;
 self.fetching=YES;[self say:settings_text("正在下载…","Downloading…")];
 NSString *target=@(path),*folder=@(dir);__weak TOTKCheatsPage *weakSelf=self;
 NSURLRequest *request=[NSURLRequest requestWithURL:url cachePolicy:NSURLRequestReloadIgnoringLocalCacheData timeoutInterval:20];
 [[NSURLSession.sharedSession dataTaskWithRequest:request completionHandler:^(NSData *data,NSURLResponse *response,NSError *error){
  NSInteger code=[response isKindOfClass:NSHTTPURLResponse.class]?((NSHTTPURLResponse *)response).statusCode:0;
  dispatch_async(dispatch_get_main_queue(),^{
   TOTKCheatsPage *page=weakSelf;if(!page)return;page.fetching=NO;
   if(error||code!=200||!data.length||data.length>(1u<<20)){
    [page say:code==404?settings_text("网上没有这个版本的金手指","There are no cheats for this build online")
     :[NSString stringWithFormat:settings_text("下载失败（%@）","Download failed (%@)"),error?error.localizedDescription:[NSString stringWithFormat:@"HTTP %ld",(long)code]]];return;}
   NSFileManager *fm=NSFileManager.defaultManager;[fm createDirectoryAtPath:folder withIntermediateDirectories:YES attributes:nil error:NULL];
   NSString *kept=[target stringByAppendingString:@".before-download"];
   NSData *old=[NSData dataWithContentsOfFile:target];
   if(old&&![old isEqualToData:data]){[fm removeItemAtPath:kept error:NULL];[fm moveItemAtPath:target toPath:kept error:NULL];}
   if(![data writeToFile:target atomically:YES]){[page say:settings_text("没能写进文件夹","Could not write into the folder")];return;}
   int r=runtime_cheats_reload();page.shown=-1;
   if(r<0&&old){[old writeToFile:target atomically:YES];[fm removeItemAtPath:kept error:NULL];runtime_cheats_reload();}   /* not a cheat file: the old one back */
   [page say:r>0?[NSString stringWithFormat:settings_text("已下载：%d 条","Downloaded: %d"),runtime_cheats_count()]:settings_text("下载到的不是金手指文件","What came was not a cheat file")];
  });
 }] resume];
#endif
}
-(NSArray<NSView *> *)targets{
 NSMutableArray<NSView *> *t=[NSMutableArray array];
 if(self.download.enabled)[t addObject:self.download];
 for(NSButton *b in @[self.reload,self.folder])if(b.enabled)[t addObject:b];
 for(NSSwitch *s in self.switches)if(s.enabled)[t addObject:s];
 return t;
}
@end

@interface TOTKSettingsPanel (CheatsTab)
-(NSView *)cheatsPageWithFrame:(NSRect)frame;
-(void)refreshCheatsPage;
-(NSArray<NSView *> *)cheatsPageTargets;
@end
@implementation TOTKSettingsPanel (CheatsTab)
-(NSView *)cheatsPageWithFrame:(NSRect)frame{
 TOTKCheatsPage *page=[[TOTKCheatsPage alloc] initWithFrame:frame];
 __weak TOTKSettingsPanel *weakSelf=self;
 page.targetsChanged=^{TOTKSettingsPanel *panel=weakSelf;if(panel&&panel.page==SETTINGS_PAGE_CHEATS)[panel updateTargets];};
 return page;
}
-(void)refreshCheatsPage{[(TOTKCheatsPage *)self.pages[SETTINGS_PAGE_CHEATS] refresh];}
-(NSArray<NSView *> *)cheatsPageTargets{return [(TOTKCheatsPage *)self.pages[SETTINGS_PAGE_CHEATS] targets];}
@end
