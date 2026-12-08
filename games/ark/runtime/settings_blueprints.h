/* The 蓝图 page's save reading and import (Tears of the Kingdom 1.4.3 on the Mac; user 2026-12-05: "设置里 添加 新tab 叫
   蓝图" and "设置里支持 导入cai文件，我要导入我做的 cai文件"). Included by settings_game.h (part 1); the page itself, with the
   history and its 分享 buttons, is blueprint_tab.h.
   A blueprint file (.cai: one the player made in a blueprint editor, or the game's own schematics) goes into the Autobuild
   history of the game being played, at once (user 2026-12-06: "能不能 不重启 直接生效？" then "直接生效"): 导入 reads the
   history from the game's memory (blueprint_live.h), asks the Saves tab's job where the file goes (`tab saves
   blueprint_live_plan`, tools/builder/totk_blueprint_live.py: the same rules as the save import in
   tools/builder/totk_blueprint.py), and writes it there the way the game does; the game's next save keeps it. Until
   then it is in no save (the 导入并重启 that wrote the newest save with the game closed is gone with this). The file is the newest in <data>/blueprints unless the player chose another (a file,
   or a blueprint shared on the site, fetched into that folder by blueprint_tab.h). 导入到 says where it goes (user
   2026-12-06: "用户可以选择 导入都哪里 比如第一个蓝图"): 排第一 (a free entry, else in place of the oldest that is not a
   favourite, as the newest), or in place of the entry at a given place, keeping that place; the job is told the entry's
   SHA-256 too, and nothing is written when the game has another blueprint there now. What the page shows of the save and the folder comes from the same tab's `blueprints` action, read in the
   background when the page is drawn (at most every 3 s). */
#pragma once
#include "blueprint_live.h"

static NSDictionary *blueprint_view;          /* the last `blueprints` answer's result */
static NSDate *blueprint_read_at;
static BOOL blueprint_reading;
static NSString *blueprint_file;              /* the player's choice; nil: the newest in the folder */
static NSInteger blueprint_replace=-1;        /* 导入到: the entry whose place the import takes; -1: 排第一 */
static NSString *blueprint_said;              /* the last import's outcome, or the import under way */
static BOOL blueprint_importing;
static void blueprint_live_log(NSString *text);   /* <data>/blueprint-live.log, below */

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

/* The game's history as it is in memory, written to <data>/<name> for a job (too big for its command line); nil while
   the game holds none (the title screen) or the file could not be written. */
static NSString *blueprint_live_state_file(NSString *name, NSDictionary **stateOut, NSString **whyOut) {
 NSString *data=blueprint_data_dir();
 BLHistory h;NSString *why=nil;
 const char *missing=data?bl_find(&h):"no data folder";
 NSDictionary *state=missing?nil:bl_state(&h,&why);
 if(whyOut)*whyOut=missing?@(missing):why;
 if(stateOut)*stateOut=state;
 if(!state)return nil;
 NSString *file=[data stringByAppendingPathComponent:name];
 if(![NSJSONSerialization isValidJSONObject:state]){if(whyOut)*whyOut=@"a number in the history is not finite";if(stateOut)*stateOut=nil;return nil;}
 NSData *json=[NSJSONSerialization dataWithJSONObject:state options:0 error:NULL];
 return json&&[json writeToFile:file atomically:YES]?file:nil;
}
/* The `blueprints` job (tab saves blueprints) with liveFile (the game's history, nil: none), then done on the main queue
   with its result, or nil and why. The answer replaces blueprint_view unless one asked for later has already done so: a
   read started before the player entered the game must not take away the history a later one found. */
