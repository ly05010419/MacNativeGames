/* A community mod installed from a settings page with one press (user 2026-12-07: OoT Character Select, "我说 在游戏里 一键
   安装", "边玩边装，只重启 2–3 分钟"; one engine for any such mod). Included by settings_game.h; Mac only.
   一键安装 starts the mod's job (tools/builder_jobs/<job>.py --phase prepare: download, the mod into the Mods page's
   library with its code switched on, main rewritten and checked in the work folder) while the game plays on: nothing the
   running game reads changes. Its progress is <data>/<status file> ({"phase","step","detail","error","time"}), read on
   each refresh of the page. When it says "prepared", 重启生效 starts --phase finish --after-pid <this game> in a shell,
   closes the game as Quit does (it waits for a save in progress), and the shell opens the game again when finish is done
   (only the App's code files replaced: update_runtime.py --code-only; then the mods applied), or when it failed (the page
   then says why). The job runs as the 画面清晰度 page's does (settings_clarity.h): the Python and the checkout the App
   records (MNGBuildPython, MNGSourceRepo), in the repository folder. One ModInstall per mod (character_install.h) gives its
   job, files and words. */
#pragma once
#include "exit_reason.h"   /* mng_close_because */
static void settings_show(int open);          /* settings_panel.h */
void runtime_front_request_close(void);       /* frontend.m */

/* $1 Python, $2 the App, $3 the status file, $4 the log, $5 the job, $6 this game's pid, $7 open, $8 the profile folder:
   finish once the game is gone, then the game opened again whatever finish said (the page shows a failure) */
#define MODINST_FINISH \
 "\"$1\" -B \"$5\" \"$2\" --phase finish --after-pid \"$6\" --status \"$3\" >>\"$4\" 2>&1; " \
 "while kill -0 \"$6\" 2>/dev/null; do sleep 1; done; \"$7\" --env TOTK_PROFILE_DIR=\"$8\" \"$2\""
#define MODINST_PREPARE \
 "exec \"$1\" -B \"$5\" \"$2\" --phase prepare --status \"$3\" >\"$4\" 2>&1"

enum { MODINST_CHARSEL, MODINST_KINDS };
typedef struct {
 int index;                       /* MODINST_*: its job and its failure to start, below */
 const char *job, *status, *log;  /* the job (in the checkout), its status and log files (in <data>) */
 const char *tag;                 /* the log lines' tag */
} ModInstall;
static NSTask *modinst_tasks[MODINST_KINDS];       /* this game's prepare, while it runs */
static NSString *modinst_said[MODINST_KINDS];      /* a failure to start the job */

static NSString *modinst_data_dir(void) {   /* <data>: the profile's folder (app/launcher.m sets TOTK_PROFILE_DIR) */
 const char *p=getenv("TOTK_PROFILE_DIR");
 return p&&*p?[@(p) stringByDeletingLastPathComponent]:nil;
}
static NSString *modinst_file(const char *name){NSString *d=modinst_data_dir();return d?[d stringByAppendingPathComponent:@(name)]:nil;}
static NSString *modinst_info(NSString *key) {
 id v=NSBundle.mainBundle.infoDictionary[key];return [v isKindOfClass:NSString.class]&&[v length]?v:nil;
}
static NSDictionary *modinst_status(const ModInstall *k) {
 NSString *path=modinst_file(k->status);
 NSData *data=path?[NSData dataWithContentsOfFile:path]:nil;
 id json=data?[NSJSONSerialization JSONObjectWithData:data options:0 error:NULL]:nil;
 return [json isKindOfClass:NSDictionary.class]?json:nil;
}
static NSString *modinst_string(NSDictionary *s, NSString *key){id v=s[key];return [v isKindOfClass:NSString.class]?v:@"";}
/* The state the page acts on: idle (nothing, or a failure to retry), running, prepared. A prepare that stopped writing for
   two minutes without this game's job running (the game closed while it ran, the job killed) is a failure to retry. */
enum { MODINST_IDLE, MODINST_RUNNING, MODINST_PREPARED };
static int modinst_state(const ModInstall *k, NSDictionary *s) {
 if(modinst_tasks[k->index].running)return MODINST_RUNNING;
 NSString *phase=modinst_string(s,@"phase");
 if([phase isEqualToString:@"prepared"])return MODINST_PREPARED;
 if([phase isEqualToString:@"prepare"]){
  id t=s[@"time"];const double age=[t isKindOfClass:NSNumber.class]?NSDate.date.timeIntervalSince1970-[t doubleValue]:1e9;
  if(age<120)return MODINST_RUNNING;
 }
 return MODINST_IDLE;
}
/* The page's line while the mod's code is not in the game: running and prepared are the mod's words; a failure, an
   interrupted install or restart, or an install this start does not see, here; nil: none of those (the mod's idle line) */
static NSString *modinst_line(const ModInstall *k, NSString *running, NSString *prepared) {
 NSDictionary *s=modinst_status(k);
 if(modinst_said[k->index])return modinst_said[k->index];
 switch(modinst_state(k,s)){
  case MODINST_RUNNING:return running;
  case MODINST_PREPARED:return prepared;
 }
 NSString *phase=modinst_string(s,@"phase"),*error=modinst_string(s,@"error");
 if([phase isEqualToString:@"failed"])return [NSString stringWithFormat:settings_text("没装成：%@","Not installed: %@"),error.length?error:@"?"];
 if([phase isEqualToString:@"prepare"])return settings_text("上次安装中断了：再点一次","The last install stopped: press it again");
 if([phase isEqualToString:@"finish"])return settings_text("上次重启时没有做完：再点一次","The last restart did not finish: press it again");
 if([phase isEqualToString:@"done"])return settings_text("装好了，但这次启动没有认到它：再点一次","Installed, but this start does not see it: press it again");
 return nil;
}
/* The code step's progress bar (user 2026-12-08: "大约 2 分钟 要有进度条"): the job's percent (character_select.py
   CodeProgress, from the step names update_runtime.py prints), ten blocks and the number; nil while the status has none */
