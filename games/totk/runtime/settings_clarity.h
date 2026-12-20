/* The 画面清晰度 page (Tears of the Kingdom 1.4.3 and its Nintendo Switch 2 Edition on the Mac; user 2026-12-05: "https://github.com/TromptZ/Zelda-Tears-of-
   the-Kingdom-Clarity-Patcher 添加这个支持 用新tab 在设置里"). Included by settings_game.h (part 1) before its rows; the
   rows go on SETTINGS_PAGE_CLARITY.
   A preset (原版, 轻度 30 %, 均衡 60 %, 极清 85 %) and whether the caves and the Depths change too; 应用并重启 closes the
   game, makes the clarity mod from the player's own game files and applies the mods (the Launcher's Mods page job:
   `tab mods clarity`, tools/builder/clarity_mod.py), then opens the game again in the newest save, as the 角色替换 page's
   重启游戏 does (character_tab.h). Why a restart: the game reads Pack/EnvPalette.pack.zs and CavePalette.pack.zs once
   at boot and plays from its own parsed copy (clarity_mod.py's note: rewriting the palettes in memory changed nothing).
   What is in force is read from the mod library (<data>/mod-library/<v143 | tk2>/library.json, CLARITY_LIBRARY: the mod 'builder-clarity'
   enabled, its record 'clarity'); how the last 应用并重启 went, from <data>/clarity-apply.log (read once). */
#pragma once
#include "exit_reason.h"   /* mng_close_because */
static void settings_show(int open);          /* settings_panel.h */
void runtime_front_request_close(void);       /* frontend.m */

/* After the game (pid $1) is gone: the job ($2 Python, in the repository the task starts in) with its arguments ($8, JSON),
   its answer to $4; on success the autoload marker $5; then the app $3 opened ($6) with its profile ($7). */
#define CLARITY_RESTART \
 "while kill -0 \"$1\" 2>/dev/null; do sleep 1; done; " \
 "\"$2\" -B -m tools.builder_jobs tab mods clarity --app \"$3\" --args \"$8\" >\"$4\" 2>&1; " \
 "\"$2\" -I -c 'import json,sys; sys.exit(0 if json.load(open(sys.argv[1])).get(\"result\",{}).get(\"ok\") else 1)' \"$4\" 2>/dev/null && : >\"$5\"; " \
 "\"$6\" --env TOTK_PROFILE_DIR=\"$7\" \"$3\""

#if defined(GAME_TOTK2)
#define CLARITY_LIBRARY @"mod-library/tk2/library.json"   /* controller_mods.LATEST['tk2'] */
#else
#define CLARITY_LIBRARY @"mod-library/v143/library.json"
#endif
enum { CLARITY_OFF, CLARITY_SUBTLE, CLARITY_BALANCED, CLARITY_CRYSTAL };
static NSString *const clarity_presets[]={nil,@"subtle",@"balanced",@"crystal"};
static int clarity_pick=-1, clarity_caves_pick=-1;   /* the page's choice; -1: what is in force */
static NSString *clarity_said;                       /* the last apply's failure, or the restart under way */