static NSInteger blueprint_read_asked, blueprint_read_applied;
static NSString *blueprint_read_failed;   /* the last failure logged: the background read logs one only when it changes */
static void blueprint_run_read(NSString *liveFile, void (^done)(NSDictionary *result, NSString *why)) {
 NSString *py=blueprint_info(@"MNGBuildPython"),*repo=blueprint_info(@"MNGSourceRepo");
 const char *profile=getenv("TOTK_PROFILE_DIR");
 if(!py||!repo||!profile||!*profile){
  if(liveFile)[NSFileManager.defaultManager removeItemAtPath:liveFile error:NULL];
  done(nil,settings_text("这个 App 没有记录打包用的 Python 或源码目录，用 Launcher 极速更新一次再试","This app has no record of its build Python or source folder: update it once with the Launcher"));return;}
 NSInteger asked=++blueprint_read_asked;
 NSMutableDictionary *args=[@{@"profile":@(profile),@"folder":blueprint_folder()} mutableCopy];
 if(liveFile)args[@"state_file"]=liveFile;
 NSTask *task=[NSTask new];task.executableURL=[NSURL fileURLWithPath:py];task.currentDirectoryURL=[NSURL fileURLWithPath:repo isDirectory:YES];
 task.arguments=@[@"-B",@"-m",@"tools.builder_jobs",@"tab",@"saves",@"blueprints",@"--app",NSBundle.mainBundle.bundlePath,
  @"--args",blueprint_json(args)];
 NSMutableDictionary *env=[NSProcessInfo.processInfo.environment mutableCopy];env[@"MNG_LANG"]=blueprint_lang();task.environment=env;
 NSPipe *out=[NSPipe pipe],*err=[NSPipe pipe];task.standardOutput=out;task.standardError=err;
 task.terminationHandler=^(NSTask *ended){
  NSData *bytes=[out.fileHandleForReading readDataToEndOfFile],*errBytes=[err.fileHandleForReading readDataToEndOfFile];
  int status=ended.terminationStatus;
  id json=[NSJSONSerialization JSONObjectWithData:bytes?:[NSData data] options:0 error:NULL];
  NSDictionary *result=[json isKindOfClass:NSDictionary.class]&&[json[@"result"] isKindOfClass:NSDictionary.class]?json[@"result"]:nil;
  dispatch_async(dispatch_get_main_queue(),^{
   if(liveFile)[NSFileManager.defaultManager removeItemAtPath:liveFile error:NULL];
   if(result&&asked>blueprint_read_applied){blueprint_view=result;blueprint_read_applied=asked;}
   NSString *why=nil;
   if(!result){
    id e=[json isKindOfClass:NSDictionary.class]?json[@"error"]:nil;
    NSString *text=[e description];
    if(!text.length){NSString *errText=[[NSString alloc] initWithData:errBytes?:[NSData data] encoding:NSUTF8StringEncoding]?:@"";
     NSArray *lines=[[errText stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet] componentsSeparatedByString:@"\n"];
     text=[lines.lastObject length]?lines.lastObject:[NSString stringWithFormat:@"exit %d",status];}
    why=text;
    NSString *raw=[[NSString alloc] initWithData:bytes?:[NSData data] encoding:NSUTF8StringEncoding]?:@"";
    NSString *rawErr=[[NSString alloc] initWithData:errBytes?:[NSData data] encoding:NSUTF8StringEncoding]?:@"";
    if(![text isEqualToString:blueprint_read_failed]){blueprint_read_failed=text;
     blueprint_live_log([NSString stringWithFormat:@"read job ended %d without a result: %@ | stderr: %@",status,
      raw.length>300?[raw substringToIndex:300]:raw,rawErr.length>800?[rawErr substringFromIndex:rawErr.length-800]:rawErr]);}
   }else blueprint_read_failed=nil;
   done(result,why);
  });
 };
 NSError *error=nil;
 if(![task launchAndReturnError:&error]){
  if(liveFile)[NSFileManager.defaultManager removeItemAtPath:liveFile error:NULL];
  NSString *why=error.localizedDescription?:@"?";
  blueprint_live_log([@"read job could not start: " stringByAppendingString:why]);
  done(nil,why);}
}
/* The `blueprints` answer, read again in the background when older than 3 s; the page is redrawn when it comes. While
   the game holds a history it goes with it (state_file): the answer's `live` is what 导入 writes into, the history of the
   slot being played, which need not be the newest save (2026-12-06: 导入到 offered slot_01's entries while the game
   held another slot's, and 导入 refused). */
