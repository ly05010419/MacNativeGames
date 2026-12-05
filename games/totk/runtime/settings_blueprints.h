/* The 蓝图 page (Tears of the Kingdom 1.4.3 on the Mac; user 2026-12-05: "设置里 添加 新tab 叫 蓝图" and "设置里支持 导入
   cai文件，我要导入我做的 cai文件"). Included by settings_game.h (part 1) before its rows; the rows go on
   SETTINGS_PAGE_BLUEPRINTS.
   A blueprint file (.cai: one the player made in a blueprint editor, or the game's own schematics) goes into the Autobuild
   history of the newest save. The save is the game's own data in memory while it runs, so 导入并重启 closes the game,
   puts the file into the newest slot (the Saves tab's job: `tab saves blueprint_import`, tools/builder_jobs/
   saves_blueprints.py, tools/builder/totk_blueprint.py), then opens the game again in that save, as the 画面清晰度 page's
   应用并重启 does (settings_clarity.h). The file is the newest in <data>/blueprints unless the player chose another; when
   the history holds 30 entries, the one replaced is shown and can be changed (by default the oldest that is not a
   favourite). What the page shows of the save and the folder comes from the same tab's `blueprints` action, read in the
   background when the page is drawn (at most every 3 s); how the last import went, from <data>/blueprint-import.log. */
#pragma once
static void settings_show(int open);          /* settings_panel.h */
void runtime_front_request_close(void);       /* frontend.m */

/* After the game (pid $1) is gone: the job ($2 Python, in the repository the task starts in) with its arguments ($8, JSON),
   its answer to $4; on success the autoload marker $5; then the app $3 opened ($6) with its profile ($7). */
#define BLUEPRINT_RESTART \
 "while kill -0 \"$1\" 2>/dev/null; do sleep 1; done; " \
 "\"$2\" -B -m tools.builder_jobs tab saves blueprint_import --app \"$3\" --args \"$8\" >\"$4\" 2>&1; " \
 "\"$2\" -I -c 'import json,sys; sys.exit(0 if json.load(open(sys.argv[1])).get(\"result\",{}).get(\"ok\") else 1)' \"$4\" 2>/dev/null && : >\"$5\"; " \
 "\"$6\" --env TOTK_PROFILE_DIR=\"$7\" \"$3\""

static NSDictionary *blueprint_view;          /* the last `blueprints` answer's result */
static NSDate *blueprint_read_at;
static BOOL blueprint_reading;
static NSString *blueprint_file;              /* the player's choice; nil: the newest in the folder */
static NSInteger blueprint_replace=-1;        /* the entry to replace when the history is full; -1: the default */
static NSString *blueprint_said;              /* the last import's outcome, or the restart under way */

static NSString *blueprint_data_dir(void) {   /* <data>: the profile's folder (app/launcher.m sets TOTK_PROFILE_DIR) */
 const char *p=getenv("TOTK_PROFILE_DIR");
 return p&&*p?[@(p) stringByDeletingLastPathComponent]:nil;
}
static NSString *blueprint_folder(void) { NSString *d=blueprint_data_dir();return d?[d stringByAppendingPathComponent:@"blueprints"]:nil; }
static NSString *blueprint_info(NSString *key) {
 id v=NSBundle.mainBundle.infoDictionary[key];return [v isKindOfClass:NSString.class]&&[v length]?v:nil;
}
static NSString *blueprint_json(NSDictionary *object) {
 return [[NSString alloc] initWithData:[NSJSONSerialization dataWithJSONObject:object options:NSJSONWritingSortedKeys error:NULL] encoding:NSUTF8StringEncoding];
}
static NSString *blueprint_lang(void) { return [settings_text("zh","en") isEqualToString:@"zh"]?@"zh":@"en"; }

