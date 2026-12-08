/* OoT Character Select installed from the 模型选择 page (user 2026-12-07: "我说 在游戏里 一键安装", then "边玩边装，只重启
   2–3 分钟"). Included by settings_game.h; Mac only. The install itself is mod_install.h's (prepare while the game plays,
   then 重启生效): here its job (tools/builder_jobs/character_select.py: download, the characters' models made from the
   player's game, the mod into the library with its code switched on), its files and its words. */
#pragma once
#include "mod_install.h"
static const ModInstall charsel_kind={MODINST_CHARSEL,"tools/builder_jobs/character_select.py","character-select-status.json","character-select-install.log","character-select"};
static NSString *charsel_step(int n) {
 switch(n){
  case 1:return settings_text("下载","Downloading");
  case 2:return settings_text("生成角色","Making the characters");
  case 3:return settings_text("加进模组库","Into the mod library");
  case 4:return settings_text("准备代码","Preparing the code");
  case 5:return settings_text("准备模组","Preparing the mods");
 }
 return settings_text("开始","Starting");
}
/* The page's full-width line while the mod's code is not in the game: what is happening, or what the button does */
static NSString *settings_oot_charsel_line(void) {
 NSString *line=modinst_line(&charsel_kind,
  settings_text("正在安装 OoT Character Select：下载、用你的游戏文件生成角色、准备好代码和模组（约 4 分钟），可以接着玩","Installing OoT Character Select: download, the characters made from your game, the code and the mods made ready (about 4 minutes); play on"),
  settings_text("准备好了：点“重启生效”，游戏存档后关闭，约 15 秒后自动重新打开","Ready: press Restart; the game saves, closes, and opens again in about 15 seconds"));
 return line?:settings_text("要先装 OoT Character Select：点下面的“一键安装”，自动下载、用你的游戏文件生成角色（约 4 分钟，可以接着玩），再重启一次（约 15 秒）",
                            "Install OoT Character Select first: press Install below; it downloads and makes the characters from your game (about 4 minutes, play on), then one restart (about 15 seconds)");
}
static TOTKSettingRow *settings_oot_charsel_row(void) {
 return modinst_row(&charsel_kind,@"OoT Character Select",^NSString *(int n){return charsel_step(n);});
}
