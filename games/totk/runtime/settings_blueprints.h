/* The 蓝图 page's save reading and import (Tears of the Kingdom 1.4.3 on the Mac; user 2026-12-05: "设置里 添加 新tab 叫
   蓝图" and "设置里支持 导入cai文件，我要导入我做的 cai文件"). Included by settings_game.h (part 1); the page itself, with the
   history and its 分享 buttons, is blueprint_tab.h.
   A blueprint file (.cai: one the player made in a blueprint editor, or the game's own schematics) goes into the Autobuild
   history of the newest save. The save is the game's own data in memory while it runs, so 导入并重启 closes the game,
   puts the file into the newest slot (the Saves tab's job: `tab saves blueprint_import`, tools/builder_jobs/
   saves_blueprints.py, tools/builder/totk_blueprint.py), then opens the game again in that save, as the 画面清晰度 page's
   应用并重启 does (settings_clarity.h). The file is the newest in <data>/blueprints unless the player chose another (a file,
   or a blueprint shared on the site, fetched into that folder by blueprint_tab.h). 导入到 says where it goes (user
   2026-12-06: "用户可以选择 导入都哪里 比如第一个蓝图"): 排第一 (a free entry, else in place of the oldest that is not a
   favourite, as the newest), or in place of the entry at a given place, keeping that place; the job is told the entry's
   SHA-256 too, and refuses when the game saved another blueprint there since. What the page shows of the save and the folder comes from the same tab's `blueprints` action, read in the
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
static NSInteger blueprint_replace=-1;        /* 导入到: the entry whose place the import takes; -1: 排第一 */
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
static NSString *blueprint_parts(NSDictionary *row) {
 id n=row[@"parts"];if(![n isKindOfClass:NSNumber.class])return settings_text("空","empty");
 return [NSString stringWithFormat:settings_text("%@ 个零件","%@ parts"),n];
}
/* The history entry at index (nil: none, or not in use). */
static NSDictionary *blueprint_entry(NSInteger index) {
 for(NSDictionary *r in blueprint_list(@"history"))if([r[@"index"] integerValue]==index&&[r[@"order"] integerValue]>=0)return r;
 return nil;
}
/* 导入到: -1 again when the entry chosen is gone from the history. */
static NSInteger blueprint_place(void) {
 if(blueprint_replace>=0&&blueprint_view&&!blueprint_entry(blueprint_replace))blueprint_replace=-1;
 return blueprint_replace;
}
/* What 导入并重启 hands the job: the file, the profile, and with 导入到 第 N 个 that entry and its SHA-256. */
static NSDictionary *blueprint_import_args(NSString *file, const char *profile) {
 NSMutableDictionary *args=[@{@"file":file,@"profile":@(profile)} mutableCopy];
 NSDictionary *row=blueprint_place()>=0?blueprint_entry(blueprint_replace):nil;
 if(row){args[@"replace"]=row[@"index"];if([row[@"sha256"] isKindOfClass:NSString.class])args[@"expect"]=row[@"sha256"];}
 return args;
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
  return [NSString stringWithFormat:settings_text("上次导入了 %@（%@）：究极建造历史的第 %@ 个","Last import: %@ (%@), entry %@ of the Autobuild history"),result[@"file"]?:@"?",result[@"slot"]?:@"?",result[@"place"]?:@1];
 id why=[json isKindOfClass:NSDictionary.class]?json[@"error"]:nil;
 if(!why){NSString *text=[[NSString alloc] initWithData:bytes encoding:NSUTF8StringEncoding];why=text.length>200?[text substringFromIndex:text.length-200]:text;}
 return [NSString stringWithFormat:settings_text("上次没有导入成功：%@","The last import did not work: %@"),[why description]?:@"?"];
}
static void blueprint_restart(void) {
 NSString *py=blueprint_info(@"MNGBuildPython"),*repo=blueprint_info(@"MNGSourceRepo"),*app=NSBundle.mainBundle.bundlePath,*data=blueprint_data_dir();
 NSDictionary *file=blueprint_chosen();
 if(!py||!repo||!data){blueprint_said=settings_text("这个 App 没有记录打包用的 Python 或源码目录，用 Launcher 极速更新一次再试","This app has no record of its build Python or source folder: update it once with the Launcher");settings_refresh_all();return;}
 if(!file){blueprint_said=settings_text("没有可导入的蓝图文件：放进蓝图文件夹，或点“选择文件”","No blueprint to import: put one in the folder, or choose a file");settings_refresh_all();return;}
 NSDictionary *args=blueprint_import_args(file[@"path"],getenv("TOTK_PROFILE_DIR"));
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
