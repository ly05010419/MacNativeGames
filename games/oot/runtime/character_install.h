/* OoT Character Select installed from the 模型选择 page (user 2026-12-07: "我说 在游戏里 一键安装", then "边玩边装，只重启
   2–3 分钟"). Included by settings_game.h; Mac only.
   一键安装 starts tools/builder_jobs/character_select.py --phase prepare (download, the models made from the player's game,
   the mod into the Mods page's library with its code switched on) while the game plays on: nothing the running game reads
   changes. Its progress is <data>/character-select-status.json ({"phase","step","detail","error","time"}), read on each
   refresh of the page. When it says "prepared", 重启生效 starts --phase finish --after-pid <this game> in a shell, closes
   the game as Quit does (it waits for a save in progress), and the shell opens the game again when finish is done (main
   made again with the mod's code, only the App's code files replaced: update_runtime.py --code-only; then the mods applied),
   or when it failed (the page then says why). The job runs as the 画面清晰度 page's does (settings_clarity.h): the Python
   and the checkout the App records (MNGBuildPython, MNGSourceRepo), in the repository folder. */
#pragma once
static void settings_show(int open);          /* settings_panel.h */
void runtime_front_request_close(void);       /* frontend.m */

/* $1 Python, $2 the App, $3 the status file, $4 the log, $5 this game's pid, $6 open, $7 the profile folder: finish once
   the game is gone, then the game opened again whatever finish said (the page shows a failure) */
#define CHARSEL_FINISH \
 "\"$1\" -B tools/builder_jobs/character_select.py \"$2\" --phase finish --after-pid \"$5\" --status \"$3\" >>\"$4\" 2>&1; " \
 "while kill -0 \"$5\" 2>/dev/null; do sleep 1; done; \"$6\" --env TOTK_PROFILE_DIR=\"$7\" \"$2\""
#define CHARSEL_PREPARE \
 "exec \"$1\" -B tools/builder_jobs/character_select.py \"$2\" --phase prepare --status \"$3\" >\"$4\" 2>&1"

static NSTask *charsel_task;        /* this game's prepare, while it runs */
static NSString *charsel_said;      /* a failure to start the job */

static NSString *charsel_data_dir(void) {   /* <data>: the profile's folder (app/launcher.m sets TOTK_PROFILE_DIR) */
 const char *p=getenv("TOTK_PROFILE_DIR");
 return p&&*p?[@(p) stringByDeletingLastPathComponent]:nil;
}
static NSString *charsel_file(NSString *name){NSString *d=charsel_data_dir();return d?[d stringByAppendingPathComponent:name]:nil;}
static NSString *charsel_info(NSString *key) {
 id v=NSBundle.mainBundle.infoDictionary[key];return [v isKindOfClass:NSString.class]&&[v length]?v:nil;
}
static NSDictionary *charsel_status(void) {
 NSData *data=[NSData dataWithContentsOfFile:charsel_file(@"character-select-status.json")];
 id json=data?[NSJSONSerialization JSONObjectWithData:data options:0 error:NULL]:nil;
 return [json isKindOfClass:NSDictionary.class]?json:nil;
}
static NSString *charsel_string(NSDictionary *s, NSString *key){id v=s[key];return [v isKindOfClass:NSString.class]?v:@"";}
/* The state the page acts on: idle (nothing, or a failure to retry), running, prepared. A prepare that stopped writing for
   two minutes without this game's job running (the game closed while it ran, the job killed) is a failure to retry. */