/* The `blueprints` answer, read again in the background when older than 3 s; the page is redrawn when it comes. */
static void blueprint_read(void) {
 if(blueprint_reading||(blueprint_read_at&&-blueprint_read_at.timeIntervalSinceNow<3))return;
 NSString *py=blueprint_info(@"MNGBuildPython"),*repo=blueprint_info(@"MNGSourceRepo");
 const char *profile=getenv("TOTK_PROFILE_DIR");
 if(!py||!repo||!profile||!*profile)return;
 blueprint_reading=YES;
 NSTask *task=[NSTask new];task.executableURL=[NSURL fileURLWithPath:py];task.currentDirectoryURL=[NSURL fileURLWithPath:repo isDirectory:YES];
 task.arguments=@[@"-B",@"-m",@"tools.builder_jobs",@"tab",@"saves",@"blueprints",@"--app",NSBundle.mainBundle.bundlePath,
  @"--args",blueprint_json(@{@"profile":@(profile),@"folder":blueprint_folder()})];
 NSMutableDictionary *env=[NSProcessInfo.processInfo.environment mutableCopy];env[@"MNG_LANG"]=blueprint_lang();task.environment=env;
 NSPipe *out=[NSPipe pipe];task.standardOutput=out;task.standardError=[NSFileHandle fileHandleWithNullDevice];
 task.terminationHandler=^(__unused NSTask *done){
  NSData *bytes=[out.fileHandleForReading readDataToEndOfFile];
  id json=[NSJSONSerialization JSONObjectWithData:bytes?:[NSData data] options:0 error:NULL];
  NSDictionary *result=[json isKindOfClass:NSDictionary.class]&&[json[@"result"] isKindOfClass:NSDictionary.class]?json[@"result"]:nil;
  dispatch_async(dispatch_get_main_queue(),^{
   if(result)blueprint_view=result;
   else fprintf(stderr,"[blueprints] the blueprints job answered: %.300s\n",[[NSString alloc] initWithData:bytes?:[NSData data] encoding:NSUTF8StringEncoding].UTF8String?:"");
   blueprint_read_at=[NSDate date];blueprint_reading=NO;settings_refresh_all();
  });
 };
 NSError *error=nil;
 if(![task launchAndReturnError:&error]){blueprint_reading=NO;blueprint_read_at=[NSDate date];fprintf(stderr,"[blueprints] could not run the job: %s\n",error.localizedDescription.UTF8String);}
}
static NSArray<NSDictionary *> *blueprint_list(NSString *key) {
 id v=blueprint_view[key];return [v isKindOfClass:NSArray.class]?v:@[];
}
/* The file to import: the player's choice, else the newest good one in the folder. */
static NSDictionary *blueprint_chosen(void) {
 if(blueprint_file){
  for(NSDictionary *f in blueprint_list(@"files"))if([f[@"path"] isEqual:blueprint_file])return f;
  return @{@"path":blueprint_file,@"name":blueprint_file.lastPathComponent};
 }
 for(NSDictionary *f in blueprint_list(@"files"))if(!f[@"error"])return f;
 return nil;
}
static BOOL blueprint_full(void) { return blueprint_view&&blueprint_list(@"history").count&&[blueprint_view[@"free"] isKindOfClass:NSNull.class]; }
static NSInteger blueprint_target(void) {
 if(blueprint_replace>=0)return blueprint_replace;
 id d=blueprint_view[@"default_replace"];return [d isKindOfClass:NSNumber.class]?[d integerValue]:-1;
}
static NSString *blueprint_parts(NSDictionary *row) {
 id n=row[@"parts"];if(![n isKindOfClass:NSNumber.class])return settings_text("空","empty");
 return [NSString stringWithFormat:settings_text("%@ 个零件","%@ parts"),n];
}
static NSString *blueprint_entry_text(NSInteger index) {
 NSArray *history=blueprint_list(@"history");
 if(index<0||index>=(NSInteger)history.count)return @"?";
 NSDictionary *row=history[(NSUInteger)index];
 return [NSString stringWithFormat:settings_text("第 %ld 条（%@，从新到旧第 %@ 个%@）","entry %ld (%@, %@ from the newest%@)"),(long)index,blueprint_parts(row),
  @([row[@"order"] integerValue]+1),[row[@"favorite"] boolValue]?settings_text("，收藏的",", a favourite"):@""];
}
/* The next entry to replace, oldest first (favourites last). */
static void blueprint_next_target(void) {
 NSArray<NSDictionary *> *history=blueprint_list(@"history");if(!history.count)return;
 NSArray *byAge=[history sortedArrayUsingComparator:^NSComparisonResult(NSDictionary *a, NSDictionary *b){
  BOOL fa=[a[@"favorite"] boolValue],fb=[b[@"favorite"] boolValue];
  if(fa!=fb)return fa?NSOrderedDescending:NSOrderedAscending;
  return [b[@"order"] compare:a[@"order"]];
 }];
 NSInteger now=blueprint_target(),at=0;
 for(NSUInteger i=0;i<byAge.count;i++)if([byAge[i][@"index"] integerValue]==now)at=(NSInteger)i;
 blueprint_replace=[byAge[(NSUInteger)((at+1)%(NSInteger)byAge.count)][@"index"] integerValue];
}
/* How the last 导入并重启 went (its answer, read once: renamed to blueprint-import-shown.log). */
static NSString *blueprint_last_import(void) {
 NSString *data=blueprint_data_dir();if(!data)return nil;
 NSString *log=[data stringByAppendingPathComponent:@"blueprint-import.log"];
 NSData *bytes=[NSData dataWithContentsOfFile:log];if(!bytes)return nil;
 NSString *shown=[data stringByAppendingPathComponent:@"blueprint-import-shown.log"];
 [NSFileManager.defaultManager removeItemAtPath:shown error:NULL];[NSFileManager.defaultManager moveItemAtPath:log toPath:shown error:NULL];
 id json=[NSJSONSerialization JSONObjectWithData:bytes options:0 error:NULL];
 NSDictionary *result=[json isKindOfClass:NSDictionary.class]&&[json[@"result"] isKindOfClass:NSDictionary.class]?json[@"result"]:nil;
 if([result[@"ok"] boolValue])
  return [NSString stringWithFormat:settings_text("上次导入了 %@（%@）：在究极建造的历史里排第一","Last import: %@ (%@), first in the Autobuild history"),result[@"file"]?:@"?",result[@"slot"]?:@"?"];
 id why=[json isKindOfClass:NSDictionary.class]?json[@"error"]:nil;
 if(!why){NSString *text=[[NSString alloc] initWithData:bytes encoding:NSUTF8StringEncoding];why=text.length>200?[text substringFromIndex:text.length-200]:text;}
 return [NSString stringWithFormat:settings_text("上次没有导入成功：%@","The last import did not work: %@"),[why description]?:@"?"];
}
static void blueprint_restart(void) {
 NSString *py=blueprint_info(@"MNGBuildPython"),*repo=blueprint_info(@"MNGSourceRepo"),*app=NSBundle.mainBundle.bundlePath,*data=blueprint_data_dir();
 NSDictionary *file=blueprint_chosen();
 if(!py||!repo||!data){blueprint_said=settings_text("这个 App 没有记录打包用的 Python 或源码目录，用 Launcher 极速更新一次再试","This app has no record of its build Python or source folder: update it once with the Launcher");settings_refresh_all();return;}
 if(!file){blueprint_said=settings_text("没有可导入的蓝图文件：放进蓝图文件夹，或点“选择文件”","No blueprint to import: put one in the folder, or choose a file");settings_refresh_all();return;}
 NSMutableDictionary *args=[@{@"file":file[@"path"],@"profile":@(getenv("TOTK_PROFILE_DIR"))} mutableCopy];
 if(blueprint_full()&&blueprint_target()>=0)args[@"replace"]=@(blueprint_target());
 NSTask *task=[NSTask new];task.executableURL=[NSURL fileURLWithPath:@"/bin/sh"];task.currentDirectoryURL=[NSURL fileURLWithPath:repo isDirectory:YES];
 task.arguments=@[@"-c",@BLUEPRINT_RESTART,@"mng-blueprint",[NSString stringWithFormat:@"%d",getpid()],py,app,
  [data stringByAppendingPathComponent:@"blueprint-import.log"],[data stringByAppendingPathComponent:@"autoload-once"],@"/usr/bin/open",
  @(getenv("TOTK_PROFILE_DIR")),blueprint_json(args)];
 NSMutableDictionary *env=[NSProcessInfo.processInfo.environment mutableCopy];env[@"MNG_LANG"]=blueprint_lang();task.environment=env;
 task.standardOutput=task.standardError=[NSFileHandle fileHandleWithNullDevice];
 NSError *error=nil;
 if(![task launchAndReturnError:&error]){blueprint_said=[NSString stringWithFormat:settings_text("没能重启（%@）","Could not restart (%@)"),error.localizedDescription];settings_refresh_all();return;}
 fprintf(stderr,"[blueprints] restart to import %s\n",blueprint_json(args).UTF8String);
 blueprint_said=settings_text("正在关闭游戏，导入蓝图后自动重新打开并读取最新存档…","Closing the game; it opens again in your newest save with the blueprint…");
 settings_show(0);runtime_front_request_close();
}
static void blueprint_choose_file(void) {
 NSOpenPanel *panel=[NSOpenPanel openPanel];
 panel.canChooseFiles=YES;panel.canChooseDirectories=NO;panel.allowsMultipleSelection=NO;
 panel.allowedFileTypes=@[@"cai"];
 panel.message=settings_text("选择要导入的蓝图（.cai）","Choose the blueprint to import (.cai)");
 panel.prompt=settings_text("选择","Choose");
 NSString *folder=blueprint_folder();
 if(folder){[NSFileManager.defaultManager createDirectoryAtPath:folder withIntermediateDirectories:YES attributes:nil error:NULL];[panel setDirectoryURL:[NSURL fileURLWithPath:folder isDirectory:YES]];}
 if([panel runModal]!=NSModalResponseOK||!panel.URL)return;
 blueprint_file=panel.URL.path;blueprint_read_at=nil;blueprint_read();settings_refresh_all();
}
static void blueprint_open_folder(void) {
 NSString *folder=blueprint_folder();if(!folder)return;
 [NSFileManager.defaultManager createDirectoryAtPath:folder withIntermediateDirectories:YES attributes:nil error:NULL];
 [NSWorkspace.sharedWorkspace openURL:[NSURL fileURLWithPath:folder isDirectory:YES]];
}
static void settings_blueprints_rows(NSMutableArray<TOTKSettingRow *> *rows) {
 if(!blueprint_said)blueprint_said=blueprint_last_import();
 TOTKSettingRow *state=[TOTKSettingRow new];state.title=@"";state.fullWidthText=YES;
 state.text=^NSString *{
  blueprint_read();
  NSString *save;
  if(!blueprint_view)save=settings_text("正在读存档…","Reading the save…");
  else if([blueprint_view[@"save_error"] isKindOfClass:NSString.class])save=blueprint_view[@"save_error"];
  else{
   NSUInteger used=0;for(NSDictionary *r in blueprint_list(@"history"))used+=[r[@"order"] integerValue]>=0;
   save=[NSString stringWithFormat:settings_text("最新存档 %@ · 究极建造历史 %lu / 30 条","Newest save %@ · Autobuild history %lu / 30"),blueprint_view[@"slot"],(unsigned long)used];
  }
  NSString *how=settings_text("导入的蓝图排在究极建造历史第一条。要重启游戏（自动回到最新存档），没存的进度会丢：先在游戏里存档",
                              "An imported blueprint comes first in the Autobuild history. The game restarts into your newest save: save in the game first, or what is not saved is lost");
  return blueprint_said?[NSString stringWithFormat:@"%@ · %@",save,blueprint_said]:[NSString stringWithFormat:@"%@。%@",save,how];};
 [rows addObject:state];
 TOTKSettingRow *file=[TOTKSettingRow new];file.title=settings_text("蓝图文件","Blueprint file");
 file.text=^NSString *{
  NSDictionary *f=blueprint_chosen();
  if(!f)return blueprint_view?settings_text("文件夹里还没有 .cai 文件","No .cai file in the folder yet"):@"…";
  if(f[@"error"])return [NSString stringWithFormat:@"%@：%@",f[@"name"],f[@"error"]];
  return [NSString stringWithFormat:@"%@（%@%@）",f[@"name"],blueprint_parts(f),f[@"size_m"]?[NSString stringWithFormat:@"，%@ m",f[@"size_m"]]:@""];};
 file.buttonTitle=settings_text("选择文件","Choose a file");file.buttonAction=^{blueprint_choose_file();};
 [rows addObject:file];
 TOTKSettingRow *replace=[TOTKSettingRow new];replace.title=settings_text("历史满了时替换","When the history is full, replace");
 replace.text=^NSString *{
  if(!blueprint_full())return settings_text("历史还有空位：不替换任何一条","The history has room: nothing is replaced");
  return blueprint_entry_text(blueprint_target());};
 replace.buttonTitle=settings_text("换一条","Another");replace.buttonAction=^{blueprint_next_target();settings_refresh_all();};
 replace.enabled=^BOOL{return blueprint_full();};
 [rows addObject:replace];
 TOTKSettingRow *folder=[TOTKSettingRow new];folder.title=settings_text("蓝图文件夹","Blueprint folder");
 folder.text=^NSString *{return blueprint_folder()?:@"?";};
 folder.buttonTitle=settings_text("打开","Open");folder.buttonAction=^{blueprint_open_folder();};
 [rows addObject:folder];
 TOTKSettingRow *apply=[TOTKSettingRow new];apply.title=settings_text("导入","Import");
 apply.text=^NSString *{NSDictionary *f=blueprint_chosen();
  return f&&!f[@"error"]?[NSString stringWithFormat:settings_text("导入 %@","Import %@"),f[@"name"]]:settings_text("先选一个蓝图文件","Choose a blueprint file first");};
 apply.buttonTitle=settings_text("导入并重启","Import and restart");apply.buttonAction=^{NSDictionary *f=blueprint_chosen();if(f&&!f[@"error"])blueprint_restart();};
 apply.enabled=^BOOL{NSDictionary *f=blueprint_chosen();return f&&!f[@"error"]&&blueprint_view&&!blueprint_view[@"save_error"];};
 [rows addObject:apply];
}
