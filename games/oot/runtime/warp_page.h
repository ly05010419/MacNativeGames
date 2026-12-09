/* The 瞬移 page (user 2026-12-08: "能放在设置里面吗 我不想用 原来的 ui", "功能一样就行 不一定要用模组"; then "瞬移 去掉 年龄 不
   要这个功能了", "只保留 瞬移功能"): an area of Link's own age's world, one of its spots, and 传送, which closes the panel and
   warps him there (oot_warp.h: the game's own warp, from the frame step). No age choice and no age change: the areas are
   those of the age the game says Link is now (oot_warp_link_young, read about every half second); before a save is loaded
   the page says so. The areas and spots are Fast Travel's (oot_warp_places.h). In Chinese (user 2026-12-08: "瞬移 要支持
   中文") they are our own Chinese (oot_warp_zh.h) with the game's own names of places, items and characters, taken from
   the player's RomFS when the App is packaged (extracted/oot/place-names.json, games/oot/scripts/make_place_names.py);
   one whose names are not all there stays English. Mac only. */
#pragma once
#include "oot_warp_places.h"
#include "oot_warp_status.h"
#include "oot_warp_zh.h"
int oot_warp_request(int s);
int oot_warp_status(void);
int oot_warp_link_young(void);
static int settingsWarpBuiltFor = -2, settingsWarpArea = -1, settingsWarpSpot = -1;   /* the age the rows were made for */
/* The game's Chinese names by key ("L:KokiriForest"), read once; empty when the App has none (made before 2026-12-08,
   or a game without them) */
