/* The 瞬移 page (user 2026-12-08: "能放在设置里面吗 我不想用 原来的 ui", "功能一样就行 不一定要用模组"): Link's age, an area of
   that age's world, one of its spots, and 传送, which closes the panel and warps him there (oot_warp.h: the game's own
   warp, from the frame step; a spot of the other age's world goes through the Temple of Time's age change first). The
   areas and spots are Fast Travel's (oot_warp_places.h); their names stay the mod's English ones. Mac only. */
#pragma once
#include "oot_warp_places.h"
#include "oot_warp_status.h"
int oot_warp_request(int s);
int oot_warp_status(void);
int oot_warp_link_young(void);
static int settingsWarpAdult = -1, settingsWarpArea, settingsWarpSpot;   /* -1: Link's age as last read, else young */
static int settings_warp_adult(void) {
 if(settingsWarpAdult<0){const int y=oot_warp_link_young();settingsWarpAdult=y==0?1:0;}
 return settingsWarpAdult;
}
static NSString *settings_warp_line(void) {
 switch(oot_warp_status()){
  case WARP_RUNNING:return settings_text("正在瞬移……","Warping…");
  case WARP_TEMPLE:return settings_text("正在瞬移：先去时之神殿变换年龄……","Warping: to the Temple of Time first, to change age…");
  case WARP_AGE:return settings_text("正在瞬移：变换年龄……","Warping: changing age…");
  case WARP_DONE:return settings_text("到了。再选一个地方，点“传送”","Arrived. Pick another place and press Warp");
  case WARP_LOADING:return settings_text("没传送：游戏还没进世界（先读档）","Not warped: the game is not in the world yet (load a save)");
  case WARP_SCENE:return settings_text("没传送：正在播过场或对话，结束后再试","Not warped: a scene or a talk is running; try again after it");
  case WARP_BUSY:case WARP_REFUSED:return settings_text("没传送：游戏这会儿不接受（比如在菜单里或正在过场），稍后再试","Not warped: the game does not take it now (a menu or a scene); try again later");
  case WARP_NO_AGE:return settings_text("没传送：读不到林克的年龄","Not warped: Link's age could not be read");
  case WARP_NO_START:return settings_text("没传送：游戏一直没开始传送（暂停中？）","Not warped: the game never started it (paused?)");
  case WARP_NO_AGE_CHANGE:return settings_text("年龄没有变成，后面的传送取消了","The age did not change; the rest was cancelled");
  case WARP_NO_ARRIVAL:return settings_text("传送后一直没加载完，取消了","The area never settled after the warp; given up");
  case WARP_NO_HOOK:return settings_text("这次启动没装上瞬移（日志里有 [warp] 原因）","瞬移 is not in this start (the log's [warp] line says why)");
 }
 return settings_text("选年龄、区域和地点，点“传送”：设置会关上，林克随后到那里（另一个年龄的地方会先去时之神殿变换年龄）。共 214 个地点",
                      "Pick an age, an area and a spot, then Warp: the panel closes and Link goes there (a place of the other age's world goes through the Temple of Time's age change first). 214 spots");
}
static void settings_warp_rows(NSMutableArray<TOTKSettingRow *> *rows) {
 TOTKSettingRow *state=[TOTKSettingRow new];state.title=@"";state.fullWidthText=YES;
 state.text=^NSString *{return settings_warp_line();};
 [rows addObject:state];
 const int adult=settings_warp_adult();
 [rows addObject:settings_row(settings_text("年龄","Age"),@[settings_text("少年","Young"),settings_text("成年","Adult")],@[@0,@1],
  ^int{return settings_warp_adult();},^(int v){if(v==settingsWarpAdult)return;settingsWarpAdult=v;settingsWarpArea=0;settingsWarpSpot=0;dispatch_async(dispatch_get_main_queue(),^{settings_rebuild();});})];
 NSMutableArray<NSString *> *areas=[NSMutableArray array];NSMutableArray<NSNumber *> *areaIds=[NSMutableArray array];
 for(int a=0;a<OOT_WARP_AREAS;a++)if(oot_warp_areas[a].adult==adult){[areas addObject:@(oot_warp_areas[a].title)];[areaIds addObject:@(a)];}
 if(![areaIds containsObject:@(settingsWarpArea)])settingsWarpArea=areaIds.firstObject.intValue;
 [rows addObject:settings_row(settings_text("区域","Area"),areas,areaIds,^int{return settingsWarpArea;},
  ^(int v){if(v==settingsWarpArea)return;settingsWarpArea=v;settingsWarpSpot=oot_warp_areas[v].first;dispatch_async(dispatch_get_main_queue(),^{settings_rebuild();});})];
 const OotWarpArea *area=&oot_warp_areas[settingsWarpArea];
 if(settingsWarpSpot<area->first||settingsWarpSpot>=area->first+area->count)settingsWarpSpot=area->first;
 NSMutableArray<NSString *> *spots=[NSMutableArray array];NSMutableArray<NSNumber *> *spotIds=[NSMutableArray array];
 for(int s=area->first;s<area->first+area->count;s++){[spots addObject:@(oot_warp_spots[s].label)];[spotIds addObject:@(s)];}
 [rows addObject:settings_row(settings_text("地点","Spot"),spots,spotIds,^int{return settingsWarpSpot;},^(int v){settingsWarpSpot=v;})];
 TOTKSettingRow *go=[TOTKSettingRow new];go.title=@"";
 go.text=^NSString *{return @"";};
 go.buttonTitle=settings_text("传送","Warp");
 go.buttonAction=^{if(oot_warp_request(settingsWarpSpot)==0){fprintf(stderr,"[warp] the page asks for spot %d\n",settingsWarpSpot);settings_show(0);}else settings_refresh_all();};
 [rows addObject:go];
}