static NSString *modinst_bar(NSDictionary *s) {
 id p=s[@"progress"];if(![p isKindOfClass:NSNumber.class])return nil;
 const int v=MAX(0,MIN(100,[p intValue]));NSMutableString *bar=[NSMutableString string];
 for(int i=0;i<10;i++)[bar appendString:i<v/10?@"▓":@"░"];
 [bar appendFormat:@" %d%%",v];return bar;
}
/* The install row's short value beside its button: the step under way (step: the mod's words for its steps) */
static NSString *modinst_short(const ModInstall *k, NSString *(^step)(int n)) {
 NSDictionary *s=modinst_status(k);
 switch(modinst_state(k,s)){
  case MODINST_RUNNING:{
   id n=s[@"step"];NSString *detail=modinst_string(s,@"detail"),*what=step([n isKindOfClass:NSNumber.class]?[n intValue]:0),*bar=modinst_bar(s);
   if(bar)return [NSString stringWithFormat:@"%@ %@",what,bar];
   return detail.length?[NSString stringWithFormat:@"%@ %@",what,detail]:what;}
  case MODINST_PREPARED:return settings_text("准备好了","Ready");
 }
 return modinst_said[k->index]||[modinst_string(s,@"phase") isEqualToString:@"failed"]?settings_text("没装成，见上面","Not installed, see above"):@"";
}
static NSString *modinst_button(const ModInstall *k) {
 switch(modinst_state(k,modinst_status(k))){
  case MODINST_RUNNING:return settings_text("安装中…","Installing…");
  case MODINST_PREPARED:return settings_text("重启生效","Restart");
 }
 return settings_text("一键安装","Install");
}
/* The job in a shell, in the checkout the App records; nil and the failure noted when it cannot start */
static NSTask *modinst_launch(const ModInstall *k, const char *script, NSArray<NSString *> *args) {
 NSString *py=modinst_info(@"MNGBuildPython"),*repo=modinst_info(@"MNGSourceRepo"),*status=modinst_file(k->status);
 BOOL dir=NO;
 if(!py||!repo||!status||![NSFileManager.defaultManager fileExistsAtPath:[repo stringByAppendingPathComponent:@(k->job)] isDirectory:&dir]||dir){
  modinst_said[k->index]=settings_text("这个 App 没有记录打包用的 Python 或源码目录：用 MNG Launcher 极速更新一次再试","This app has no record of its build Python or source folder: update it once with MNG Launcher");return nil;}
 NSTask *task=[NSTask new];task.executableURL=[NSURL fileURLWithPath:@"/bin/sh"];task.currentDirectoryURL=[NSURL fileURLWithPath:repo isDirectory:YES];
 task.arguments=[@[@"-c",@(script),[@"mng-" stringByAppendingString:@(k->tag)],py,NSBundle.mainBundle.bundlePath,status,modinst_file(k->log),@(k->job)] arrayByAddingObjectsFromArray:args];
 task.standardOutput=task.standardError=[NSFileHandle fileHandleWithNullDevice];
 NSError *error=nil;
 if(![task launchAndReturnError:&error]){modinst_said[k->index]=[NSString stringWithFormat:settings_text("没能开始（%@）","Could not start (%@)"),error.localizedDescription];return nil;}
 return task;
}
static void modinst_press(const ModInstall *k) {
 modinst_said[k->index]=nil;
 switch(modinst_state(k,modinst_status(k))){
  case MODINST_RUNNING:return;
  case MODINST_PREPARED:{
   const char *profile=getenv("TOTK_PROFILE_DIR");
   /* MNG_REOPEN: tests only, a program that records the request: a copy of the App in a new folder is never opened with
      open (macOS scans it first, then asks for the removable volume) */
   const char *reopen=getenv("MNG_REOPEN");
   NSTask *finish=profile?modinst_launch(k,MODINST_FINISH,@[[NSString stringWithFormat:@"%d",getpid()],@(reopen&&*reopen?reopen:"/usr/bin/open"),@(profile)]):nil;
   if(!profile)modinst_said[k->index]=settings_text("这次启动没有存档目录（TOTK_PROFILE_DIR）：从桌面或 Launcher 打开游戏再试","This start has no profile folder (TOTK_PROFILE_DIR): open the game from the Finder or the Launcher");
   if(!finish){settings_refresh_all();return;}
   fprintf(stderr,"[%s] restart: finishing the install, then opening the game again\n",k->tag);
   settings_show(0);mng_close_because("the mods page's restart (an install)");runtime_front_request_close();return;}
 }
 NSString *status=modinst_file(k->status);
 if(status)[NSFileManager.defaultManager removeItemAtPath:status error:NULL];
 modinst_tasks[k->index]=modinst_launch(k,MODINST_PREPARE,@[]);
 if(modinst_tasks[k->index])fprintf(stderr,"[%s] install: preparing while the game plays on\n",k->tag);
 settings_refresh_all();
}
/* A row with the install button: the step beside it, the button's word for the state */
static TOTKSettingRow *modinst_row(const ModInstall *k, NSString *title, NSString *(^step)(int n)) {
 TOTKSettingRow *r=[TOTKSettingRow new];r.title=title;
 r.text=^NSString *{return modinst_short(k,step);};
 r.buttonTitle=settings_text("一键安装","Install");r.buttonText=^NSString *{return modinst_button(k);};
 r.buttonAction=^{modinst_press(k);};
 return r;
}
