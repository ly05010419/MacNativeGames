/* The settings panel's 换模型 page (Tears of the Kingdom 1.4.3, Mac; user 2026-12-08: "设置添加 新tab 可以添加 原神 模型，
   点击 立刻生效"). Its tab is hidden (SETTINGS_SHOW_MMD, user 2026-12-09: "隐藏 设置 里的 原神 tab， 提交 push"): the
   conversion it runs is a tool on the maintainer's Mac, not in the repository, and so are the models (their own terms
   forbid passing them on).

   A model is a folder holding a .pmx (添加模型文件夹…; the list in <data>/mmd-models.txt, one folder per line). 使用 runs
   the conversion tool named on the first line of <data>/mmd-tool.txt (a path on this Mac) with Blender's Python (numpy; about 10 s), which puts the model over the head, upper
   and lower armour worn in the save the game loads next (each piece's model and carrier read from its own files),
   writes its manifest, and hands it to the Launcher's mod tool as the
   one mod "mmd-swap" (the old one removed first, so the library holds one), then restarts the game as the 角色替换 page
   does (CHARACTER_TAB_RESTART: the game closes normally, the mods are applied, the app opens again in the newest save).
   A running game cannot take it in place: it keeps a worn armour's model cached and reads it again neither when the
   armour is put back on nor across a fast travel (TOTK_FS_LOG, 2026-12-08: Armor_215 opened once at the load, 474.7 s). */
#pragma once
#include "exit_reason.h"   /* mng_close_because */

#define MMD_TAB_PYTHON "/Applications/Blender.app/Contents/Resources/5.2/python/bin/python3.13"
#define MMD_TAB_MOD "mmd-swap"   /* the mod's id in the Launcher's library: its folder's name (an ASCII one; 换模型 became "mod") */
/* $1 Blender's Python, $2 the tool, $3 the model, $4 the mod folder, $5 the Launcher's Python, $6 the app, $7 the version,
   $8 a scratch file for the mod tool's answers, $9 the profile (the worn pieces are read from the save the game loads
   next: 2026-12-09, user: "改 用当前穿着的三件"). Lines go to the page; the last one says how it ended. */
#define MMD_TAB_PREPARE \
 "set -e; \"$1\" -I \"$2\" \"$3\" \"$4\" --profile \"$9\"; " \
 "echo 写清单…; \"$5\" -B games/totk/scripts/make_mod_manifest.py \"$4\" --app \"$6\" --version \"$7\" | tail -1; " \
 "\"$5\" -B -m tools.builder_jobs tab mods remove --app \"$6\" --args '{\"mod\": \"" MMD_TAB_MOD "\"}' >/dev/null 2>&1 || true; " \
 "echo 交给模组工具…; \"$5\" -B -m tools.builder_jobs tab mods add --app \"$6\" --args \"{\\\"path\\\": \\\"$4\\\"}\" >\"$8\" 2>&1 || true; " \
 "\"$5\" -I -c 'import json,sys; d=json.load(open(sys.argv[1])); sys.exit(0 if d.get(\"ok\") and any(m[\"id\"]==\"" MMD_TAB_MOD "\" and m[\"valid\"] for m in d[\"result\"][\"mods\"]) else 1)' \"$8\" " \
 "|| { echo \"错误：模组工具没收下（$8）\"; exit 1; }; " \
 "\"$5\" -B -m tools.builder_jobs tab mods enable --app \"$6\" --args '{\"mod\": \"" MMD_TAB_MOD "\", \"on\": true}' >\"$8\" 2>&1 || true; " \
 "\"$5\" -I -c 'import json,sys; sys.exit(0 if json.load(open(sys.argv[1])).get(\"ok\") else 1)' \"$8\" || { echo \"错误：没能打开模组（$8）\"; exit 1; }; " \
 "echo 就绪"
#define MMD_TAB_REMOVE \
 "\"$5\" -B -m tools.builder_jobs tab mods remove --app \"$6\" --args '{\"mod\": \"" MMD_TAB_MOD "\"}' >\"$8\" 2>&1; echo 就绪"