static NSString *clarity_data_dir(void) {   /* <data>: the profile's folder (app/launcher.m sets TOTK_PROFILE_DIR) */
 const char *p=getenv("TOTK_PROFILE_DIR");
 return p&&*p?[@(p) stringByDeletingLastPathComponent]:nil;
}
static NSString *clarity_info(NSString *key) {
 id v=NSBundle.mainBundle.infoDictionary[key];return [v isKindOfClass:NSString.class]&&[v length]?v:nil;
}
/* In force: the preset (CLARITY_*) and the caves switch, from library.json (read again when it changes). */
static void clarity_now(int *preset, int *caves) {
 static NSDate *seen;static int keptPreset=CLARITY_OFF,keptCaves=1;
 NSString *path=[clarity_data_dir() stringByAppendingPathComponent:CLARITY_LIBRARY];
 NSDate *changed=path?[NSFileManager.defaultManager attributesOfItemAtPath:path error:NULL].fileModificationDate:nil;
 if(changed&&![changed isEqualToDate:seen]){
  seen=changed;keptPreset=CLARITY_OFF;keptCaves=1;
  id json=[NSJSONSerialization JSONObjectWithData:[NSData dataWithContentsOfFile:path]?:[NSData data] options:0 error:NULL];
  NSDictionary *record=[json isKindOfClass:NSDictionary.class]&&[json[@"clarity"] isKindOfClass:NSDictionary.class]?json[@"clarity"]:nil;
  NSArray *enabled=[json isKindOfClass:NSDictionary.class]&&[json[@"enabled"] isKindOfClass:NSArray.class]?json[@"enabled"]:nil;
  if(record&&[enabled containsObject:@"builder-clarity"]){
   for(int i=CLARITY_SUBTLE;i<=CLARITY_CRYSTAL;i++)if([record[@"preset"] isEqual:clarity_presets[i]])keptPreset=i;
   keptCaves=[record[@"caves"] isKindOfClass:NSNumber.class]?[record[@"caves"] boolValue]:1;
  }
 } else if(!changed){keptPreset=CLARITY_OFF;keptCaves=1;seen=nil;}
 *preset=keptPreset;*caves=keptCaves;
}
static int clarity_choice(void){int p,c;clarity_now(&p,&c);return clarity_pick<0?p:clarity_pick;}
static int clarity_caves_choice(void){int p,c;clarity_now(&p,&c);return clarity_caves_pick<0?c:clarity_caves_pick;}
static BOOL clarity_pending(void){
 int p,c;clarity_now(&p,&c);
 return clarity_choice()!=p||(clarity_choice()!=CLARITY_OFF&&clarity_caves_choice()!=c);
}
/* How the last 应用并重启 went (its answer, read once: renamed to clarity-apply-shown.log): nil when it worked. */
static NSString *clarity_last_apply(void) {
 NSString *data=clarity_data_dir();if(!data)return nil;
 NSString *log=[data stringByAppendingPathComponent:@"clarity-apply.log"];
 NSData *bytes=[NSData dataWithContentsOfFile:log];if(!bytes)return nil;
 NSString *shown=[data stringByAppendingPathComponent:@"clarity-apply-shown.log"];
 [NSFileManager.defaultManager removeItemAtPath:shown error:NULL];[NSFileManager.defaultManager moveItemAtPath:log toPath:shown error:NULL];
 id json=[NSJSONSerialization JSONObjectWithData:bytes options:0 error:NULL];
 NSDictionary *result=[json isKindOfClass:NSDictionary.class]&&[json[@"result"] isKindOfClass:NSDictionary.class]?json[@"result"]:nil;
 if([result[@"ok"] isKindOfClass:NSNumber.class]&&[result[@"ok"] boolValue])return nil;
 id why=result[@"message"]?:([json isKindOfClass:NSDictionary.class]?json[@"error"]:nil);
 if(!why){NSString *text=[[NSString alloc] initWithData:bytes encoding:NSUTF8StringEncoding];why=text.length>200?[text substringFromIndex:text.length-200]:text;}
 return [NSString stringWithFormat:settings_text("上次没有应用成功：%@","It was not applied last time: %@"),[why description]?:@"?"];
}
/* The job's arguments: {"caves": true|false, "preset": name|null}. caves must be a JSON boolean (tab_mods._flag refuses
   anything else): @(a != 0) is an int and writes 1, which the job refused (2026-12-05, the first real 应用并重启). */