static void blueprint_read(void) {
 if(blueprint_reading||(blueprint_read_at&&-blueprint_read_at.timeIntervalSinceNow<3))return;
 if(!blueprint_info(@"MNGBuildPython")||!blueprint_info(@"MNGSourceRepo")||!blueprint_data_dir())return;
 blueprint_reading=YES;
 blueprint_run_read(blueprint_live_state_file(@"blueprint-live-view.json",NULL,NULL),^(__unused NSDictionary *result, __unused NSString *why){
  blueprint_read_at=[NSDate date];blueprint_reading=NO;settings_refresh_all();
 });
}
/* What the player is told when the game's history cannot be read from its memory (why: blueprint_live.h's reason). */
static NSString *blueprint_unread_text(NSString *why) {
 return [NSString stringWithFormat:settings_text("读不到游戏里的究极建造历史（%@）。还在标题画面时请先读档进入游戏；已在游戏里还是这样，请把游戏数据文件夹里的 blueprint-live.log 发给我们。",
  "The game's Autobuild history could not be read (%@). On the title screen, load a save first; if you are already in the game, please send us blueprint-live.log from the game's data folder."),why?:@"?"];
}
/* 选择 / 选择文件 (user 2026-12-07, a player in the game was told there was no history: "根修"): the game's history read from
   its memory now, not the page's last background answer (which may be from before the save was loaded, or still running),
   and the job's view of it; done on the main queue with nil when blueprint_view holds it (`live`), else what to tell the
   player. Every outcome is in blueprint-live.log. */