@interface TOTKModelSwapPage:NSView
@property(strong) NSArray<NSString *> *models;     /* folders, as in mmd-models.txt */
@property(strong) NSMutableArray<NSButton *> *buttons;
@property(strong) NSTextField *status;
@property(copy) void (^targetsChanged)(void);
@property(copy) NSString *message;
@property(strong) NSMutableArray<NSString *> *facts;   /* the run's 存档 / 头 / 上衣 / 裤子 lines, kept above the last line */
@property BOOL busy;
-(void)refresh;
-(NSArray<NSView *> *)targets;
@end

@implementation TOTKModelSwapPage
static NSString *mmd_tab_file(NSString *name){NSString *d=character_tab_data_dir();return d?[d stringByAppendingPathComponent:name]:nil;}
/* The list: mmd-models.txt (empty until a folder is added). */
static NSArray<NSString *> *mmd_tab_models(void) {
 NSString *text=[NSString stringWithContentsOfFile:mmd_tab_file(@"mmd-models.txt") encoding:NSUTF8StringEncoding error:NULL];
 NSMutableArray<NSString *> *out=[NSMutableArray array];
 if(!text)return out;
 for(NSString *l in [text componentsSeparatedByString:@"\n"])if(l.length&&![out containsObject:l])[out addObject:l];
 return out;
}
/* The conversion tool: the first line of mmd-tool.txt; nil when that file or the tool is missing. */
static NSString *mmd_tab_tool(void) {
 NSString *text=[NSString stringWithContentsOfFile:mmd_tab_file(@"mmd-tool.txt") encoding:NSUTF8StringEncoding error:NULL];
 NSString *tool=[[text componentsSeparatedByString:@"\n"].firstObject stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
 return tool.length&&[NSFileManager.defaultManager isReadableFileAtPath:tool]?tool:nil;
}
static void mmd_tab_save(NSArray<NSString *> *models){
 NSString *f=mmd_tab_file(@"mmd-models.txt");if(!f)return;
 [[[models componentsJoinedByString:@"\n"] stringByAppendingString:@"\n"] writeToFile:f atomically:YES encoding:NSUTF8StringEncoding error:NULL];
}
/* A row's name: the model's PMX file (钟离.pmx -> 钟离), else the folder's. */
static NSString *mmd_tab_name(NSString *folder){
 NSDirectoryEnumerator *e=[NSFileManager.defaultManager enumeratorAtPath:folder];NSString *best=nil;unsigned long long size=0;
 for(NSString *rel in e){
  if(e.level>3){[e skipDescendants];continue;}
  if(![rel.pathExtension.lowercaseString isEqualToString:@"pmx"])continue;
  unsigned long long s=[e.fileAttributes fileSize];if(s>=size){size=s;best=rel;}
 }
 return best?best.lastPathComponent.stringByDeletingPathExtension:folder.lastPathComponent;
}
static NSString *mmd_tab_in_use(void){
 NSString *t=[NSString stringWithContentsOfFile:mmd_tab_file(@"mmd-in-use.txt") encoding:NSUTF8StringEncoding error:NULL];
 return [t stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
}

-(instancetype)initWithFrame:(NSRect)frame{
 if(!(self=[super initWithFrame:frame]))return nil;
 self.buttons=[NSMutableArray array];self.message=@"";return self;
}
-(BOOL)isFlipped{return YES;}
-(void)say:(NSString *)text{self.message=text?:@"";self.status.stringValue=self.message;}
-(void)refresh{
 for(NSView *v in [self.subviews copy])[v removeFromSuperview];
 [self.buttons removeAllObjects];
 self.models=mmd_tab_models();
 const CGFloat W=self.bounds.size.width;CGFloat y=12;
 NSTextField *about=[NSTextField wrappingLabelWithString:settings_text(
  "把 MMD 模型（.pmx）换到林克身上：装到最新存档里穿着的头、上衣、裤子上（没穿的部位没有模型，少数盔甲装不了会保持原样）。"
  "点“使用”前先存档：约 10 秒转换，然后游戏正常关闭，应用后自动重新打开并读最新存档。只在这台 Mac 上。",
  "Put an MMD model (.pmx) on Link, over the head, upper and lower worn in your newest save (a bare part gets none; a few pieces cannot and stay as they are). "
  "Save first, then Use: about 10 s, the game closes normally and opens again with it, in that save. This Mac only.")];
 about.font=[NSFont systemFontOfSize:11];about.textColor=[NSColor colorWithCalibratedWhite:0.85 alpha:1];
 about.frame=NSMakeRect(14,y,W-28,34);[self addSubview:about];y+=42;
 NSButton *add=character_tab_button(settings_text("添加模型文件夹…","Add a model folder…"),self,@selector(addModel:));
 add.frame=NSMakeRect(14,y,add.frame.size.width,add.frame.size.height);[self addSubview:add];[self.buttons addObject:add];
 NSString *inUse=mmd_tab_in_use();
 NSButton *orig=character_tab_button(settings_text("换回原版","Back to the original"),self,@selector(original:));
 orig.frame=NSMakeRect(NSMaxX(add.frame)+10,y,orig.frame.size.width,orig.frame.size.height);orig.enabled=inUse.length>0&&!self.busy;
 [self addSubview:orig];[self.buttons addObject:orig];add.enabled=!self.busy;y+=add.frame.size.height+12;
 for(NSUInteger i=0;i<self.models.count&&i<9;i++){
  NSString *folder=self.models[i],*name=mmd_tab_name(folder);BOOL using=[inUse isEqualToString:folder];
  NSTextField *n=character_tab_label(using?[name stringByAppendingString:settings_text("  ✓ 使用中","  ✓ in use")]:name,13,1);
  if(using)n.textColor=NSColor.systemGreenColor;
  n.frame=NSMakeRect(14,y,W-200,18);[self addSubview:n];
  NSTextField *p=character_tab_label(folder,10,0.6);p.frame=NSMakeRect(14,y+18,W-200,14);[self addSubview:p];
  NSButton *use=character_tab_button(settings_text("使用","Use"),self,@selector(useModel:));use.tag=(NSInteger)i;use.enabled=!self.busy;
  NSButton *rm=character_tab_button(settings_text("移除","Remove"),self,@selector(removeModel:));rm.tag=(NSInteger)i;rm.enabled=!self.busy&&!using;
  rm.frame=NSMakeRect(W-14-rm.frame.size.width,y+4,rm.frame.size.width,rm.frame.size.height);
  use.frame=NSMakeRect(NSMinX(rm.frame)-8-use.frame.size.width,y+4,use.frame.size.width,use.frame.size.height);
  [self addSubview:use];[self addSubview:rm];[self.buttons addObject:use];[self.buttons addObject:rm];
  y+=40;
 }
 NSTextField *st=[NSTextField wrappingLabelWithString:self.message?:@""];st.font=[NSFont systemFontOfSize:11];
 st.textColor=[NSColor colorWithCalibratedWhite:0.9 alpha:1];st.frame=NSMakeRect(14,y+6,W-28,96);[self addSubview:st];self.status=st;
 if(self.targetsChanged)self.targetsChanged();
}
-(NSArray<NSView *> *)targets{NSMutableArray *t=[NSMutableArray array];for(NSButton *b in self.buttons)if(b.enabled)[t addObject:b];return t;}

-(void)addModel:(id)sender{(void)sender;
 NSOpenPanel *open=[NSOpenPanel openPanel];open.canChooseDirectories=YES;open.canChooseFiles=NO;open.allowsMultipleSelection=NO;
 open.message=settings_text("选择放着 .pmx 的模型文件夹","Choose the folder holding the model's .pmx");
 if([open runModal]!=NSModalResponseOK||!open.URL)return;
 NSString *folder=open.URL.path;
 BOOL any=NO;NSDirectoryEnumerator *e=[NSFileManager.defaultManager enumeratorAtPath:folder];
 for(NSString *rel in e){if(e.level>3){[e skipDescendants];continue;}if([rel.pathExtension.lowercaseString isEqualToString:@"pmx"]){any=YES;break;}}
 if(!any){[self say:settings_text("这个文件夹里没有 .pmx（往下 3 层）","No .pmx in that folder (3 levels down)")];return;}
 NSMutableArray *m=[self.models mutableCopy];if(![m containsObject:folder])[m addObject:folder];mmd_tab_save(m);
 self.message=[NSString stringWithFormat:settings_text("已添加：%@","Added: %@"),mmd_tab_name(folder)];[self refresh];
}
-(void)removeModel:(NSButton *)sender{
 if(sender.tag<0||(NSUInteger)sender.tag>=self.models.count)return;
 NSMutableArray *m=[self.models mutableCopy];[m removeObjectAtIndex:(NSUInteger)sender.tag];mmd_tab_save(m);
 self.message=settings_text("已从列表移除（模型文件没动）","Removed from the list (its files are untouched)");[self refresh];
}
-(void)useModel:(NSButton *)sender{
 if(sender.tag<0||(NSUInteger)sender.tag>=self.models.count)return;
 [self run:MMD_TAB_PREPARE model:self.models[(NSUInteger)sender.tag]];
}
-(void)original:(id)sender{(void)sender;[self run:MMD_TAB_REMOVE model:nil];}

/* The script in the background, its lines shown as they come; when it ends with 就绪 the game restarts with the mods. */
-(void)run:(const char *)script model:(NSString *)folder{
 NSString *py=character_tab_info(@"MNGBuildPython"),*repo=character_tab_info(@"MNGSourceRepo"),*data=character_tab_data_dir();
 if(!py||!repo||!data){[self say:settings_text("这个 App 没记录 Launcher 的工具（MNGBuildPython / MNGSourceRepo）","This app has no record of the Launcher's tools")];return;}
 if(folder&&![NSFileManager.defaultManager isExecutableFileAtPath:@MMD_TAB_PYTHON]){[self say:settings_text("找不到 Blender 的 Python：" MMD_TAB_PYTHON,"Blender's Python is missing: " MMD_TAB_PYTHON)];return;}
 NSString *tool=mmd_tab_tool();
 if(folder&&!tool){[self say:settings_text("找不到转换工具：mmd-tool.txt 第一行写它的路径","The conversion tool is missing: put its path on the first line of mmd-tool.txt")];return;}
 NSString *out=[data stringByAppendingPathComponent:@"mmd-build/" MMD_TAB_MOD],*answers=[data stringByAppendingPathComponent:@"mmd-build/answer.json"];
 [NSFileManager.defaultManager createDirectoryAtPath:out.stringByDeletingLastPathComponent withIntermediateDirectories:YES attributes:nil error:NULL];
 NSTask *task=[NSTask new];task.executableURL=[NSURL fileURLWithPath:@"/bin/sh"];task.currentDirectoryURL=[NSURL fileURLWithPath:repo isDirectory:YES];
 task.arguments=@[@"-c",@(script),@"mmd-swap",@MMD_TAB_PYTHON,tool?:@"",folder?:@"",out,py,NSBundle.mainBundle.bundlePath,@TOTK_GAME_DIR,answers,
  @(getenv("TOTK_PROFILE_DIR")?:"")];
 self.facts=[NSMutableArray array];
 NSPipe *pipe=[NSPipe pipe];task.standardOutput=task.standardError=pipe;
 __weak TOTKModelSwapPage *weakSelf=self;__block NSString *last=@"";NSMutableString *buffer=[NSMutableString string];
 pipe.fileHandleForReading.readabilityHandler=^(NSFileHandle *h){
  NSData *d=h.availableData;if(!d.length)return;
  NSString *s=[[NSString alloc] initWithData:d encoding:NSUTF8StringEncoding]?:@"";
  dispatch_async(dispatch_get_main_queue(),^{
   [buffer appendString:s];NSArray *lines=[buffer componentsSeparatedByString:@"\n"];
   for(NSUInteger i=0;i+1<lines.count;i++)if([lines[i] length]){last=lines[i];
    for(NSString *k in @[@"存档：",@"头：",@"上衣：",@"裤子："])if([last hasPrefix:k])[weakSelf.facts addObject:last];}
   [buffer setString:lines.lastObject];
   fprintf(stderr,"[mmd-swap] %s",s.UTF8String);
   [weakSelf say:[weakSelf.facts arrayByAddingObject:last].count>1?[[weakSelf.facts arrayByAddingObject:last] componentsJoinedByString:@"\n"]:last];});
 };
 task.terminationHandler=^(NSTask *t){
  pipe.fileHandleForReading.readabilityHandler=nil;
  int status=t.terminationStatus;
  dispatch_async(dispatch_get_main_queue(),^{
   TOTKModelSwapPage *p=weakSelf;if(!p)return;
   if(buffer.length)last=[buffer copy];
   if(status||![last isEqualToString:@"就绪"]){p.busy=NO;p.message=[[p.facts arrayByAddingObject:[NSString stringWithFormat:settings_text("没有成功：%@","Did not work: %@"),last]] componentsJoinedByString:@"\n"];[p refresh];return;}
   NSString *mark=mmd_tab_file(@"mmd-in-use.txt");
   if(folder)[[folder stringByAppendingString:@"\n"] writeToFile:mark atomically:YES encoding:NSUTF8StringEncoding error:NULL];
   else [NSFileManager.defaultManager removeItemAtPath:mark error:NULL];
   [p restart];});
 };
 NSError *error=nil;
 if(![task launchAndReturnError:&error]){[self say:error.localizedDescription];return;}
 self.busy=YES;self.message=folder?[NSString stringWithFormat:settings_text("正在转换 %@…","Converting %@…"),mmd_tab_name(folder)]:settings_text("正在移除…","Removing…");
 [self refresh];
}
/* The 角色替换 page's restart (CHARACTER_TAB_RESTART): its own apply log. */
-(void)restart{
 NSString *py=character_tab_info(@"MNGBuildPython"),*repo=character_tab_info(@"MNGSourceRepo"),*data=character_tab_data_dir();
 NSTask *task=[NSTask new];task.executableURL=[NSURL fileURLWithPath:@"/bin/sh"];task.currentDirectoryURL=[NSURL fileURLWithPath:repo isDirectory:YES];
 task.arguments=@[@"-c",@CHARACTER_TAB_RESTART,@"mng-apply-mods",[NSString stringWithFormat:@"%d",getpid()],py,NSBundle.mainBundle.bundlePath,
  [data stringByAppendingPathComponent:@"mmd-build/apply.log"],[data stringByAppendingPathComponent:@"autoload-once"],@"/usr/bin/open",@(getenv("TOTK_PROFILE_DIR"))];
 task.standardOutput=task.standardError=[NSFileHandle fileHandleWithNullDevice];
 NSError *error=nil;
 if(![task launchAndReturnError:&error]){self.busy=NO;[self say:[NSString stringWithFormat:settings_text("没能重启（%@）","Could not restart (%@)"),error.localizedDescription]];return;}
 [self say:settings_text("正在关闭游戏，应用后自动重新打开并读取最新存档…","Closing the game; it opens again with the model, in your newest save…")];
 fprintf(stderr,"[mmd-swap] restarting the game with the mods\n");
 settings_show(0);mng_close_because("the settings page's restart (a model swap)");runtime_front_request_close();
}
@end

@interface TOTKSettingsPanel (ModelSwapTab)
-(NSView *)modelSwapPageWithFrame:(NSRect)frame;
-(void)refreshModelSwapPage;
-(NSArray<NSView *> *)modelSwapPageTargets;
@end
@implementation TOTKSettingsPanel (ModelSwapTab)
-(NSView *)modelSwapPageWithFrame:(NSRect)frame{
 TOTKModelSwapPage *page=[[TOTKModelSwapPage alloc] initWithFrame:frame];
 __weak TOTKSettingsPanel *weakSelf=self;
 page.targetsChanged=^{TOTKSettingsPanel *panel=weakSelf;if(panel&&panel.page==SETTINGS_PAGE_MMD)[panel updateTargets];};
 return page;
}
-(void)refreshModelSwapPage{TOTKModelSwapPage *p=(TOTKModelSwapPage *)self.pages[SETTINGS_PAGE_MMD];if(!p.busy)[p refresh];}
-(NSArray<NSView *> *)modelSwapPageTargets{return [(TOTKModelSwapPage *)self.pages[SETTINGS_PAGE_MMD] targets];}
@end