enum { CHARSEL_IDLE, CHARSEL_RUNNING, CHARSEL_PREPARED };
static int charsel_state(NSDictionary *s) {
 if(charsel_task.running)return CHARSEL_RUNNING;
 NSString *phase=charsel_string(s,@"phase");
 if([phase isEqualToString:@"prepared"])return CHARSEL_PREPARED;
 if([phase isEqualToString:@"prepare"]){
  id t=s[@"time"];const double age=[t isKindOfClass:NSNumber.class]?NSDate.date.timeIntervalSince1970-[t doubleValue]:1e9;
  if(age<120)return CHARSEL_RUNNING;
 }
 return CHARSEL_IDLE;
}
static NSString *charsel_step(NSDictionary *s) {
 id n=s[@"step"];NSString *detail=charsel_string(s,@"detail");
 NSString *what;
 switch([n isKindOfClass:NSNumber.class]?[n intValue]:0){
  case 1:what=settings_text("下载","Downloading");break;
  case 2:what=settings_text("生成角色","Making the characters");break;
  case 3:what=settings_text("加进模组库","Into the mod library");break;
  case 4:what=settings_text("准备代码","Preparing the code");break;
  case 5:what=settings_text("准备模组","Preparing the mods");break;
  default:what=settings_text("开始","Starting");
 }
 return detail.length?[NSString stringWithFormat:@"%@ %@",what,detail]:what;
}
/* The page's full-width line while the mod's code is not in the game: what is happening, or what the button does */
static NSString *settings_oot_charsel_line(void) {
 NSDictionary *s=charsel_status();
 if(charsel_said)return charsel_said;
 switch(charsel_state(s)){
  case CHARSEL_RUNNING:return settings_text("正在安装 OoT Character Select：下载、用你的游戏文件生成角色、准备好代码和模组（约 4 分钟），可以接着玩","Installing OoT Character Select: download, the characters made from your game, the code and the mods made ready (about 4 minutes); play on");
  case CHARSEL_PREPARED:return settings_text("准备好了：点“重启生效”，游戏存档后关闭，约 15 秒后自动重新打开","Ready: press Restart; the game saves, closes, and opens again in about 15 seconds");
 }
 NSString *phase=charsel_string(s,@"phase"),*error=charsel_string(s,@"error");
 if([phase isEqualToString:@"failed"])return [NSString stringWithFormat:settings_text("没装成：%@","Not installed: %@"),error.length?error:@"?"];
 if([phase isEqualToString:@"prepare"])return settings_text("上次安装中断了：再点一次","The last install stopped: press it again");
 if([phase isEqualToString:@"finish"])return settings_text("上次重启时没有做完：再点一次","The last restart did not finish: press it again");
 if([phase isEqualToString:@"done"])return settings_text("装好了，但这次启动没有认到它：再点一次","Installed, but this start does not see it: press it again");
 return settings_text("要先装 OoT Character Select：点下面的“一键安装”，自动下载、用你的游戏文件生成角色（约 4 分钟，可以接着玩），再重启一次（约 15 秒）",
                      "Install OoT Character Select first: press Install below; it downloads and makes the characters from your game (about 4 minutes, play on), then one restart (about 15 seconds)");
}
/* The install row's short value beside its button: the step under way */
static NSString *charsel_short(void) {
 NSDictionary *s=charsel_status();
 switch(charsel_state(s)){
  case CHARSEL_RUNNING:return charsel_step(s);
  case CHARSEL_PREPARED:return settings_text("准备好了","Ready");
 }
 return charsel_said||[charsel_string(s,@"phase") isEqualToString:@"failed"]?settings_text("没装成，见上面","Not installed, see above"):@"";
}
static NSString *charsel_button(void) {
 switch(charsel_state(charsel_status())){
  case CHARSEL_RUNNING:return settings_text("安装中…","Installing…");
  case CHARSEL_PREPARED:return settings_text("重启生效","Restart");
 }
 return settings_text("一键安装","Install");
}
/* The job in a shell, in the checkout the App records; nil and charsel_said set when it cannot start */
static NSTask *charsel_launch(const char *script, NSArray<NSString *> *args) {
 NSString *py=charsel_info(@"MNGBuildPython"),*repo=charsel_info(@"MNGSourceRepo"),*status=charsel_file(@"character-select-status.json");
 BOOL dir=NO;
 if(!py||!repo||!status||![NSFileManager.defaultManager fileExistsAtPath:[repo stringByAppendingPathComponent:@"tools/builder_jobs/character_select.py"] isDirectory:&dir]||dir){
  charsel_said=settings_text("这个 App 没有记录打包用的 Python 或源码目录：用 MNG Launcher 极速更新一次再试","This app has no record of its build Python or source folder: update it once with MNG Launcher");return nil;}
 NSTask *task=[NSTask new];task.executableURL=[NSURL fileURLWithPath:@"/bin/sh"];task.currentDirectoryURL=[NSURL fileURLWithPath:repo isDirectory:YES];
 task.arguments=[@[@"-c",@(script),@"mng-character-select",py,NSBundle.mainBundle.bundlePath,status,charsel_file(@"character-select-install.log")] arrayByAddingObjectsFromArray:args];
 task.standardOutput=task.standardError=[NSFileHandle fileHandleWithNullDevice];
 NSError *error=nil;
 if(![task launchAndReturnError:&error]){charsel_said=[NSString stringWithFormat:settings_text("没能开始（%@）","Could not start (%@)"),error.localizedDescription];return nil;}
 return task;
}
static void charsel_press(void) {
 charsel_said=nil;
 switch(charsel_state(charsel_status())){
  case CHARSEL_RUNNING:return;
  case CHARSEL_PREPARED:{
   const char *profile=getenv("TOTK_PROFILE_DIR");
   /* MNG_REOPEN: tests only, a program that records the request: a copy of the App in a new folder is never opened with
      open (macOS scans it first, then asks for the removable volume) */
   const char *reopen=getenv("MNG_REOPEN");
   NSTask *finish=profile?charsel_launch(CHARSEL_FINISH,@[[NSString stringWithFormat:@"%d",getpid()],@(reopen&&*reopen?reopen:"/usr/bin/open"),@(profile)]):nil;
   if(!profile)charsel_said=settings_text("这次启动没有存档目录（TOTK_PROFILE_DIR）：从桌面或 Launcher 打开游戏再试","This start has no profile folder (TOTK_PROFILE_DIR): open the game from the Finder or the Launcher");
   if(!finish){settings_refresh_all();return;}
   fprintf(stderr,"[character-select] restart: finishing the install, then opening the game again\n");
   settings_show(0);runtime_front_request_close();return;}
 }
 [NSFileManager.defaultManager removeItemAtPath:charsel_file(@"character-select-status.json") error:NULL];
 charsel_task=charsel_launch(CHARSEL_PREPARE,@[]);
 if(charsel_task)fprintf(stderr,"[character-select] install: preparing while the game plays on\n");
 settings_refresh_all();
}
static TOTKSettingRow *settings_oot_charsel_row(void) {
 TOTKSettingRow *r=[TOTKSettingRow new];r.title=@"OoT Character Select";
 r.text=^NSString *{return charsel_short();};
 r.buttonTitle=settings_text("一键安装","Install");r.buttonText=^NSString *{return charsel_button();};
 r.buttonAction=^{charsel_press();};
 return r;
}