static NSDictionary<NSString *, NSString *> *settings_warp_names(void) {
 static NSDictionary *names;static dispatch_once_t once;
 dispatch_once(&once,^{
  NSData *data=[NSData dataWithContentsOfFile:@"extracted/oot/place-names.json"];
  id json=data?[NSJSONSerialization JSONObjectWithData:data options:0 error:NULL]:nil;
  id got=[json isKindOfClass:NSDictionary.class]?json[@"names"]:nil;
  names=[got isKindOfClass:NSDictionary.class]?got:@{};
  fprintf(stderr,"[warp] %lu of the game's Chinese names (extracted/oot/place-names.json)\n",(unsigned long)names.count);
 });
 return names;
}
/* A template of oot_warp_zh.h with its {keys} filled; nil when one of them is not in the game's names */
static NSString *settings_warp_fill(const char *zh) {
 NSDictionary<NSString *, NSString *> *names=settings_warp_names();NSMutableString *out=[NSMutableString string];
 NSString *t=@(zh);NSUInteger at=0;
 while(at<t.length){
  NSRange open=[t rangeOfString:@"{" options:0 range:NSMakeRange(at,t.length-at)];
  if(open.location==NSNotFound){[out appendString:[t substringFromIndex:at]];break;}
  NSRange close=[t rangeOfString:@"}" options:0 range:NSMakeRange(open.location,t.length-open.location)];
  if(close.location==NSNotFound)return nil;
  [out appendString:[t substringWithRange:NSMakeRange(at,open.location-at)]];
  NSString *name=names[[t substringWithRange:NSMakeRange(open.location+1,close.location-open.location-1)]];
  if(![name isKindOfClass:NSString.class]||!name.length)return nil;
  [out appendString:name];at=NSMaxRange(close);
 }
 return out;
}
/* An area's and a spot's name on the page: Chinese when the panel is and the game's names are there, else Fast Travel's */
static NSString *settings_warp_area_name(int a) {
 const OotWarpArea *area=&oot_warp_areas[a];
 if(totk_ui_zh()){
  NSString *place=@(area->banc);
  for(NSString *suffix in @[@"_Child",@"_Adult"])if([place hasSuffix:suffix])place=[place substringToIndex:place.length-suffix.length];
  NSString *zh=nil;
  for(size_t i=0;i<sizeof oot_warp_area_zh/sizeof *oot_warp_area_zh;i++)if([place isEqualToString:@(oot_warp_area_zh[i].en)])zh=settings_warp_fill(oot_warp_area_zh[i].zh);
  if(!zh)zh=settings_warp_fill([NSString stringWithFormat:@"{L:%@}",place].UTF8String);
  if(zh)return zh;
 }
 return @(area->title);
}
static NSString *settings_warp_spot_name(int s) {
 const char *en=oot_warp_spots[s].label;
 if(totk_ui_zh())for(size_t i=0;i<sizeof oot_warp_spot_zh/sizeof *oot_warp_spot_zh;i++)if(!strcmp(en,oot_warp_spot_zh[i].en)){NSString *zh=settings_warp_fill(oot_warp_spot_zh[i].zh);if(zh)return zh;break;}
 return @(en);
}
static NSString *settings_warp_line(void) {
 const int young=oot_warp_link_young();
 if(young!=settingsWarpBuiltFor)dispatch_async(dispatch_get_main_queue(),^{settings_rebuild();});   /* Link's age changed: its areas */
 switch(oot_warp_status()){
  case WARP_RUNNING:return settings_text("正在瞬移……","Warping…");
  case WARP_DONE:return settings_text("到了。再选一个地方，点“传送”","Arrived. Pick another place and press Warp");
  case WARP_LOADING:return settings_text("没传送：游戏还没进世界（先读档）","Not warped: the game is not in the world yet (load a save)");
  case WARP_SCENE:return settings_text("没传送：正在播过场或对话，结束后再试","Not warped: a scene or a talk is running; try again after it");
  case WARP_BUSY:case WARP_REFUSED:return settings_text("没传送：游戏这会儿不接受（比如在菜单里或正在过场），稍后再试","Not warped: the game does not take it now (a menu or a scene); try again later");
  case WARP_NO_AGE:return settings_text("没传送：读不到林克的年龄","Not warped: Link's age could not be read");
  case WARP_NO_START:return settings_text("没传送：游戏一直没开始传送（暂停中？）","Not warped: the game never started it (paused?)");
  case WARP_NO_ARRIVAL:return settings_text("传送后一直没加载完，取消了","The area never settled after the warp; given up");
  case WARP_NO_HOOK:return settings_text("这次启动没装上瞬移（日志里有 [warp] 原因）","瞬移 is not in this start (the log's [warp] line says why)");
  case WARP_OTHER_AGE:return settings_text("没传送：那是另一个年龄的地方","Not warped: that place is of the other age");
 }
 if(young<0)return settings_text("读档进世界后，这里列出林克现在能去的地方","Once a save is loaded, the places Link can go to now are listed here");
 return young?settings_text("选区域和地点，点“传送”：设置会关上，林克随后到那里（少年林克的地方）","Pick an area and a spot, then Warp: the panel closes and Link goes there (young Link's places)")
             :settings_text("选区域和地点，点“传送”：设置会关上，林克随后到那里（成年林克的地方）","Pick an area and a spot, then Warp: the panel closes and Link goes there (adult Link's places)");
}
static void settings_warp_rows(NSMutableArray<TOTKSettingRow *> *rows) {
 TOTKSettingRow *state=[TOTKSettingRow new];state.title=@"";state.fullWidthText=YES;
 state.text=^NSString *{return settings_warp_line();};
 [rows addObject:state];
 const int young=oot_warp_link_young();settingsWarpBuiltFor=young;
 if(young<0)return;   /* not in the world: no list */
 NSMutableArray<NSString *> *areas=[NSMutableArray array];NSMutableArray<NSNumber *> *areaIds=[NSMutableArray array];
 for(int a=0;a<OOT_WARP_AREAS;a++)if(oot_warp_areas[a].adult==!young){[areas addObject:settings_warp_area_name(a)];[areaIds addObject:@(a)];}
 if(![areaIds containsObject:@(settingsWarpArea)])settingsWarpArea=areaIds.firstObject.intValue;
 [rows addObject:settings_row(settings_text("区域","Area"),areas,areaIds,^int{return settingsWarpArea;},
  ^(int v){if(v==settingsWarpArea)return;settingsWarpArea=v;settingsWarpSpot=oot_warp_areas[v].first;dispatch_async(dispatch_get_main_queue(),^{settings_rebuild();});})];
 const OotWarpArea *area=&oot_warp_areas[settingsWarpArea];
 if(settingsWarpSpot<area->first||settingsWarpSpot>=area->first+area->count)settingsWarpSpot=area->first;
 NSMutableArray<NSString *> *spots=[NSMutableArray array];NSMutableArray<NSNumber *> *spotIds=[NSMutableArray array];
 for(int s=area->first;s<area->first+area->count;s++){[spots addObject:settings_warp_spot_name(s)];[spotIds addObject:@(s)];}
 [rows addObject:settings_row(settings_text("地点","Spot"),spots,spotIds,^int{return settingsWarpSpot;},^(int v){settingsWarpSpot=v;})];
 TOTKSettingRow *go=[TOTKSettingRow new];go.title=@"";
 go.text=^NSString *{return @"";};
 go.buttonTitle=settings_text("传送","Warp");
 go.buttonAction=^{if(oot_warp_request(settingsWarpSpot)==0){fprintf(stderr,"[warp] the page asks for spot %d\n",settingsWarpSpot);settings_show(0);}else settings_refresh_all();};
 [rows addObject:go];
}