static NSString *clarity_args(int preset, int caves) {
 NSDictionary *args=@{@"preset":preset==CLARITY_OFF?NSNull.null:clarity_presets[preset],@"caves":caves?@YES:@NO};
 return [[NSString alloc] initWithData:[NSJSONSerialization dataWithJSONObject:args options:NSJSONWritingSortedKeys error:NULL] encoding:NSUTF8StringEncoding];
}
static void clarity_restart(void) {
 NSString *py=clarity_info(@"MNGBuildPython"),*repo=clarity_info(@"MNGSourceRepo"),*app=NSBundle.mainBundle.bundlePath,*data=clarity_data_dir();
 if(!py||!repo||!data){clarity_said=settings_text("这个 App 没有记录打包用的 Python 或源码目录，用 Launcher 极速更新一次再试","This app has no record of its build Python or source folder: update it once with the Launcher");settings_refresh_all();return;}
 NSString *json=clarity_args(clarity_choice(),clarity_caves_choice());
 NSTask *task=[NSTask new];task.executableURL=[NSURL fileURLWithPath:@"/bin/sh"];task.currentDirectoryURL=[NSURL fileURLWithPath:repo isDirectory:YES];
 task.arguments=@[@"-c",@CLARITY_RESTART,@"mng-clarity",[NSString stringWithFormat:@"%d",getpid()],py,app,
  [data stringByAppendingPathComponent:@"clarity-apply.log"],[data stringByAppendingPathComponent:@"autoload-once"],@"/usr/bin/open",
  @(getenv("TOTK_PROFILE_DIR")),json];
 task.standardOutput=task.standardError=[NSFileHandle fileHandleWithNullDevice];
 NSError *error=nil;
 if(![task launchAndReturnError:&error]){clarity_said=[NSString stringWithFormat:settings_text("没能重启（%@）","Could not restart (%@)"),error.localizedDescription];settings_refresh_all();return;}
 fprintf(stderr,"[clarity] restart to apply %s\n",json.UTF8String);
 clarity_said=settings_text("正在关闭游戏，做好清晰度模组后自动重新打开并读取最新存档…","Closing the game; it opens again with the change, in your newest save…");
 settings_show(0);mng_close_because("the settings page's restart (the clarity mod)");runtime_front_request_close();
}
static NSString *clarity_name(int preset) {
 switch(preset){
  case CLARITY_SUBTLE:return settings_text("轻度 30%","Subtle 30%");
  case CLARITY_BALANCED:return settings_text("均衡 60%","Balanced 60%");
  case CLARITY_CRYSTAL:return settings_text("极清 85%","Crystal clear 85%");
  default:return settings_text("原版","Original");
 }
}
static void settings_clarity_rows(NSMutableArray<TOTKSettingRow *> *rows) {
 if(!clarity_said)clarity_said=clarity_last_apply();
 TOTKSettingRow *state=[TOTKSettingRow new];state.title=@"";state.fullWidthText=YES;
 state.text=^NSString *{
  int p,c;clarity_now(&p,&c);
  NSString *now=p==CLARITY_OFF?clarity_name(p):[NSString stringWithFormat:@"%@%@",clarity_name(p),
   c?settings_text("（洞窟和地底也改）"," (caves and the Depths too)"):settings_text("（只改地面）"," (the surface only)")];
  if(clarity_said)return [NSString stringWithFormat:@"%@ · %@",[NSString stringWithFormat:settings_text("现在：%@","Now: %@"),now],clarity_said];
  return [NSString stringWithFormat:settings_text("现在：%@。雾更远、天空更通透、泛光更柔；改动从你的游戏文件生成，要重启游戏（约 1 分钟，自动回到最新存档）",
                                                  "Now: %@. Fog further away, a clearer sky, softer bloom; made from your game files, it needs a restart (about a minute, back in your newest save)"),now];};
 [rows addObject:state];
 [rows addObject:settings_row(settings_text("清晰度","Clarity"),
  @[clarity_name(CLARITY_OFF),clarity_name(CLARITY_SUBTLE),clarity_name(CLARITY_BALANCED),clarity_name(CLARITY_CRYSTAL)],
  @[@(CLARITY_OFF),@(CLARITY_SUBTLE),@(CLARITY_BALANCED),@(CLARITY_CRYSTAL)],
  ^int{return clarity_choice();},^(int v){clarity_pick=v;})];
 TOTKSettingRow *caves=settings_row(settings_text("洞窟和地底也改","Caves and the Depths too"),nil,nil,
  ^int{return clarity_caves_choice();},^(int v){clarity_caves_pick=v?1:0;});
 caves.enabled=^BOOL{return clarity_choice()!=CLARITY_OFF;};
 [rows addObject:caves];
 TOTKSettingRow *apply=[TOTKSettingRow new];apply.title=settings_text("应用","Apply");
 apply.text=^NSString *{return clarity_pending()?settings_text("选好了：点右边的按钮","Ready: press the button on the right"):settings_text("和现在一样","As it is now");};
 apply.buttonTitle=settings_text("应用并重启","Apply and restart");apply.buttonAction=^{if(clarity_pending())clarity_restart();};
 apply.enabled=^BOOL{return clarity_pending();};
 [rows addObject:apply];
}