/* the game's memory and the job, as blueprint_live_now reaches them (tests/settings_panel_probe.m has neither) */
static NSString *(*blueprint_live_memory)(NSString *name, NSDictionary **stateOut, NSString **whyOut)=blueprint_live_state_file;
static void (*blueprint_read_job)(NSString *liveFile, void (^done)(NSDictionary *result, NSString *why))=blueprint_run_read;
static void blueprint_live_now(void (^done)(NSString *why)) {
 NSDictionary *state=nil;NSString *why=nil;
 NSString *file=blueprint_live_memory(@"blueprint-live-now.json",&state,&why);
 if(!state){blueprint_live_log([@"choose: the game's history: " stringByAppendingString:why?:@"?"]);done(blueprint_unread_text(why));return;}
 if(!file){blueprint_live_log(@"choose: the history could not be written for the job");done(settings_text("写不了临时文件","Could not write the state file"));return;}
 blueprint_live_log([NSString stringWithFormat:@"choose: the game's history: counter %@",state[@"counter"]]);
 blueprint_read_job(file,^(NSDictionary *result, NSString *failed){
  if(!result){done([NSString stringWithFormat:settings_text("读建造历史的任务出错：%@","Reading the history failed: %@"),failed?:@"?"]);return;}
  if([result[@"live"] isKindOfClass:NSDictionary.class]){blueprint_read_at=[NSDate date];settings_refresh_all();done(nil);return;}
  NSString *e=[result[@"live_error"] description]?:@"no live in the answer";
  blueprint_live_log([@"choose: the job could not read the game's history: " stringByAppendingString:e]);
  done(blueprint_unread_text(e));
 });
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
/* The history 导入 writes into: the game's own while it holds one (`live`), else the newest save's. */
static NSDictionary *blueprint_live_view(void) { id v=blueprint_view[@"live"];return [v isKindOfClass:NSDictionary.class]?v:nil; }
static NSArray<NSDictionary *> *blueprint_target_list(void) {
 NSDictionary *live=blueprint_live_view();id v=live?live[@"history"]:blueprint_view[@"history"];
 return [v isKindOfClass:NSArray.class]?v:@[];
}
static id blueprint_target_free(void) { NSDictionary *live=blueprint_live_view();return live?live[@"free"]:blueprint_view[@"free"]; }
/* Its used entries, newest first (导入到's choices). */
static NSArray<NSDictionary *> *blueprint_target_entries(void) {
 NSMutableArray *used=[NSMutableArray array];
 for(NSDictionary *r in blueprint_target_list())if([r[@"order"] integerValue]>=0)[used addObject:r];
 [used sortUsingComparator:^NSComparisonResult(NSDictionary *a, NSDictionary *b){return [a[@"order"] compare:b[@"order"]];}];
 return used;
}
/* The entry at index of that history (nil: none, or not in use). */
static NSDictionary *blueprint_entry(NSInteger index) {
 for(NSDictionary *r in blueprint_target_list())if([r[@"index"] integerValue]==index&&[r[@"order"] integerValue]>=0)return r;
 return nil;
}
/* 导入到: -1 again when the entry chosen is gone from the history. */
static NSInteger blueprint_place(void) {
 if(blueprint_replace>=0&&blueprint_view&&!blueprint_entry(blueprint_replace))blueprint_replace=-1;
 return blueprint_replace;
}
/* What 导入 hands the job: the file, the profile, and with 导入到 第 N 个 that entry and its SHA-256. */
static NSDictionary *blueprint_import_args(NSString *file, const char *profile) {
 NSMutableDictionary *args=[@{@"file":file,@"profile":@(profile)} mutableCopy];
 NSDictionary *row=blueprint_place()>=0?blueprint_entry(blueprint_replace):nil;
 if(row){args[@"replace"]=row[@"index"];if([row[@"sha256"] isKindOfClass:NSString.class])args[@"expect"]=row[@"sha256"];}
 return args;
}
/* Each 导入 step, in <data>/blueprint-live.log as well as stderr: the game's own output goes nowhere when the app is
   opened from the Finder or the Launcher (2026-12-06: "点导入没反应" and nothing to read). */
static void blueprint_live_log(NSString *text) {
 fprintf(stderr,"[blueprints] %s\n",text.UTF8String?:"");
 NSString *data=blueprint_data_dir();if(!data)return;
 NSString *path=[data stringByAppendingPathComponent:@"blueprint-live.log"];
 NSDateFormatter *f=[NSDateFormatter new];f.dateFormat=@"yyyy-MM-dd HH:mm:ss";
 NSData *line=[[NSString stringWithFormat:@"%@ %@\n",[f stringFromDate:[NSDate date]],text] dataUsingEncoding:NSUTF8StringEncoding];
 if(![NSFileManager.defaultManager fileExistsAtPath:path])[NSData.data writeToFile:path atomically:YES];
 NSFileHandle *h=[NSFileHandle fileHandleForWritingAtPath:path];
 if(h){[h seekToEndOfFile];[h writeData:line];[h closeFile];}
}
/* What the page says after 导入, also in the log. */
static void blueprint_live_say(NSString *said) {
 blueprint_said=said;blueprint_live_log([@"page: " stringByAppendingString:said?:@"(nothing)"]);settings_refresh_all();
}
/* 导入: the history from the game's memory to the job, its answer into the game (blueprint_live.h). */
/* finished (may be nil): called once on the main queue with whether it went in and what the page says (the 选择 dialog
   shows it, user 2026-12-06: "点击导入 显示 导入成功 请在游戏里玩吧"); not called when an import is already under way. */
static void blueprint_import_live_then(void (^finished)(BOOL ok, NSString *said)) {
 void (^end)(BOOL, NSString *)=^(BOOL ok, NSString *said){blueprint_live_say(said);if(finished)finished(ok,said);};
 NSString *py=blueprint_info(@"MNGBuildPython"),*repo=blueprint_info(@"MNGSourceRepo"),*data=blueprint_data_dir();
 NSDictionary *file=blueprint_chosen();
 blueprint_live_log([NSString stringWithFormat:@"pressed: file %@, importing %d, place %ld",file[@"path"]?:@"(none)",blueprint_importing,(long)blueprint_replace]);
 if(blueprint_importing)return;
 if(!py||!repo||!data){end(NO,settings_text("这个 App 没有记录打包用的 Python 或源码目录，用 Launcher 极速更新一次再试","This app has no record of its build Python or source folder: update it once with the Launcher"));return;}
 if(!file){end(NO,settings_text("没有可导入的蓝图文件：放进蓝图文件夹，或点“选择文件”","No blueprint to import: put one in the folder, or choose a file"));return;}
 NSDictionary *state=nil;NSString *why=nil;
 NSString *stateFile=blueprint_live_state_file(@"blueprint-live-state.json",&state,&why);
 if(!state){
  blueprint_live_log([@"the game's history: " stringByAppendingString:why?:@"?"]);
  end(NO,blueprint_unread_text(why));return;}
 blueprint_live_log([NSString stringWithFormat:@"the game's history: counter %@",state[@"counter"]]);
 if(!stateFile){end(NO,settings_text("写不了临时文件","Could not write the state file"));return;}
 NSMutableDictionary *args=[blueprint_import_args(file[@"path"],getenv("TOTK_PROFILE_DIR")) mutableCopy];args[@"state_file"]=stateFile;
 NSTask *task=[NSTask new];task.executableURL=[NSURL fileURLWithPath:py];task.currentDirectoryURL=[NSURL fileURLWithPath:repo isDirectory:YES];
 task.arguments=@[@"-B",@"-m",@"tools.builder_jobs",@"tab",@"saves",@"blueprint_live_plan",@"--app",NSBundle.mainBundle.bundlePath,@"--args",blueprint_json(args)];
 NSMutableDictionary *env=[NSProcessInfo.processInfo.environment mutableCopy];env[@"MNG_LANG"]=blueprint_lang();task.environment=env;
 NSPipe *out=[NSPipe pipe],*err=[NSPipe pipe];task.standardOutput=out;task.standardError=err;
 blueprint_importing=YES;blueprint_live_say(settings_text("正在导入…","Importing…"));
 blueprint_live_log([@"job: " stringByAppendingString:blueprint_json(args)]);
 task.terminationHandler=^(NSTask *done){
  NSData *bytes=[out.fileHandleForReading readDataToEndOfFile],*errBytes=[err.fileHandleForReading readDataToEndOfFile];
  id answer=[NSJSONSerialization JSONObjectWithData:bytes?:[NSData data] options:0 error:NULL];
  int status=done.terminationStatus;
  dispatch_async(dispatch_get_main_queue(),^{
   [NSFileManager.defaultManager removeItemAtPath:stateFile error:NULL];
   NSString *said=[[NSString alloc] initWithData:bytes?:[NSData data] encoding:NSUTF8StringEncoding]?:@"";
   blueprint_live_log([NSString stringWithFormat:@"job ended %d, answered: %@",status,said.length>400?[[said substringToIndex:400] stringByAppendingString:@"…"]:said]);
   if(errBytes.length){NSString *e=[[NSString alloc] initWithData:errBytes encoding:NSUTF8StringEncoding]?:@"";
    blueprint_live_log([@"job stderr: " stringByAppendingString:e.length>800?[e substringFromIndex:e.length-800]:e]);}
   NSDictionary *plan=[answer isKindOfClass:NSDictionary.class]&&[answer[@"result"] isKindOfClass:NSDictionary.class]?answer[@"result"]:nil;
   if(!plan){
    id e=[answer isKindOfClass:NSDictionary.class]?answer[@"error"]:nil;
    blueprint_importing=NO;
    end(NO,[NSString stringWithFormat:settings_text("没有导入：%@","Not imported: %@"),[e description]?:@"?"]);
   }else{
    NSString *failed=bl_write(state,plan);
    if(!failed)blueprint_replace=-1;
    blueprint_importing=NO;
    end(!failed,failed?[NSString stringWithFormat:settings_text("没有导入：%@","Not imported: %@"),failed]:plan[@"message"]);
   }
   blueprint_read_at=nil;blueprint_read();settings_refresh_all();
  });
 };
 NSError *error=nil;
 if(![task launchAndReturnError:&error]){blueprint_importing=NO;end(NO,[NSString stringWithFormat:settings_text("没能导入（%@）","Could not import (%@)"),error.localizedDescription]);}
}
